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


STRING_FRAGMENTS = (
    "VSFX",
    "SFXO",
    "Incompatible .vfx version",
    "$VFX Filename:",
    ".vfx",
)

MAGIC_VALUES = {
    "VSFX": 0x58465356,
    "SFXO": 0x4F584653,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:250000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_summary(function_ea, include_pseudocode=True):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return None
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea) if include_pseudocode else "",
    }


def collect_string_references():
    matches = []
    function_starts = set()
    for string in idautils.Strings():
        value = str(string)
        if not any(fragment.lower() in value.lower() for fragment in STRING_FRAGMENTS):
            continue
        references = []
        for reference_ea in sorted(set(idautils.DataRefsTo(string.ea)) | set(idautils.CodeRefsTo(string.ea, False))):
            function = ida_funcs.get_func(reference_ea)
            if function:
                function_starts.add(function.start_ea)
            references.append(
                {
                    "address": hex_ea(reference_ea),
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                }
            )
        matches.append(
            {
                "value": value,
                "address": hex_ea(string.ea),
                "references": references,
            }
        )
    return matches, function_starts


def collect_magic_references():
    result = {name: [] for name in MAGIC_VALUES}
    function_starts = set()
    seen = {name: set() for name in MAGIC_VALUES}
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            for operand_index in range(8):
                operand_type = idc.get_operand_type(ea, operand_index)
                if operand_type == 0:
                    break
                operand_value = idc.get_operand_value(ea, operand_index)
                for name, magic_value in MAGIC_VALUES.items():
                    if operand_value != magic_value or ea in seen[name]:
                        continue
                    seen[name].add(ea)
                    function = ida_funcs.get_func(ea)
                    if function:
                        function_starts.add(function.start_ea)
                    result[name].append(
                        {
                            "address": hex_ea(ea),
                            "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                            "function_start": hex_ea(function.start_ea) if function else "",
                            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                        }
                    )
    return result, function_starts


def direct_call_neighbors(function_starts):
    callers = set()
    callees = set()
    edges = []
    for function_start in sorted(function_starts):
        function = ida_funcs.get_func(function_start)
        if not function:
            continue
        for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
            caller = ida_funcs.get_func(reference_ea)
            if caller:
                callers.add(caller.start_ea)
                edges.append(
                    {
                        "kind": "caller",
                        "from": hex_ea(caller.start_ea),
                        "at": hex_ea(reference_ea),
                        "to": hex_ea(function.start_ea),
                    }
                )
        for ea in idautils.FuncItems(function.start_ea):
            for target_ea in idautils.CodeRefsFrom(ea, False):
                callee = ida_funcs.get_func(target_ea)
                if callee and callee.start_ea != function.start_ea:
                    callees.add(callee.start_ea)
                    edges.append(
                        {
                            "kind": "callee",
                            "from": hex_ea(function.start_ea),
                            "at": hex_ea(ea),
                            "to": hex_ea(callee.start_ea),
                        }
                    )
    return callers, callees, edges


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    string_references, string_functions = collect_string_references()
    magic_references, magic_functions = collect_magic_references()
    seed_functions = string_functions | magic_functions
    callers, callees, edges = direct_call_neighbors(seed_functions)

    # The seed routines carry the format checks. Their direct callers normally
    # own file setup, while direct callees expose record readers. Capture both
    # without recursively flooding the report with unrelated engine code.
    all_functions = seed_functions | callers | callees
    functions = {}
    for function_start in sorted(all_functions):
        summary = function_summary(function_start, function_start in seed_functions or function_start in callers)
        if summary:
            functions[hex_ea(function_start)] = summary

    report = {
        "idb_path": idc.get_idb_path(),
        "string_references": string_references,
        "magic_references": magic_references,
        "seed_functions": [hex_ea(ea) for ea in sorted(seed_functions)],
        "edges": edges,
        "functions": functions,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_VFX_SEEDS=%d" % len(seed_functions))
    print("UNREALRED_IDA_VFX_CALLERS=%d" % len(callers))
    print("UNREALRED_IDA_VFX_CALLEES=%d" % len(callees))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
