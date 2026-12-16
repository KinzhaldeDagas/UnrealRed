import json
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_name
import ida_ua
import idautils
import idc


# Pinned RF.exe parser global. Dash Faction corroborates the layout, but its
# bound runtime address belongs to a different executable image.
ENTITY_INFO_ARRAY = 0x00683548
ENTITY_INFO_STRIDE = 0x1514
ENTITY_INFO_SPINE_ADJUSTMENT_OFFSET = 0x1414
ENTITY_RUNTIME_INFO_OFFSET = 0x294
ENTITY_RUNTIME_INFO_INDEX_OFFSET = 0x298
ENTITY_RUNTIME_INFO2_OFFSET = 0x29C


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result) if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def callers_of(function_ea):
    callers = []
    for reference_ea in idautils.CodeRefsTo(function_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        callers.append(
            {
                "call_site": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea) if caller else None,
                "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else None,
            }
        )
    return callers


def callees_of(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return []

    callees = []
    seen = set()
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        for target in idautils.CodeRefsFrom(ea, False):
            target_function = ida_funcs.get_func(target)
            if not target_function or target_function.start_ea in seen:
                continue
            seen.add(target_function.start_ea)
            callees.append(
                {
                    "call_site": hex_ea(ea),
                    "function_start": hex_ea(target_function.start_ea),
                    "function_name": ida_funcs.get_func_name(target_function.start_ea),
                }
            )
    return callees


def matching_instructions(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return []

    matches = []
    interesting_values = {
        ENTITY_INFO_ARRAY,
        ENTITY_INFO_STRIDE,
        ENTITY_INFO_SPINE_ADJUSTMENT_OFFSET,
        ENTITY_RUNTIME_INFO_OFFSET,
        ENTITY_RUNTIME_INFO_INDEX_OFFSET,
        ENTITY_RUNTIME_INFO2_OFFSET,
    }
    for ea in idautils.FuncItems(function.start_ea):
        for operand_index in range(8):
            operand_type = idc.get_operand_type(ea, operand_index)
            if operand_type == ida_ua.o_void:
                break
            if idc.get_operand_value(ea, operand_index) not in interesting_values:
                continue
            matches.append(
                {
                    "address": hex_ea(ea),
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                    "operand": operand_index,
                    "value": hex_ea(idc.get_operand_value(ea, operand_index)),
                }
            )
    return matches


def candidate_reason(pseudocode, instructions):
    reasons = []
    normalized = pseudocode.replace(" ", "")
    decimal_needles = {
        "entity_info_array": str(ENTITY_INFO_ARRAY),
        "entity_info_stride": str(ENTITY_INFO_STRIDE),
        "spine_adjustment_offset": str(ENTITY_INFO_SPINE_ADJUSTMENT_OFFSET),
        "runtime_info_offset": str(ENTITY_RUNTIME_INFO_OFFSET),
        "runtime_info_index_offset": str(ENTITY_RUNTIME_INFO_INDEX_OFFSET),
        "runtime_info2_offset": str(ENTITY_RUNTIME_INFO2_OFFSET),
    }
    for reason, needle in decimal_needles.items():
        if needle in normalized:
            reasons.append(reason)

    # Hex-Rays commonly folds the weapon slot into either side of an addition.
    if re.search(r"(?:5140\s*\+\s*4\s*\*|4\s*\*[^;\n]+\+\s*5140)", pseudocode):
        reasons.append("spine_adjustment_index_expression")
    if any(match["value"] == hex_ea(ENTITY_INFO_SPINE_ADJUSTMENT_OFFSET) for match in instructions):
        reasons.append("spine_adjustment_instruction")
    if any(match["value"] == hex_ea(ENTITY_INFO_ARRAY) for match in instructions):
        reasons.append("entity_info_array_instruction")
    return sorted(set(reasons))


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    candidates = []
    for function_ea in idautils.Functions():
        pseudocode = decompile(function_ea)
        instructions = matching_instructions(function_ea)
        reasons = candidate_reason(pseudocode, instructions)
        if not reasons:
            continue
        function = ida_funcs.get_func(function_ea)
        candidates.append(
            {
                "start": hex_ea(function.start_ea),
                "end": hex_ea(function.end_ea),
                "name": ida_funcs.get_func_name(function.start_ea),
                "reasons": reasons,
                "instructions": instructions,
                "callers": callers_of(function.start_ea),
                "callees": callees_of(function.start_ea),
                "pseudocode": pseudocode[:200000],
            }
        )

    report = {
        "idb_path": idc.get_idb_path(),
        "layout": {
            "entity_info_array": hex_ea(ENTITY_INFO_ARRAY),
            "entity_info_stride": hex(ENTITY_INFO_STRIDE),
            "spine_adjustment_offset": hex(ENTITY_INFO_SPINE_ADJUSTMENT_OFFSET),
            "runtime_info_offset": hex(ENTITY_RUNTIME_INFO_OFFSET),
            "runtime_info_index_offset": hex(ENTITY_RUNTIME_INFO_INDEX_OFFSET),
            "runtime_info2_offset": hex(ENTITY_RUNTIME_INFO2_OFFSET),
        },
        "candidates": candidates,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_ANIMATION_SPINE_DATAFLOW candidates=%d" % len(candidates))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
