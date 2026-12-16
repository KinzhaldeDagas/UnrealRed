"""Persist hash-locked RF timed weapon-selector evidence into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [weapon-selector]"

FUNCTIONS = {
    0x004DBC30: (
        "rf_weapon_selector_initialize",
        "Clears the 32-entry selector icon cache and resolves the Hud Weapon Display Scroll, On, Select, and Off foley events.",
    ),
    0x004DC860: (
        "rf_weapon_selector_draw",
        "Draws the timed right-edge selector with rfpc-medium.vf, four category boxes, owned-ammo markers, WeaponInfo+0x524 128x34 icons, and WeaponInfo+0x0 display names; timeout plays Off and closes it.",
    ),
    0x004DD780: (
        "rf_player_cycle_weapon_next",
        "Arms the shared selector deadline for 4000 ms, opens at the current weapon, recursively advances without equipping, and plays On or Scroll.",
    ),
    0x004DDD80: (
        "rf_player_cycle_weapon_previous",
        "Arms the shared selector deadline for 4000 ms, opens at the current weapon, recursively reverses without equipping, and plays On or Scroll.",
    ),
    0x004E1060: (
        "rf_player_dispatch_action_input",
        "While selector-open, primary commits the selected slot and plays Select; alternate closes without firing and plays Off; each arms Player+0x4B8 for 400 ms.",
    ),
    0x00508990: (
        "rf_weapon_definition_parse",
        "Parses $Display Name into WeaponInfo+0x0 and, when $Weapon Type is present, parses $Weapon Icon into WeaponInfo+0x524.",
    ),
}

INSTRUCTIONS = {
    0x004DBD36: "Initialize every runtime selector icon cache entry to -1 for lazy loading.",
    0x004DBD5B: "Store the resolved Hud Weapon Display Scroll foley event.",
    0x004DBD78: "Store the resolved Hud Weapon Display On foley event.",
    0x004DBD95: "Store the resolved Hud Weapon Display Select foley event.",
    0x004DBDB2: "Store the resolved Hud Weapon Display Off foley event.",
    0x004DC874: "Test the selector's dedicated four-second deadline for expiration.",
    0x004DC885: "Require the selector deadline to remain armed before drawing.",
    0x004DC8A4: "Timeout plays Hud Weapon Display Off before closing selector state.",
    0x004DC8B3: "Timeout clears the selector-open byte.",
    0x004DC8EC: "Select rfpc-medium.vf for selector labels and weapon display names.",
    0x004DCD20: "Draw each owned weapon's green usable or red empty-ammo category marker as a 10x3 rectangle.",
    0x004DCD43: "Check the per-weapon lazily loaded selector icon cache.",
    0x004DCD5A: "Read the authored selector icon filename from WeaponInfo+0x524 with 1360-byte record stride.",
    0x004DCD71: "Cache the runtime bitmap handle resolved from $Weapon Icon.",
    0x004DCDA3: "Draw the selected category's authored 128x34 weapon icon.",
    0x004DCE89: "Complete the selected icon's decoded 128x34 gold outline.",
    0x004DCEDA: "Read the selected weapon's display name from WeaponInfo+0x0.",
    0x004DCF0F: "Draw the selected weapon display name below the category icon rows.",
    0x004DD848: "Next-weapon input requests a 4000 millisecond selector lifetime.",
    0x004DD84D: "Arm the selector's dedicated deadline event.",
    0x004DDA94: "Opening forward traversal plays Hud Weapon Display On.",
    0x004DDC62: "A successful forward navigation step plays Hud Weapon Display Scroll.",
    0x004DDE48: "Previous-weapon input requests a 4000 millisecond selector lifetime.",
    0x004DDE4D: "Arm the selector deadline for reverse traversal.",
    0x004DDE57: "Retail redundantly requests the same 4000 millisecond reverse selector lifetime.",
    0x004DDE5C: "Retail redundantly rearms the same selector deadline during reverse traversal.",
    0x004DDFA1: "Opening reverse traversal plays Hud Weapon Display On.",
    0x004DE190: "A successful reverse navigation step plays Hud Weapon Display Scroll.",
    0x004E11DE: "Primary fire first branches on selector-open state instead of launching the weapon.",
    0x004E11F6: "Primary confirms the selected cycle-slot weapon through the common switch request.",
    0x004E1209: "Primary confirmation closes selector state.",
    0x004E1210: "Primary confirmation requests a 400 millisecond Player+0x4B8 gate.",
    0x004E1231: "Primary confirmation plays Hud Weapon Display Select.",
    0x004E1270: "Alternate fire first branches on selector-open state instead of entering alternate weapon behavior.",
    0x004E127B: "Alternate selector cancellation closes without changing the equipped weapon.",
    0x004E1282: "Alternate cancellation requests a 400 millisecond Player+0x4B8 gate.",
    0x004E12A3: "Alternate cancellation plays Hud Weapon Display Off.",
    0x005089E7: "Parse the optional $Display Name, falling back to $Name when absent.",
    0x00508D63: "Parse $Weapon Icon into WeaponInfo+0x524 after a recognized $Weapon Type.",
}

DATA = {
    0x0087C100: (
        "rf_weapon_selector_off_sound_event",
        "Resolved Hud Weapon Display Off foley event used by timeout and alternate cancellation.",
    ),
    0x0087C104: (
        "rf_weapon_selector_on_sound_event",
        "Resolved Hud Weapon Display On foley event used when selector navigation first opens.",
    ),
    0x0087C108: (
        "rf_weapon_selector_scroll_sound_event",
        "Resolved Hud Weapon Display Scroll foley event used after a successful navigation step.",
    ),
    0x0087C10C: (
        "rf_weapon_selector_current_cycle_slot",
        "Current stable cycle-slot selection; navigation mutates this without equipping.",
    ),
    0x0087C310: (
        "rf_weapon_selector_select_sound_event",
        "Resolved Hud Weapon Display Select foley event used by primary confirmation.",
    ),
    0x0087C5B8: (
        "rf_weapon_selector_icon_cache",
        "Thirty-two lazily loaded runtime bitmap handles indexed by weapon index.",
    ),
    0x0087C63D: (
        "rf_weapon_selector_is_open",
        "Nonzero while selector navigation owns primary/alternate input and HUD presentation.",
    ),
    0x0087C64C: (
        "rf_weapon_selector_deadline_event",
        "Dedicated replicator deadline rearmed to 4000 ms by next/previous input.",
    ),
    0x00912008: (
        "rf_weapon_records_display_name",
        "WeaponInfo record-zero +0x0 localized display-name string; records repeat every 1360 bytes.",
    ),
    0x00912524: (
        "rf_weapon_records_selector_icon",
        "WeaponInfo record-zero +0x524 authored $Weapon Icon filename; records repeat every 1360 bytes.",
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
            "selector_lifetime_milliseconds": 4000,
            "post_confirm_cancel_gate_milliseconds": 400,
            "navigation_equips_immediately": False,
            "primary_confirms": True,
            "alternate_cancels": True,
            "timeout_cancels": True,
            "weapon_record_bytes": 1360,
            "weapon_display_name_offset": "0x0",
            "weapon_selector_icon_offset": "0x524",
            "selector_icon_size": "128x34",
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_SELECTOR_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
