import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_ua
import idautils
import idc


ENTITY_TABLE_PARSER = 0x00423760
ENTITY_INFO_SPINE_ADJUSTMENT_OFFSET = 0x1414


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:200000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return None

    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append(
                {
                    "call_site": hex_ea(reference_ea),
                    "function_start": hex_ea(caller.start_ea),
                    "function_name": ida_funcs.get_func_name(caller.start_ea),
                }
            )

    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "callers": callers,
        "disassembly": [
            {
                "address": hex_ea(ea),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
            }
            for ea in idautils.FuncItems(function.start_ea)
        ],
    }


def operand_is_written(ea, operand_index):
    if operand_index != 0:
        return False
    mnemonic = (idc.print_insn_mnem(ea) or "").lower()
    return mnemonic in {
        "mov",
        "movzx",
        "movsx",
        "add",
        "sub",
        "adc",
        "sbb",
        "and",
        "or",
        "xor",
        "inc",
        "dec",
        "fst",
        "fstp",
        "fist",
        "fistp",
        "pop",
    }


def spine_adjustment_field_accesses():
    results = {}
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            for operand_index in range(8):
                operand_type = idc.get_operand_type(ea, operand_index)
                if operand_type == 0:
                    break
                if operand_type not in (ida_ua.o_mem, ida_ua.o_displ):
                    continue
                if idc.get_operand_value(ea, operand_index) != ENTITY_INFO_SPINE_ADJUSTMENT_OFFSET:
                    continue
                function = ida_funcs.get_func(ea)
                if not function:
                    continue
                record = results.setdefault(
                    function.start_ea,
                    {
                        "start": hex_ea(function.start_ea),
                        "end": hex_ea(function.end_ea),
                        "name": ida_funcs.get_func_name(function.start_ea),
                        "hits": [],
                    },
                )
                record["hits"].append(
                    {
                        "address": hex_ea(ea),
                        "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                        "operand": operand_index,
                        "destination": operand_is_written(ea, operand_index),
                    }
                )

    for record in results.values():
        record["pseudocode"] = decompile(int(record["start"], 16))
    return [results[ea] for ea in sorted(results)]


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    report = {
        "idb_path": idc.get_idb_path(),
        "parser": function_record(ENTITY_TABLE_PARSER),
        "layout": {
            "entity_info_stride": "0x1514",
            "weapon_specific_spine_adjustments_offset": "0x1414",
            "weapon_specific_spine_adjustments_count": 64,
            "default_value": 0.0,
        },
        "field_accesses": spine_adjustment_field_accesses(),
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_SPINE_ADJUSTMENT consumers=%d" % len(report["field_accesses"]))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
