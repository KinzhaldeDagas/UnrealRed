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


TARGETS = {
    "character_instance_advance_animations": 0x00586890,
    "character_instance_find_or_add_action_record": 0x00587260,
    "character_instance_remove_action_record": 0x005873C0,
    "character_instance_start_action": 0x005875B0,
    "character_instance_reset_actions": 0x00587840,
}

LAYOUT = {
    "active_record_count": 0x12D0,
    "active_records": 0x12D4,
    "record_stride": 0x0C,
    "record_animation_index": 0x00,
    "record_current_time_ticks": 0x04,
    "record_mix_percent": 0x08,
    "animation_to_freeze_record_index": 0x1CFC,
    "animation_alone_record_index": 0x1D00,
    "holding_last_action_frame": 0x1D4C,
    "character_definition": 0x1D50,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:240000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return None

    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        callers.append(
            {
                "call_site": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea) if caller else None,
                "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else None,
            }
        )

    disassembly = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        disassembly.append(
            {
                "address": hex_ea(ea),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                "comment": idc.get_cmt(ea, 1) or "",
            }
        )

    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "function_comment": idc.get_func_cmt(function.start_ea, 1) or "",
        "callers": callers,
        "disassembly": disassembly,
        "pseudocode": decompile(function.start_ea),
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
        "layout": {key: hex(value) for key, value in LAYOUT.items()},
        "verified_contract": {
            "record_identity": "resolved Character definition VMesh animation index",
            "capacity": 16,
            "find_or_add_comparison": "record.animation_index == requested_animation_index",
            "start_reuses_exact_resolved_animation": True,
            "non_hold_start_clears_existing_freeze_designation": False,
            "removal_repairs_freeze_and_animation_alone_indices": True,
        },
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_ANIMATION_RECORD_IDENTITY targets=%d" % len(TARGETS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
