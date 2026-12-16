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
    "fpgun_dispatch": 0x004E6070,
    "fpgun_sound_replacement": 0x004E61D0,
    "fpgun_fire_request": 0x004E6E30,
    "fpgun_reload_request": 0x004E6FE0,
    "fpgun_idle_cleanup": 0x004E70A0,
    "fpgun_holster_request": 0x004E71E0,
    "fpgun_draw_request": 0x004E72C0,
    "fpgun_frame_update": 0x004E7A10,
    "fpgun_present_and_complete": 0x004E8A70,
    "fpgun_action_remaining_gate": 0x004EBC30,
    "fpgun_custom_busy": 0x004EBFC0,
    "fpgun_weapon_action_blocker": 0x004E6DD0,
    "player_weapon_input": 0x004DF6C0,
    "weapon_switch_request": 0x004DF180,
    "reload_gameplay_owner": 0x00431790,
    "body_draw_owner": 0x00436750,
    "body_holster_owner": 0x00436800,
    "input_update_owner": 0x004E1060,
    "input_release_owner": 0x004E1FE0,
    "input_aux_owner": 0x004EAF20,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:240000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def xrefs_to(target_ea):
    records = []
    for reference_ea in idautils.CodeRefsTo(target_ea, False):
        function = ida_funcs.get_func(reference_ea)
        records.append({
            "call_site": hex_ea(reference_ea),
            "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "caller_pseudocode": decompile(function.start_ea) if function else "",
        })
    return records


def function_record(target_ea):
    function = ida_funcs.get_func(target_ea)
    if not function:
        return None
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "callers": xrefs_to(function.start_ea),
    }


def disassembly_window(center_ea, before=0x50, after=0x50):
    records = []
    ea = idc.prev_head(center_ea, center_ea - before)
    while ea != idc.BADADDR and ea < center_ea + after:
        records.append({
            "address": hex_ea(ea),
            "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        })
        ea = idc.next_head(ea, center_ea + after)
    return records


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump({
            "idb_path": idc.get_idb_path(),
            "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
            "all_dispatch_callers": xrefs_to(TARGETS["fpgun_dispatch"]),
            "all_activity_callers": xrefs_to(TARGETS["fpgun_action_remaining_gate"]),
            "all_sound_replacement_callers": xrefs_to(TARGETS["fpgun_sound_replacement"]),
            "orphan_dispatch_0x4ebbe6_window": disassembly_window(0x004EBBE6),
        }, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_FPGUN_CONFLICT targets=%d" % len(TARGETS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
