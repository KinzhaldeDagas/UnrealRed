"""Persist hash-locked RF weapon automatic-selection evidence into RF.i64."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [weapon-autoselect]"

FUNCTIONS = {
    0x0046B720: (
        "rf_settings_toggle_autoswitch_weapons",
        "Toggles the Autoswitch Weapons checkbox and writes its direct enabled state to Player+0xF40.",
    ),
    0x0046B790: (
        "rf_settings_toggle_autoswitch_explosives",
        "Toggles the Autoswitch Explosives checkbox and writes its inverse to Player+0xF41; nonzero means defer damage_self weapons.",
    ),
    0x0046BD50: (
        "rf_gameplay_settings_menu_initialize",
        "Builds gameplay settings including Autoswitch Weapons, Autoswitch Explosives, and editable Autoswitch Priority controls. The explosives checkbox is checked when Player+0xF41 is zero.",
    ),
    0x004750C0: (
        "rf_inventory_apply_weapon_pickup",
        "Applies a weapon/ammo pickup. A newly owned local-player weapon replaces the current weapon only when Autoswitch Weapons is enabled, damage_self is permitted by Autoswitch Explosives, and its preference rank is numerically lower.",
    ),
    0x004DBB50: (
        "rf_player_initialize_weapon_preference_order",
        "Copies all 32 entries of the table-authored default weapon preference order into Player+0x1154.",
    ),
    0x004DBBA0: (
        "rf_player_weapon_preference_rank",
        "Returns the zero-based position of a weapon index in the Player+0x1154 preference order, or -1 when absent.",
    ),
    0x004DF180: (
        "rf_player_request_weapon_switch",
        "Validates and requests a player weapon transition, including Remote Charge/detonator resolution and reload, holster, vehicle, turret, and multiplayer gates.",
    ),
    0x004E1EE0: (
        "rf_player_find_usable_preferred_weapon",
        "Scans the 32-entry Player+0x1154 preference order for an owned weapon with unlimited ammunition or positive loaded-plus-reserve ammunition. When Player+0xF41 is nonzero it returns the first safe weapon and retains the first damage_self weapon only as fallback.",
    ),
    0x004E1FE0: (
        "rf_player_autoswitch_exhausted_weapon",
        "Detects an unusable current weapon, invokes the preferred usable-weapon scan, and requests that switch. Player+0xF40 gates ordinary exhaustion autoswitch, while an empty Grenade slot always recovers.",
    ),
    0x005087F0: (
        "rf_weapon_definition_register_player_order",
        "Parses one WeaponInfo and, for player_wep records, validates unique 0..31 cycle and preference positions before registering the weapon in global order arrays.",
    ),
    0x00508990: (
        "rf_weapon_definition_parse",
        "Parses one 1360-byte WeaponInfo. Flags2 is stored at +0x268; player_wep cycle and preference positions are stored at +0x530 and +0x534, while non-player records receive -1 for both positions.",
    ),
    0x00511C00: (
        "rf_weapon_can_damage_self",
        "Returns whether WeaponInfo+0x268 contains Flags2 mask 0x100 (damage_self). Its verified consumers are pickup and automatic preference selection, not radial source-damage admission.",
    ),
}

INSTRUCTIONS = {
    0x0046B742: "Write the direct Autoswitch Weapons checkbox state to Player+0xF40.",
    0x0046B7BA: "Write the inverse Autoswitch Explosives checkbox state to Player+0xF41; one means hazardous weapons are deferred.",
    0x0046C1AF: "Initialize the Autoswitch Weapons checkbox directly from Player+0xF40.",
    0x0046C219: "Initialize the Autoswitch Explosives checkbox from the inverse of Player+0xF41.",
    0x0047555D: "Require Player+0xF40 Autoswitch Weapons before pickup-driven replacement.",
    0x0047556F: "Require that the weapon was newly acquired; adding ammunition to an owned weapon does not trigger replacement.",
    0x00475575: "Classify the acquired weapon through WeaponInfo Flags2 damage_self mask 0x100.",
    0x00475587: "Reject a damage_self pickup when Player+0xF41 says Autoswitch Explosives is disabled.",
    0x0047559A: "Resolve the newly acquired weapon's numeric preference rank.",
    0x004755B0: "Resolve the currently equipped weapon's numeric preference rank.",
    0x004755C1: "Only a numerically lower candidate rank replaces the current weapon.",
    0x004755CF: "Request the admitted pickup-driven weapon switch.",
    0x004DBB7D: "Read one entry from the table-authored global default preference array.",
    0x004DBB84: "Write that entry into Player+0x1154[index].",
    0x004E1F2F: "Scan Player+0x1154 in ascending preference order.",
    0x004E1F96: "Classify each owned, usable candidate through damage_self.",
    0x004E1FA8: "When Player+0xF41 is nonzero, defer rather than discard hazardous candidates.",
    0x004E1FBC: "Remember only the first hazardous candidate as the ordered fallback.",
    0x004E1FC4: "Return the first usable safe candidate immediately.",
    0x004E1FCE: "After the full scan, return the remembered hazardous candidate or -1.",
    0x004E2020: "Gate ordinary exhausted-weapon recovery on Player+0xF40 Autoswitch Weapons.",
    0x004E202E: "Allow the Grenade exhaustion path to recover even when Autoswitch Weapons is disabled.",
    0x004E223E: "Resolve the preferred usable replacement after current-ammunition exhaustion.",
    0x004E225B: "Request the exhaustion-driven weapon switch without an ordinary holster pre-action.",
    0x0050887E: "Validate player_wep WeaponInfo+0x530 cycle position against the 32-slot bound.",
    0x00508940: "Test whether WeaponInfo+0x534 preference position is already occupied.",
    0x00508978: "Register this weapon index at its validated default preference position.",
    0x00508B73: "Store parsed $Flags2 at WeaponInfo+0x268.",
    0x00508B9C: "Store required player_wep $Cycle Position at WeaponInfo+0x530.",
    0x00508BBA: "Store required player_wep $Pref Position at WeaponInfo+0x534.",
    0x00508C70: "A non-player weapon receives cycle position -1.",
    0x00508C7D: "A non-player weapon receives preference position -1.",
    0x00511C18: "Load WeaponInfo+0x268 Flags2 for the supplied weapon index.",
    0x00511C1E: "Mask Flags2 with 0x100, the damage_self selection hint.",
}

DATA = {
    0x0087C530: (
        "rf_default_weapon_preference_order",
        "Thirty-two-entry default preference array populated from each player_wep WeaponInfo+0x534 and copied into every Player+0x1154 order.",
    ),
    0x00911CA8: (
        "rf_weapon_index_grenade",
        "Runtime weapon index resolved from the retail name grenade; exhausted-weapon recovery explicitly bypasses the ordinary Autoswitch Weapons gate for this weapon.",
    ),
    0x00912268: (
        "rf_weapon_records_flags2",
        "WeaponInfo record-zero +0x268; Flags2 includes damage_self mask 0x100 and repeats every 1360 bytes.",
    ),
    0x00912530: (
        "rf_weapon_records_cycle_position",
        "WeaponInfo record-zero +0x530; required player_wep cycle position in the 32-slot global cycle array.",
    ),
    0x00912534: (
        "rf_weapon_records_preference_position",
        "WeaponInfo record-zero +0x534; required player_wep default automatic-selection preference position.",
    ),
}


def append_comment(existing, addition):
    tagged = "%s %s" % (MARKER, addition)
    existing = existing or ""
    if tagged in existing:
        return existing, False
    return existing + ("\n" if existing else "") + tagged, True


def hex_ea(ea):
    return "0x%08X" % ea


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    function_results = []
    for ea, (desired_name, summary) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
        if not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name function at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_funcs.get_func_cmt(function, True), summary)
        if changed and not ida_funcs.set_func_cmt(function, comment, True):
            raise RuntimeError("Failed to comment function at %s" % hex_ea(ea))
        function_results.append({
            "address": hex_ea(ea),
            "name": ida_funcs.get_func_name(ea),
            "comment": ida_funcs.get_func_cmt(function, True) or "",
        })

    instruction_results = []
    for ea, summary in sorted(INSTRUCTIONS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing instruction at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment instruction at %s" % hex_ea(ea))
        instruction_results.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

    data_results = []
    for ea, (desired_name, summary) in sorted(DATA.items()):
        if not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name data at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment data at %s" % hex_ea(ea))
        data_results.append({
            "address": hex_ea(ea),
            "name": ida_name.get_name(ea),
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")
    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "database_saved": True,
        "verified_invariants": {
            "weapon_record_bytes": 1360,
            "flags2_offset": "0x268",
            "damage_self_mask": "0x100",
            "cycle_position_offset": "0x530",
            "preference_position_offset": "0x534",
            "player_autoswitch_weapons_offset": "0xF40",
            "player_defer_damage_self_offset": "0xF41",
            "player_preference_order_offset": "0x1154",
            "preference_entries": 32,
            "hazardous_candidate_is_fallback_not_rejected": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_AUTOSELECT_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
