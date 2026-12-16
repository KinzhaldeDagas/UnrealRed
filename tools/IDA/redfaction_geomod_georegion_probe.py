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


RF_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "georegion_apply": 0x004780B0,
    "georegion_contains_point": 0x00478670,
    "georegion_constructor": 0x004839A0,
    "georegion_load": 0x0047E3C0,
    "boolean_stage_merge": 0x0052AFC0,
    "vector_dot": 0x0040D110,
    "vector_add": 0x0040D030,
    "vector_scale": 0x0040D200,
    "vector_accumulate": 0x0040D480,
    "matrix_transform_point": 0x00559150,
    "vector_normalize": 0x00559300,
    "vector_length": 0x005593B0,
    "point_distance": 0x00559890,
    "point_distance_squared": 0x005598C0,
    "point_project_to_plane": 0x00559B70,
    "oriented_box_bounds_test": 0x0056AD40,
    "oriented_box_contains_point": 0x0056ADD0,
    "matrix_inverse_rotate_vector": 0x005594A0,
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

    def format_edges(edges):
        return [
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "call_sites": [hex_ea(site) for site in sites],
            }
            for ea, sites in sorted(edges.items())
        ]

    return format_edges(callers), format_edges(callees)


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
    if executable_sha256 != RF_EXE_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (RF_EXE_SHA256, executable_sha256)
        )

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
        "UNREALRED_GEOMOD_GEOREGION_PROBE targets=%d sha256=%s"
        % (len(report["targets"]), executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
