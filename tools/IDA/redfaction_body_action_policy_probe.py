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
    "body_action_request": 0x00436490,
    "body_action_activity": 0x00436540,
    "weapon_ammo_add": 0x004365F0,
    "body_reload_owner": 0x00431790,
    "body_action_update_owner": 0x004397E0,
    "player_weapon_input": 0x004DF6C0,
}

BODY_ACTION_NAME_TABLE = 0x00683328
BODY_ACTION_COUNT = 45
CONSTRUCTED_ACTION_NAMES = [
    "corpse_drop", "corpse_carry", "fire_stand", "alt_fire_stand", "fire_crouch",
    "death_generic", "death_blast_forward", "death_blast_backward", "death_head_forward",
    "death_head_backward", "death_head_neutral", "death_chest_forward",
    "death_chest_backward", "death_chest_neutral", "death_leg_left", "death_leg_right",
    "death_crouch", "sidestep_left", "sidestep_right", "roll_left", "roll_right", "land",
    "flinch_stand", "flinch_attack_stand", "flinch_chest", "flinch_back",
    "flinch_leg_left", "flinch_leg_right", "idle_to_ready", "ready_to_idle", "idle_1",
    "idle_2", "idle_3", "idle_4", "rock_drop", "rock_pickup", "death_still_1",
    "death_still_2", "death_still_3", "reload", "unholster", "speak", "speak_short",
    "heal_light_1", "hit_alarm",
]


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:260000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def string_at(ea):
    value = ida_bytes.get_strlit_contents(ea, -1, idc.STRTYPE_C)
    if value is None:
        return ""
    return value.decode("latin-1", errors="replace")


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


def action_names():
    records = []
    for index in range(BODY_ACTION_COUNT):
        entry_ea = BODY_ACTION_NAME_TABLE + index * 8
        name_ea = ida_bytes.get_dword(entry_ea)
        records.append({
            "index": index,
            "entry": hex_ea(entry_ea),
            "name_address": hex_ea(name_ea),
            "packed_storage_string": string_at(name_ea),
            "constructed_name": CONSTRUCTED_ACTION_NAMES[index],
            "second_dword": hex_ea(ida_bytes.get_dword(entry_ea + 4)),
        })
    return records


def data_xrefs_to(target_ea):
    records = []
    for reference_ea in idautils.DataRefsTo(target_ea):
        function = ida_funcs.get_func(reference_ea)
        records.append({
            "address": hex_ea(reference_ea),
            "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "function_pseudocode": decompile(function.start_ea) if function else "",
        })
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
            "body_action_names": action_names(),
            "all_request_callers": xrefs_to(TARGETS["body_action_request"]),
            "all_activity_callers": xrefs_to(TARGETS["body_action_activity"]),
            "all_ammo_add_callers": xrefs_to(TARGETS["weapon_ammo_add"]),
            "action_name_storage_xrefs": {
                str(index): data_xrefs_to(BODY_ACTION_NAME_TABLE + index * 8)
                for index in range(BODY_ACTION_COUNT)
            },
        }, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_BODY_ACTION_POLICY targets=%d actions=%d" % (
        len(TARGETS), BODY_ACTION_COUNT))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
