"""Read-only RF.i64 probe for projected-shadow receiver traversal and clipping."""

import hashlib
import json
import os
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
    "projected_shadow_emit_vertices": 0x005126C0,
    "projected_shadow_clip_face_polygons": 0x00512A10,
    "projected_shadow_clip_solid_faces": 0x00512C50,
    "projected_shadow_walk_room_geometry": 0x00512E90,
    "projected_shadow_build_and_submit": 0x00512FD0,
    "projected_shadow_push_clip_plane": 0x00513B70,
    "projected_shadow_state_snapshot": 0x00513BA0,
    "projected_shadow_transform_begin": 0x00513C40,
    "projected_shadow_transform_restore": 0x00513DC0,
    "projected_shadow_auxiliary_submit": 0x00513F60,
    "clip_polygon_against_plane": 0x005C8BD0,
    "clip_polygon_against_planes": 0x005C8E30,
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


def code_xrefs_from(function):
    records = []
    for ea in idautils.FuncItems(function.start_ea):
        for target in idautils.CodeRefsFrom(ea, False):
            target_function = ida_funcs.get_func(target)
            records.append(
                {
                    "call_site": hex_ea(ea),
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
    return records


def callers_of(function):
    records = []
    for xref in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(xref)
        records.append(
            {
                "call_site": hex_ea(xref),
                "caller_function": hex_ea(caller.start_ea) if caller else None,
                "caller_name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
            }
        )
    return records


def function_record(label, ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("%s is not a recognized function at %s" % (label, hex_ea(ea)))
    body = ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b""
    try:
        pseudocode = str(ida_hexrays.decompile(ea))
        decompile_error = ""
    except Exception as exc:
        pseudocode = ""
        decompile_error = repr(exc)
    return {
        "label": label,
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "type": idc.get_type(function.start_ea) or "",
        "body_sha256": hashlib.sha256(body).hexdigest(),
        "repeatable_comment": ida_funcs.get_func_cmt(function, True) or "",
        "comment": ida_funcs.get_func_cmt(function, False) or "",
        "pseudocode": pseudocode,
        "decompile_error": decompile_error,
        "callees": code_xrefs_from(function),
        "callers": callers_of(function),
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

    report = {
        "probe_kind": "read_only_projected_shadow_receiver_decode",
        "database_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "patched_bytes": patched_addresses(),
        "targets": {
            label: function_record(label, ea) for label, ea in TARGETS.items()
        },
    }

    with open(output_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_IDA_PROJECTED_SHADOW_RECEIVER_PROBE "
        "targets=%d patches=%d" % (len(TARGETS), len(report["patched_bytes"]))
    )
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
