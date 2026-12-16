import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


TARGET_SECTION_TYPE = 0x00050000
TARGET_STRING_PARTS = ("clutter.tbl", "$V3D Filename", "$Class Name")
DIRECT_TARGETS = {
    "clutter_table_load": 0x00413CF0,
    "clutter_table_record_parse": 0x00413DD0,
    "rfl_clutter_section_load": 0x004829E0,
    "clutter_class_resolve": 0x00415BD0,
    "clutter_create": 0x00415190,
    "clutter_skin_apply": 0x00415DF0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:50000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_disassembly(function):
    if not function:
        return []
    return [
        {
            "address": hex_ea(item_ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
        }
        for item_ea in idautils.FuncItems(function.start_ea)
    ]


def collect_callers(function_ea, hexrays_available):
    callers = {}
    for call_ea in idautils.CodeRefsTo(function_ea, False):
        function = ida_funcs.get_func(call_ea)
        if function:
            callers.setdefault(function.start_ea, []).append(call_ea)
    return [
        {
            "start": hex_ea(caller_ea),
            "name": ida_funcs.get_func_name(caller_ea),
            "call_sites": [hex_ea(call_ea) for call_ea in call_sites],
            "pseudocode": decompile(caller_ea) if hexrays_available else "",
        }
        for caller_ea, call_sites in sorted(callers.items())
    ]


def collect_function(function_ea, match_sites, hexrays_available):
    function = ida_funcs.get_func(function_ea)
    return {
        "start": hex_ea(function.start_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "match_sites": [hex_ea(ea) for ea in match_sites],
        "pseudocode": decompile(function.start_ea) if hexrays_available else "",
        "disassembly": collect_disassembly(function),
        "callers": collect_callers(function.start_ea, hexrays_available),
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    hexrays_available = ida_hexrays.init_hexrays_plugin()

    immediate_matches = {}
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        for item_ea in idautils.FuncItems(function.start_ea):
            if any(
                idc.get_operand_value(item_ea, operand_index) == TARGET_SECTION_TYPE
                for operand_index in range(4)
            ):
                immediate_matches.setdefault(function.start_ea, []).append(item_ea)

    string_matches = []
    for string in idautils.Strings():
        value = str(string)
        if not any(part.lower() in value.lower() for part in TARGET_STRING_PARTS):
            continue
        references = []
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            references.append(
                {
                    "reference": hex_ea(reference_ea),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                    "pseudocode": decompile(function.start_ea) if function and hexrays_available else "",
                }
            )
        string_matches.append(
            {
                "address": hex_ea(string.ea),
                "value": value,
                "references": references,
            }
        )

    direct_targets = {}
    for label, target_ea in DIRECT_TARGETS.items():
        function = ida_funcs.get_func(target_ea)
        direct_targets[label] = {
            "address": hex_ea(target_ea),
            "function_start": hex_ea(function.start_ea) if function else "",
            "name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "pseudocode": decompile(function.start_ea) if function and hexrays_available else "",
            "disassembly": collect_disassembly(function),
            "callers": collect_callers(function.start_ea, hexrays_available) if function else [],
        }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "hexrays_available": bool(hexrays_available),
                "section_type": hex_ea(TARGET_SECTION_TYPE),
                "section_functions": [
                    collect_function(function_ea, match_sites, hexrays_available)
                    for function_ea, match_sites in sorted(immediate_matches.items())
                ],
                "string_matches": string_matches,
                "direct_targets": direct_targets,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    print(
        "UNREALRED_IDA_RFL_CLUTTER sections=%d strings=%d"
        % (len(immediate_matches), len(string_matches))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
