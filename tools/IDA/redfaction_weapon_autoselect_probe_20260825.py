"""Hash-locked RF hazardous-weapon automatic-selection probe."""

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
    "settings_toggle_autoswitch_weapons": 0x0046B720,
    "settings_toggle_autoswitch_explosives": 0x0046B790,
    "gameplay_settings_menu_initialize": 0x0046BD50,
    "weapon_pickup_apply": 0x004750C0,
    "player_initialize_weapon_preference_order": 0x004DBB50,
    "weapon_preference_rank": 0x004DBBA0,
    "player_request_weapon_switch": 0x004DF180,
    "player_find_usable_preferred_weapon": 0x004E1EE0,
    "player_recover_usable_weapon": 0x004E1FE0,
    "player_render_fpgun": 0x004E8A70,
    "weapon_definition_register_player_order": 0x005087F0,
    "weapon_definition_parse": 0x00508990,
    "weapon_has_damage_self": 0x00511C00,
}

DATA_TARGETS = {
    "default_weapon_preference_order": 0x0087C530,
    "weapon_index_grenade": 0x00911CA8,
    "weapon_records": 0x00912000,
    "weapon_flags2_record_zero": 0x00912268,
}

PLAYER_FIELD_OFFSETS = (0xF40, 0xF41, 0x1154)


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


def field_references(field_offset):
    records = []
    seen = set()
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            match = False
            for operand_index in range(2):
                if idc.get_operand_type(ea, operand_index) == idc.o_void:
                    continue
                if idc.get_operand_value(ea, operand_index) == field_offset:
                    match = True
                    break
            if not match:
                continue
            function = ida_funcs.get_func(ea)
            key = (ea, function.start_ea if function else 0)
            if key in seen:
                continue
            seen.add(key)
            record = instruction_record(ea)
            record["function_pseudocode"] = decompile(function.start_ea) if function else ""
            records.append(record)
    return records


def matching_strings():
    records = []
    for string in idautils.Strings():
        value = str(string)
        if "damage_self" not in value.lower() and "auto" not in value.lower():
            continue
        references = [instruction_record(reference) for reference in idautils.DataRefsTo(string.ea)]
        records.append({
            "address": hex_ea(string.ea),
            "value": value,
            "references": references,
        })
    return records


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
        "player_fields": {
            hex(field_offset): field_references(field_offset)
            for field_offset in PLAYER_FIELD_OFFSETS
        },
        "strings": matching_strings(),
        "verified_layout": {
            "weapon_record_bytes": 1360,
            "weapon_flags2_offset": "0x268",
            "damage_self_mask": "0x100",
            "player_auto_switch_pickups_offset": "0xF40",
            "player_avoid_damage_self_offset": "0xF41",
            "player_weapon_preference_order_offset": "0x1154",
            "player_weapon_preference_entries": 32,
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_AUTOSELECT targets=%d field_refs=%d strings=%d sha256=%s"
        % (
            len(report["targets"]),
            sum(len(records) for records in report["player_fields"].values()),
            len(report["strings"]),
            input_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
