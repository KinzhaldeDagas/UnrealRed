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
    "fpgun_dispatch_action": 0x004E6070,
    "fpgun_action_sound_cleanup": 0x004E61D0,
    "fpgun_request_primary_or_alt_fire": 0x004E6E30,
    "fpgun_request_fire_fail": 0x004E6FB0,
    "fpgun_request_reload": 0x004E6FE0,
    "fpgun_idle_action_cleanup": 0x004E70A0,
    "fpgun_request_holster": 0x004E71E0,
    "fpgun_request_draw": 0x004E72C0,
    "fpgun_dispatch_mesh_tag_accessor": 0x00565180,
    "fpgun_dispatch_mesh_context_forwarder": 0x00565020,
    "fpgun_idle_cleanup_vmesh_operation": 0x00565040,
    "fpgun_vmesh_action_start": 0x00564F90,
    "fpgun_vmesh_action_remaining": 0x00564FC0,
    "fpgun_vmesh_advance": 0x00564F30,
    "fpgun_vmesh_state_reset": 0x00565000,
    "fpgun_vmesh_state_blend": 0x00564F60,
    "fpgun_vmesh_inner_advance": 0x00562A10,
    "fpgun_vmesh_inner_state_reset": 0x00562D40,
    "fpgun_vmesh_inner_state_blend": 0x00562A70,
    "fpgun_vmesh_type2_advance": 0x00586890,
    "fpgun_vmesh_type3_advance": 0x005CDB90,
    "fpgun_vmesh_type3_complete": 0x005CDF20,
    "fpgun_vmesh_type3_child_advance": 0x005BF810,
    "fpgun_vmesh_type3_child_interval_update": 0x005BF380,
    "fpgun_vmesh_type3_child_reset_candidate": 0x005BF0B0,
    "fpgun_vmesh_type3_child_setup_candidate": 0x005BC660,
    "fpgun_vmesh_type3_child_activate_candidate": 0x005BDEE0,
    "fpgun_vmesh_type3_child_interval_scheduler": 0x005BC330,
    "fpgun_vmesh_type3_child_timeline_branch": 0x005BD420,
    "fpgun_vmesh_type3_child_timeline_fallback": 0x005BCC60,
    "fpgun_vmesh_type3_child_interval_slice": 0x005BCFA0,
    "fpgun_vmesh_type3_child_aux_sample": 0x005F9200,
    "fpgun_vmesh_type3_child_descriptor_initialize": 0x005B2500,
    "fpgun_vmesh_type3_child_aux_create": 0x005F8DE0,
    "fpgun_vmesh_type3_child_aux_advance": 0x005F8E80,
    "fpgun_vmesh_type3_child_parent_setup": 0x005CA330,
    "vmesh_type3_parent_factory": 0x00561DE0,
    "vmesh_wrapper_loader": 0x005641A0,
    "fpgun_vmesh_asset_initialize": 0x004E6880,
    "active_fpgun_mesh_loader": 0x00563EC0,
    "active_fpgun_mesh_factory": 0x00561C50,
    "fpgun_special_wrapper_initializer": 0x004ECD10,
    "fpgun_special_wrapper_create_contextual": 0x004ED200,
    "fpgun_special_wrapper_create_fallback": 0x004ED590,
    "fpgun_vmesh_inner_context": 0x00562DC0,
    "fpgun_vmesh_inner_action_start": 0x00562B10,
    "fpgun_vmesh_inner_action_remaining": 0x00562BE0,
    "fpgun_vmesh_idle_cleanup_inner": 0x00562E40,
    "fpgun_vmesh_type3_start_side_effect": 0x005CDFC0,
    "fpgun_vmesh_type2_context_reset": 0x00587840,
    "fpgun_vmesh_type2_idle_cleanup": 0x005878D0,
    "fpgun_vmesh_type2_action_start": 0x005875B0,
    "fpgun_vmesh_type2_action_remaining": 0x005876A0,
    "fpgun_mesh_resolve": 0x004EC740,
    "fpgun_frame_update": 0x004E7A10,
    "fpgun_state_update": 0x004E73F0,
    "fpgun_completion_consumer": 0x004E8A70,
    "fpgun_completion_gate": 0x004EAE70,
    "fpgun_weapon_action_blocker": 0x004E6DD0,
    "fpgun_action_active": 0x004EBC30,
    "body_action_activity": 0x00436540,
    "body_action_activity_caller": 0x004397E0,
    "generic_completion_consumer": 0x0040BC40,
    "generic_completion_consumer_secondary": 0x0042B370,
    "generic_completion_consumer_tertiary": 0x005076A0,
    "player_weapon_input": 0x004DF6C0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:200000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(target_ea):
    function = ida_funcs.get_func(target_ea)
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
        for callee_ea in idautils.CodeRefsFrom(ea, False):
            callee = ida_funcs.get_func(callee_ea)
            if callee and callee.start_ea != function.start_ea:
                callees.append(
                    {
                        "call_site": hex_ea(ea),
                        "function_start": hex_ea(callee.start_ea),
                        "function_name": ida_funcs.get_func_name(callee.start_ea),
                    }
                )

    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(ea),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
            }
            for ea in idautils.FuncItems(function.start_ea)
        ],
        "callers": callers,
        "callees": callees,
    }


def operand_is_written(ea, operand_index):
    if operand_index != 0:
        return False
    mnemonic = (idc.print_insn_mnem(ea) or "").lower()
    return mnemonic in {
        "mov", "movzx", "movsx", "lea", "add", "sub", "adc", "sbb", "and", "or",
        "xor", "inc", "dec", "neg", "not", "shl", "shr", "sal", "sar", "rol", "ror",
        "fst", "fstp", "fist", "fistp", "pop",
    } or mnemonic.startswith("set")


def scan_direct_displacement(displacement):
    functions = {}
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
                if idc.get_operand_value(ea, operand_index) != displacement:
                    continue
                function = ida_funcs.get_func(ea)
                if not function:
                    continue
                record = functions.setdefault(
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
    for function_ea, record in functions.items():
        record["pseudocode"] = decompile(function_ea)
    return [functions[ea] for ea in sorted(functions)]


def data_reference_records(ea):
    records = []
    for reference_ea in idautils.DataRefsTo(ea):
        function = ida_funcs.get_func(reference_ea)
        records.append(
            {
                "address": hex_ea(reference_ea),
                "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
                "function_start": hex_ea(function.start_ea) if function else "",
                "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "pseudocode": decompile(function.start_ea) if function else "",
            }
        )
    return records


def dword_table_records(ea, count, stride=4):
    entries = []
    for index in range(count):
        entry_ea = ea + index * stride
        entries.append(
            {
                "index": index,
                "address": hex_ea(entry_ea),
                "value": hex_ea(ida_bytes.get_dword(entry_ea)),
                "references": data_reference_records(entry_ea),
            }
        )
    return entries


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
                "direct_displacement_0x94": scan_direct_displacement(0x94),
                "resolver_definition_mesh_field_references": data_reference_records(0x00912048),
                "special_fpgun_substitution_tables": {
                    "weapon_ids": dword_table_records(0x0087C110, 32, 0x10),
                    "first_output": dword_table_records(0x0087C114, 32, 0x10),
                    "second_output": dword_table_records(0x0087C118, 32, 0x10),
                },
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    print("UNREALRED_IDA_FPGUN_ACTION targets=%d" % len(TARGETS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
