import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import idautils
import idc


TARGETS = {
    "vector_subtract": 0x0040CF10,
    "vector_length_squared": 0x0040D1C0,
    "geomod_operation_admit": 0x00484E60,
    "geomod_operation_init": 0x00449D40,
    "geomod_point_to_operation_space": 0x004F6210,
    "geomod_point_to_world_space": 0x004F6360,
    "geomod_solid_resolve_for_object": 0x00486DE0,
    "geomod_fragment_room_sample": 0x004C5140,
    "geomod_fragment_room_sample_candidate": 0x004C55F0,
    "room_find_for_bounds": 0x00517060,
    "room_find_for_point": 0x00532BA0,
    "vector_distance_squared": 0x005598C0,
    "weapon_geomod_caller": 0x0042B710,
    "vehicle_geomod_caller": 0x00434670,
    "driller_geomod_caller": 0x004FE1A0,
    "explosion_geomod_caller": 0x0050B590,
    "projectile_geomod_caller": 0x0050D850,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:500000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_edges(function):
    callers = {}
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.setdefault(caller.start_ea, []).append(reference_ea)

    callees = {}
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                callees.setdefault(callee.start_ea, []).append(item_ea)

    return (
        [
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "call_sites": [hex_ea(site) for site in sites],
            }
            for ea, sites in sorted(callers.items())
        ],
        [
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "call_sites": [hex_ea(site) for site in sites],
            }
            for ea, sites in sorted(callees.items())
        ],
    )


def function_summary(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {"requested_address": hex_ea(function_ea), "missing": True}

    function_bytes = ida_bytes.get_bytes(
        function.start_ea, function.end_ea - function.start_ea
    ) or b""
    callers, callees = collect_edges(function)
    return {
        "requested_address": hex_ea(function_ea),
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "size": function.end_ea - function.start_ea,
        "name": ida_funcs.get_func_name(function.start_ea),
        "sha256": hashlib.sha256(function_bytes).hexdigest(),
        "callers": callers,
        "callees": callees,
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": ida_lines.tag_remove(
                    idc.generate_disasm_line(item_ea, 0) or ""
                ),
            }
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "image_base": hex_ea(ida_nalt.get_imagebase()),
        "targets": {
            label: function_summary(address)
            for label, address in TARGETS.items()
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_GEOMOD_ADMISSION_PROBE targets=%d sha256=%s"
        % (len(report["targets"]), executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
