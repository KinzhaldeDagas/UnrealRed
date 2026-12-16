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
    "character_instance_advance": 0x00586890,
    "active_record_remove": 0x005873C0,
    "character_render_morph_select": 0x005A2570,
    "morph_dispatch": 0x005A4410,
    "rfa_morph_sample": 0x005BAC50,
    "rfa_start_tick": 0x005BB380,
    "rfa_end_tick": 0x005BB3A0,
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
        return None
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": [
            {
                "call_site": hex_ea(ref),
                "function_start": hex_ea(ida_funcs.get_func(ref).start_ea),
                "function_name": ida_funcs.get_func_name(ida_funcs.get_func(ref).start_ea),
            }
            for ref in idautils.CodeRefsTo(function.start_ea, False)
            if ida_funcs.get_func(ref)
        ],
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(item),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(item, 0) or ""),
            }
            for item in idautils.FuncItems(function.start_ea)
        ],
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path")
    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    report = {
        "idb_path": idc.get_idb_path(),
        "targets": {name: function_record(ea) for name, ea in TARGETS.items()},
        "endpoint_contract": {
            "cyclic": "phase is wrapped below 1 before current_tick reconstruction",
            "ordinary_action": "record mix is cleared at or beyond end and then record is removed",
            "hold_last_action": "record current_tick is clamped to exact end and whole-instance advancement freezes",
            "render": "first active morph-bearing record is dispatched without mix or endpoint filtering",
        },
    }
    with open(output_path, "w", encoding="utf-8") as output_file:
        json.dump(report, output_file, indent=2, sort_keys=True)
    print("UNREALRED_IDA_RFA_V7_ENDPOINT_OWNER targets=%d" % len(TARGETS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
