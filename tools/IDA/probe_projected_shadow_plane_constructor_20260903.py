"""Read-only RF.i64 probe for the projected-shadow six-plane constructor."""

import hashlib
import json
import os
import struct
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_idaapi
import ida_idp
import ida_lines
import ida_loader
import ida_nalt
import idautils
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "projected_shadow_build_and_submit": 0x00512FD0,
    "projected_shadow_push_clip_plane": 0x00513B70,
    "projected_shadow_source_volume_query": 0x0056CDD0,
    "projected_shadow_transform_seed": 0x00564D80,
    "vector_normalize": 0x00559200,
    "plane_from_normal_and_point": 0x0041CA80,
    "scalar_log_candidate": 0x004ED780,
    "scalar_log_candidate_core": 0x004ED7A0,
    "plane_from_normal_and_point_core": 0x0041CAB0,
    "vector_cross_candidate": 0x00410810,
    "angular_extent_candidate": 0x004110C0,
    "angular_extent_candidate_core": 0x004110E0,
    "projected_shadows_submit_room": 0x005138E0,
    "projected_shadow_entity_packet": 0x00513B10,
}

CONSTANTS = {
    "half": 0x00630FB8,
    "negative_one": 0x00631048,
    "three": 0x00631028,
    "two_point_five": 0x00631150,
    "fade_scale": 0x00632FF0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def patched_addresses():
    addresses = []

    def visitor(ea, _file_pos, _original_value, _patched_value):
        addresses.append(hex_ea(ea))
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return addresses


def instruction_record(ea):
    size = ida_bytes.get_item_size(ea)
    return {
        "address": hex_ea(ea),
        "bytes": (ida_bytes.get_bytes(ea, size) or b"").hex(),
        "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        "repeatable_comment": idc.get_cmt(ea, True) or "",
        "comment": idc.get_cmt(ea, False) or "",
    }


def function_record(label, ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {
            "label": label,
            "requested_address": hex_ea(ea),
            "name": idc.get_name(ea) or "",
            "type": idc.get_type(ea) or "",
            "bytes": (ida_bytes.get_bytes(ea, 32) or b"").hex(),
            "disassembly": [instruction_record(ea)],
        }
    body = ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b""
    try:
        pseudocode = str(ida_hexrays.decompile(ea))
        decompile_error = ""
    except Exception as exc:
        pseudocode = ""
        decompile_error = repr(exc)
    callers = []
    for xref in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(xref)
        callers.append(
            {
                "call_site": hex_ea(xref),
                "caller": hex_ea(caller.start_ea) if caller else None,
                "caller_name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
            }
        )
    callees = []
    for item in idautils.FuncItems(function.start_ea):
        for target in idautils.CodeRefsFrom(item, False):
            target_function = ida_funcs.get_func(target)
            callees.append(
                {
                    "call_site": hex_ea(item),
                    "target": hex_ea(target),
                    "target_function": (
                        hex_ea(target_function.start_ea) if target_function else None
                    ),
                    "target_name": (
                        ida_funcs.get_func_name(target_function.start_ea)
                        if target_function
                        else idc.get_name(target)
                    ),
                }
            )
    return {
        "label": label,
        "requested_address": hex_ea(ea),
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "type": idc.get_type(function.start_ea) or "",
        "body_sha256": hashlib.sha256(body).hexdigest(),
        "repeatable_comment": ida_funcs.get_func_cmt(function, True) or "",
        "comment": ida_funcs.get_func_cmt(function, False) or "",
        "pseudocode": pseudocode,
        "decompile_error": decompile_error,
        "callers": callers,
        "callees": callees,
        "disassembly": [instruction_record(item) for item in idautils.FuncItems(ea)],
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected output JSON path")

    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    constants = {}
    for label, ea in CONSTANTS.items():
        raw = ida_bytes.get_bytes(ea, 8) or b""
        constants[label] = {
            "address": hex_ea(ea),
            "bytes": raw.hex(),
            "float32": struct.unpack("<f", raw[:4])[0] if len(raw) >= 4 else None,
            "float64": struct.unpack("<d", raw[:8])[0] if len(raw) >= 8 else None,
        }

    report = {
        "probe_kind": "read_only_projected_shadow_plane_constructor",
        "database_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "patched_bytes": patched_addresses(),
        "constants": constants,
        "targets": {
            label: function_record(label, ea) for label, ea in TARGETS.items()
        },
    }
    with open(output_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_IDA_PROJECTED_SHADOW_PLANE_PROBE "
        "targets=%d constants=%d patches=%d"
        % (len(TARGETS), len(CONSTANTS), len(report["patched_bytes"]))
    )
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
