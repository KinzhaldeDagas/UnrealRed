"""Probe RF.exe trigger lifecycle ownership used by in-game HUD targets."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "rfl_trigger_section_load": 0x00482D10,
    "player_trigger_scan_owner": 0x004DAE00,
    "trigger_projectile_contact": 0x00476060,
    "trigger_player_overlap_update": 0x004BE850,
    "trigger_auto_update": 0x00504350,
    "trigger_runtime_create": 0x00504660,
    "trigger_test_and_update": 0x00504B30,
    "trigger_weapon_contact": 0x005050C0,
    "trigger_entity_update": 0x005051D0,
    "trigger_reset_update": 0x005052B0,
    "trigger_activate_forward_by_uid": 0x00505320,
    "trigger_activate_reverse_by_uid": 0x00505340,
    "trigger_commit_activation": 0x00505360,
    "trigger_dispatch_links": 0x005054C0,
    "trigger_activation_eligible": 0x005059A0,
    "trigger_is_auto": 0x00505CC0,
    "trigger_update_all": 0x00506E20,
    "hud_target_arm_red": 0x0044CB80,
    "hud_target_remove": 0x0044CA90,
    "mission_activate_target_forward": 0x004F73F0,
    "mission_activate_target_reverse": 0x004F74A0,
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
        return {"address": hex_ea(ea), "function_start": "", "function_name": ""}
    start = function.start_ea
    callers = []
    for reference_ea in idautils.CodeRefsTo(start, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append({
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea),
                "function_name": ida_funcs.get_func_name(caller.start_ea),
            })
    callees = []
    for item_ea in idautils.FuncItems(start):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target = ida_funcs.get_func(target_ea)
            if target:
                callees.append({
                    "reference": hex_ea(item_ea),
                    "function_start": hex_ea(target.start_ea),
                    "function_name": ida_funcs.get_func_name(target.start_ea),
                })
    return {
        "address": hex_ea(ea),
        "function_start": hex_ea(start),
        "function_name": ida_funcs.get_func_name(start),
        "function_comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(start),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            }
            for item_ea in idautils.FuncItems(start)
            if ida_bytes.is_code(ida_bytes.get_flags(item_ea))
        ],
        "callers": callers,
        "callees": callees,
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)


try:
    main()
except Exception:
    traceback.print_exc()
    idc.qexit(1)
idc.qexit(0)
