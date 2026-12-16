import json
import os
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


TARGET_SECTION_TYPE = 0x00000300
DIRECT_TARGETS = {
    "rfl_load_lights_section": 0x0047E800,
    "light_record_constructor": 0x0047B880,
    "light_record_parse": 0x0047AAC0,
    "light_profile_apply": 0x0047B7D0,
    "light_runtime_initialize": 0x0047B080,
    "runtime_point_light_create": 0x00527470,
    "runtime_spot_light_create": 0x00527560,
    "runtime_tube_light_create": 0x00527670,
    "runtime_spot_cone_assign": 0x00527C70,
    "runtime_light_set_enabled": 0x005279D0,
    "light_post_load_register": 0x00556340,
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
            "call_sites": [hex_ea(call_ea) for call_ea in callers[caller_ea]],
            "pseudocode": decompile(caller_ea) if hexrays_available else "",
        }
        for caller_ea in sorted(callers)
    ]


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)

    ida_auto.auto_wait()
    hexrays_available = ida_hexrays.init_hexrays_plugin()
    matches_by_function = {}
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue

        matching_instructions = []
        for item_ea in idautils.FuncItems(function.start_ea):
            for operand_index in range(4):
                if idc.get_operand_value(item_ea, operand_index) == TARGET_SECTION_TYPE:
                    matching_instructions.append(item_ea)
                    break

        if matching_instructions:
            matches_by_function[function.start_ea] = matching_instructions

    functions = []
    for function_ea in sorted(matches_by_function):
        function = ida_funcs.get_func(function_ea)
        functions.append(
            {
                "start": hex_ea(function_ea),
                "name": ida_funcs.get_func_name(function_ea),
                "match_sites": [hex_ea(ea) for ea in matches_by_function[function_ea]],
                "pseudocode": decompile(function_ea) if hexrays_available else "",
                "disassembly": collect_disassembly(function),
                "callers": collect_callers(function_ea, hexrays_available),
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
                "functions": functions,
                "direct_targets": direct_targets,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    print("UNREALRED_IDA_RFL_LIGHT functions=%d" % len(functions))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
