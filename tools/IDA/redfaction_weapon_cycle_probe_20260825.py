"""Hash-locked RF weapon-cycle and selector probe."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_name
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "weapon_selector_draw": 0x004DC860,
    "player_weapon_available_ammo": 0x004DCF70,
    "player_cycle_weapon_next": 0x004DD780,
    "player_cycle_candidate_is_usable": 0x004DDCB0,
    "player_cycle_weapon_previous": 0x004DDD80,
    "player_request_weapon_switch": 0x004DF180,
    "player_dispatch_action_input": 0x004E1060,
    "weapon_definition_register_player_order": 0x005087F0,
    "weapon_table_initialize": 0x0050D5B0,
}

DATA_TARGETS = {
    "selector_current_cycle_slot": 0x0087C10C,
    "cycle_slot_zero_weapon_index": 0x0087C110,
    "cycle_slot_zero_runtime_icon": 0x0087C114,
    "cycle_slot_zero_weapon_category": 0x0087C11C,
    "selector_player": 0x0087C318,
    "default_weapon_preference_order": 0x0087C530,
    "selector_is_open": 0x0087C63D,
    "weapon_records_weapon_category": 0x00912520,
    "weapon_records_cycle_position": 0x00912530,
    "weapon_records_preference_position": 0x00912534,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def instruction_record(ea):
    function = ida_funcs.get_func(ea)
    return {
        "address": hex_ea(ea),
        "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        "function_start": hex_ea(function.start_ea) if function else "",
        "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
    }


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {
            "start": hex_ea(ea),
            "name": ida_name.get_name(ea) or "",
            "comment": "",
            "pseudocode": "",
            "disassembly": [],
            "xrefs": [],
            "exact_function": False,
        }
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            instruction_record(item)
            for item in idautils.FuncItems(function.start_ea)
            if ida_bytes.is_code(ida_bytes.get_flags(item))
        ],
        "xrefs": [instruction_record(xref.frm) for xref in idautils.XrefsTo(function.start_ea, 0)],
        "exact_function": function.start_ea == ea,
    }


def references_to_data(ea):
    return [instruction_record(reference) for reference in sorted(set(idautils.DataRefsTo(ea)))]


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
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
        "data": {
            label: {
                "address": hex_ea(ea),
                "name": ida_name.get_name(ea) or "",
                "references": references_to_data(ea),
            }
            for label, ea in DATA_TARGETS.items()
        },
        "verified_layout": {
            "cycle_entries": 32,
            "cycle_slot_bytes": 16,
            "cycle_slot_weapon_index_offset": "0x0",
            "cycle_slot_runtime_icon_offset": "0x4",
            "cycle_slot_weapon_category_offset": "0xC",
            "weapon_record_bytes": 1360,
            "weapon_category_offset": "0x520",
            "cycle_position_offset": "0x530",
            "preference_position_offset": "0x534",
            "player_preference_order_offset": "0x1154",
            "player_preference_entries": 32,
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_CYCLE targets=%d data=%d sha256=%s"
        % (len(report["targets"]), len(report["data"]), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
