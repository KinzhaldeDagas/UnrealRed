"""Read-only RF.i64 probe for exact non-world/object byte-RGB lighting."""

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
    "scalar_maximum": 0x0040D600,
    "scalar_minimum": 0x0040D660,
    "attenuation_linear": 0x00528D80,
    "attenuation_squared": 0x00528DA0,
    "attenuation_cosine": 0x00528DD0,
    "attenuation_square_root": 0x00528E10,
    "point_distance_and_direction": 0x005292C0,
    "accumulate_active_light_types": 0x005297F0,
    "accumulate_active_lights_wrapper": 0x0052A000,
    "point_light_surface_terms": 0x00529E90,
    "spot_light_surface_terms": 0x00529F40,
    "compute_object_byte_rgb": 0x0052A1E0,
    "mesh_vertex_lighting_consumer": 0x005D78B0,
    "nonworld_vector_lighting_consumer": 0x0054F000,
    "vector_normalize_in_place": 0x00558EF0,
    "float_to_int_helper": 0x00605F00,
    "float_to_int_fallback": 0x00605F36,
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

    def visitor(ea, _file_position, _original_value, _patched_value):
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


def callees_of(function):
    records = []
    seen = set()
    for ea in idautils.FuncItems(function.start_ea):
        for target in idautils.CodeRefsFrom(ea, False):
            target_function = ida_funcs.get_func(target)
            if not target_function or target_function.start_ea == function.start_ea:
                continue
            key = (ea, target_function.start_ea)
            if key in seen:
                continue
            seen.add(key)
            records.append(
                {
                    "call_site": hex_ea(ea),
                    "target": hex_ea(target_function.start_ea),
                    "target_name": ida_funcs.get_func_name(target_function.start_ea),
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
        "callees": callees_of(function),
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
        "probe_kind": "read_only_nonworld_byte_rgb_decode",
        "database_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "patched_bytes": patched_addresses(),
        "targets": {label: function_record(label, ea) for label, ea in TARGETS.items()},
    }
    with open(output_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_IDA_NONWORLD_BYTE_RGB_PROBE targets=%d patches=%d"
        % (len(TARGETS), len(report["patched_bytes"]))
    )
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
