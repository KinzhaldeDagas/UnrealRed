"""Read-only probe for RF trigger-auto ownership and activation semantics."""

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
    "entity_player_use_target_runtime_admission": 0x00434010,
    "entity_player_use_target_admission": 0x0040DB70,
    "entity_player_use_target_predicate": 0x0040DA80,
    "rfl_level_load": 0x0047C6C0,
    "trigger_collision_pair_filter": 0x004BFBE0,
    "player_use_owner": 0x004DAE00,
    "trigger_runtime_create": 0x00504660,
    "trigger_test_and_update": 0x00504B30,
    "trigger_entity_scan": 0x005051D0,
    "trigger_commit_activation": 0x00505360,
    "trigger_dispatch_links": 0x005054C0,
    "trigger_auto_linked_object_use_scan": 0x00505720,
    "trigger_activation_eligible": 0x005059A0,
    "trigger_is_auto": 0x00505CC0,
}

WINDOWS = {
    "entity_player_use_target_admission": (0x0040DB70, 0x0040DBD0),
    "entity_player_use_target_predicate": (0x0040DA80, 0x0040DB80),
    "level_load_auto_registration": (0x0047D590, 0x0047D650),
    "player_use_primary_trigger_routing": (0x004DB050, 0x004DB0A0),
    "player_use_fallback_trigger_routing": (0x004DB5A0, 0x004DB5F0),
    "trigger_collision_auto_exclusion": (0x004BFBE0, 0x004BFC50),
    "trigger_test_auto_bypass": (0x00504BE0, 0x00504C40),
    "entity_scan_auto_exclusion": (0x005051E0, 0x00505230),
    "auto_link_use_scan": (0x00505720, 0x00505830),
    "eligible_mode_and_flags": (0x00505B30, 0x00505CE0),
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
        "callers": callers,
        "callees": callees,
    }


def instruction_window(start_ea, end_ea):
    rows = []
    ea = idc.next_head(start_ea - 1, end_ea)
    while ea != idc.BADADDR and ea < end_ea:
        if ida_bytes.is_code(ida_bytes.get_flags(ea)):
            targets = list(idautils.CodeRefsFrom(ea, False))
            rows.append({
                "address": hex_ea(ea),
                "disassembly": idc.generate_disasm_line(ea, 0) or "",
                "code_targets": [hex_ea(target) for target in targets],
                "comment": ida_bytes.get_cmt(ea, True) or "",
            })
        ea = idc.next_head(ea, end_ea)
    return rows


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
        "targets": {
            label: function_record(ea)
            for label, ea in sorted(TARGETS.items())
        },
        "windows": {
            label: instruction_window(start_ea, end_ea)
            for label, (start_ea, end_ea) in sorted(WINDOWS.items())
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_AUTO_TRIGGER_PROBE targets=%d windows=%d sha256=%s"
        % (len(TARGETS), len(WINDOWS), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
