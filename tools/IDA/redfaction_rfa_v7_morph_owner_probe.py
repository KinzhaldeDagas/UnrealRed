import json
import os
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


TARGETS = {
    "character_render_morph_branch": 0x005A2570,
    "morph_dispatcher": 0x005A4410,
    "rfa_morph_sampler": 0x005BAC50,
    "skeleton_has_morph_data": 0x005BB350,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:300000] if result else ""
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

    callees = []
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            target = ida_funcs.get_func(target_ea)
            if target and target.start_ea != function.start_ea:
                callees.append(
                    {
                        "call_site": hex_ea(ea),
                        "function_start": hex_ea(target.start_ea),
                        "function_name": ida_funcs.get_func_name(target.start_ea),
                    }
                )

    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": callers,
        "callees": callees,
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(ea),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
            }
            for ea in idautils.FuncItems(function.start_ea)
        ],
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
        "expected_edges": [
            ["character_render_morph_branch", "morph_dispatcher"],
            ["morph_dispatcher", "rfa_morph_sampler"],
        ],
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_RFA_V7_MORPH_OWNER targets=%d" % len(TARGETS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
