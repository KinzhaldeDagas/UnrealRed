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


TARGETS = {
    "corpse_from_handle": 0x004174C0,
    "corpse_restore_mesh": 0x00417530,
    "corpse_apply_transferred_action": 0x0041CD30,
    "corpse_create": 0x0041D2D0,
    "corpse_count": 0x0041DB30,
    "corpse_eviction_candidate": 0x0041DBE0,
    "corpse_update_candidate": 0x0041DFE0,
    "corpse_destroy": 0x0041E310,
    "corpse_update_candidate_2": 0x0041E360,
    "corpse_update_candidate_3": 0x0041E520,
    "corpse_update_candidate_4": 0x0041E890,
    "death_finalizer": 0x00420140,
    "death_update_owner": 0x00429820,
    "ai_exact_action_cancel": 0x0040BC90,
    "held_action_request_bridge": 0x004352A0,
    "scripted_state_action_operator": 0x004FE270,
}

DISPLACEMENTS = {
    "corpse_state_anim_0x2b4": 0x2B4,
    "corpse_action_anim_0x2b8": 0x2B8,
    "corpse_drop_anim_0x2bc": 0x2BC,
    "corpse_carry_anim_0x2c0": 0x2C0,
    "corpse_pose_0x2c4": 0x2C4,
    "entity_runtime_flags_0x810": 0x810,
}

GLOBALS = {
    "dash_corpse_list_anchor": 0x005CABB8,
    "local_corpse_list_tail": 0x00681D88,
    "local_corpse_list_sentinel": 0x00681AF8,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:240000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(target_ea):
    function = ida_funcs.get_func(target_ea)
    if not function:
        return None
    callers = []
    for ref in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(ref)
        callers.append({
            "reference": hex_ea(ref),
            "function_start": hex_ea(caller.start_ea) if caller else None,
            "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else None,
        })
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "callers": callers,
    }


def scan_direct_displacement(displacement):
    functions = {}
    for segment_start in idautils.Segments():
        for ea in idautils.Heads(segment_start, idc.get_segm_end(segment_start)):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            for operand_index in range(8):
                operand_type = idc.get_operand_type(ea, operand_index)
                if operand_type == 0:
                    break
                if operand_type not in (ida_ua.o_mem, ida_ua.o_displ):
                    continue
                if idc.get_operand_value(ea, operand_index) != displacement:
                    continue
                function = ida_funcs.get_func(ea)
                if not function:
                    continue
                record = functions.setdefault(function.start_ea, {
                    "start": hex_ea(function.start_ea),
                    "end": hex_ea(function.end_ea),
                    "name": ida_funcs.get_func_name(function.start_ea),
                    "hits": [],
                })
                record["hits"].append({
                    "address": hex_ea(ea),
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                    "operand": operand_index,
                })
    for function_ea, record in functions.items():
        record["pseudocode"] = decompile(function_ea)
    return [functions[ea] for ea in sorted(functions)]


def global_xrefs(ea):
    records = []
    for ref in idautils.XrefsTo(ea, 0):
        function = ida_funcs.get_func(ref.frm)
        records.append({
            "reference": hex_ea(ref.frm),
            "function_start": hex_ea(function.start_ea) if function else None,
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else None,
            "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ref.frm, 0) or ""),
            "pseudocode": decompile(function.start_ea) if function else "",
        })
    return records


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
        "direct_displacements": {
            label: scan_direct_displacement(value)
            for label, value in DISPLACEMENTS.items()
        },
        "global_xrefs": {label: global_xrefs(ea) for label, ea in GLOBALS.items()},
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print("UNREALRED_IDA_CORPSE_SCRIPTED targets=%d displacements=%d globals=%d" % (
        len(TARGETS), len(DISPLACEMENTS), len(GLOBALS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
