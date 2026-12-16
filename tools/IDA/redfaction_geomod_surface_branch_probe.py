import json
import os
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


SCAN_START = 0x00401000
SCAN_END = 0x00610000
ROOM_TAIL_OFFSETS = {388, 392, 404, 408, 412, 416, 420}
TARGETS = {
    0x00418270,
    0x004182A0,
    0x004182C0,
    0x00418350,
    0x00418390,
    0x00418470,
    0x004187B0,
    0x004190E0,
    0x00419200,
    0x004194F0,
    0x0044A0D0,
    0x00449E40,
    0x00449F90,
    0x004B8670,
    0x004B73B0,
    0x004B9590,
    0x004BCFD0,
    0x004C4700,
    0x004C4AA0,
    0x004C4B40,
    0x004C4C30,
    0x004C5670,
    0x004C7790,
    0x004C7850,
    0x004C7920,
    0x0052D560,
    0x00530E20,
    0x00530550,
    0x005176D0,
    0x00517D80,
    0x00517DE0,
    0x0053AAC0,
    0x0053AAF0,
    0x00576450,
    0x0052B900,
    0x0052B9A0,
    0x00519E60,
    0x005609B0,
}
GLOBAL_TARGETS = {
    0x00661684,
    0x00661688,
    0x00680820,
    0x00680828,
    0x00680AB4,
    0x00680AB8,
    0x00814FB0,
    0x008220CC,
    0x0082271C,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {"address": hex_ea(ea), "missing": True}
    return {
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": [
            {
                "site": hex_ea(ref),
                "function": hex_ea(ida_funcs.get_func(ref).start_ea),
                "name": ida_funcs.get_func_name(ida_funcs.get_func(ref).start_ea),
            }
            for ref in idautils.CodeRefsTo(function.start_ea, False)
            if ida_funcs.get_func(ref)
        ],
        "data_refs": [hex_ea(ref) for ref in idautils.DataRefsTo(function.start_ea)],
        "pseudocode": decompile(function.start_ea),
    }


def scan_room_tail_offsets():
    matches = {offset: [] for offset in sorted(ROOM_TAIL_OFFSETS)}
    matched_functions = set()
    for function_ea in idautils.Functions(SCAN_START, SCAN_END):
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        for item_ea in idautils.FuncItems(function.start_ea):
            for operand_index in range(8):
                operand_type = idc.get_operand_type(item_ea, operand_index)
                if operand_type not in (idc.o_displ, idc.o_phrase):
                    continue
                value = idc.get_operand_value(item_ea, operand_index)
                if value not in ROOM_TAIL_OFFSETS:
                    continue
                matched_functions.add(function.start_ea)
                matches[value].append(
                    {
                        "address": hex_ea(item_ea),
                        "function": hex_ea(function.start_ea),
                        "name": ida_funcs.get_func_name(function.start_ea),
                        "operand": operand_index,
                        "text": ida_lines.tag_remove(
                            idc.generate_disasm_line(item_ea, 0) or ""
                        ),
                    }
                )
    return matches, matched_functions


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    offset_matches, matched_functions = scan_room_tail_offsets()
    global_reference_functions = set()
    for global_ea in GLOBAL_TARGETS:
        for reference_ea in idautils.DataRefsTo(global_ea):
            function = ida_funcs.get_func(reference_ea)
            if function:
                global_reference_functions.add(function.start_ea)
    selected = TARGETS | matched_functions | global_reference_functions
    report = {
        "offset_matches": {str(key): value for key, value in offset_matches.items()},
        "matched_functions": [hex_ea(ea) for ea in sorted(matched_functions)],
        "global_reference_functions": [
            hex_ea(ea) for ea in sorted(global_reference_functions)
        ],
        "functions": {
            hex_ea(ea): function_record(ea) for ea in sorted(selected)
        },
        "global_xrefs": {
            hex_ea(ea): {
                "name": idc.get_name(ea),
                "data_refs": [hex_ea(ref) for ref in idautils.DataRefsTo(ea)],
                "code_refs": [hex_ea(ref) for ref in idautils.CodeRefsTo(ea, False)],
            }
            for ea in sorted(GLOBAL_TARGETS)
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GEOMOD_SURFACE_BRANCH functions=%d matches=%d"
        % (
            len(report["functions"]),
            sum(len(items) for items in report["offset_matches"].values()),
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
