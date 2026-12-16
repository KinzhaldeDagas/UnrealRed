"""Persist hash-locked RF weapon-cycle evidence into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [weapon-cycle]"

FUNCTIONS = {
    0x004DC860: (
        "rf_weapon_selector_draw",
        "Draws the four-category weapon selector from the local Player+0x1154 preference order and the 32 fixed cycle slots; empty owned weapons are colored unavailable.",
    ),
    0x004DCF70: (
        "rf_player_weapon_available_ammo",
        "Returns cycle-selector ammunition as loaded clip plus reserve, counts a live Remote Charge, and treats the Riot Stick as usable when the numeric total is zero.",
    ),
    0x004DD780: (
        "rf_player_cycle_weapon_next",
        "Advances the selector through Player+0x1154 preference entries within the current weapon category; wrapping preference position advances category modulo four.",
    ),
    0x004DDCB0: (
        "rf_player_cycle_candidate_is_usable",
        "Admits a selector candidate only when slot/category match, the weapon is owned, unrestricted next/previous cycling has positive available ammo, and Grenade reserve is positive.",
    ),
    0x004DDD80: (
        "rf_player_cycle_weapon_previous",
        "Reverses the selector through Player+0x1154 preference entries within the current category; wrapping preference position decrements category modulo four.",
    ),
    0x004DF180: (
        "rf_player_request_weapon_switch",
        "Consumes committed selector and direct-slot choices through the common validated player weapon-switch path.",
    ),
    0x004E1060: (
        "rf_player_dispatch_action_input",
        "Dispatches actions 7/8 to next/previous selector traversal, actions 25..28 to the four categories, and actions 29..60 to fixed cycle slots.",
    ),
    0x005087F0: (
        "rf_weapon_definition_register_player_order",
        "Registers each player_wep in a 16-byte cycle slot using WeaponInfo+0x530 and stores WeaponInfo+0x520 category at slot+0xC; preference position populates the default order.",
    ),
    0x0050D5B0: (
        "rf_weapon_table_initialize",
        "Clears all 32 cycle slots and default preference entries before parsing the primary weapon definitions from weapons.tbl.",
    ),
}

INSTRUCTIONS = {
    0x004DCC47: "Commit the admitted next candidate's stable cycle-slot index to selector state.",
    0x004DCFAC: "Read per-weapon loaded clip ammunition for weapons whose records use clip storage.",
    0x004DCFC8: "Resolve the weapon's ammo-pool index before adding reserve ammunition at inventory +0x0C.",
    0x004DCFF5: "Count a live owned Remote Charge as one available selector unit.",
    0x004DD011: "Identify Riot Stick and force a zero numeric total to one usable selector unit.",
    0x004DD909: "Read the next category-selection seed from local Player+0x1154 preference order.",
    0x004DD936: "Map a preferred weapon index back to its stable 16-byte cycle slot.",
    0x004DDA5E: "Open selector state before recursively advancing unrestricted next-weapon selection.",
    0x004DDAEE: "Find the current weapon in Player+0x1154 before next traversal.",
    0x004DDAFA: "Advance preference position by one with modulo-32 wrapping.",
    0x004DDB62: "Seed unrestricted next traversal from the current cycle slot's authored category.",
    0x004DDB7B: "Apply the shared owned/category/ammo candidate predicate.",
    0x004DDBB4: "On preference wrap, advance weapon category by one modulo four.",
    0x004DDCBF: "Require the requested category to match cycle-slot +0xC.",
    0x004DDD15: "Compute candidate loaded-plus-reserve availability with RF weapon exceptions.",
    0x004DDD28: "Require ownership of the cycle-slot weapon.",
    0x004DDD3D: "Unrestricted next/previous cycling rejects a zero-ammo candidate.",
    0x004DDD4A: "Apply Grenade's additional positive-reserve selector rule.",
    0x004DDD64: "Read Grenade reserve and reject the candidate unless it is positive.",
    0x004DDF7B: "Open selector state before recursively advancing previous-weapon selection.",
    0x004DDFF9: "Find the current weapon in Player+0x1154 before previous traversal.",
    0x004DE005: "Move to the preceding preference position with modulo-32 wrapping.",
    0x004DE06E: "Seed unrestricted previous traversal from the current cycle slot's category.",
    0x004DE085: "Apply the shared owned/category/ammo candidate predicate during reverse traversal.",
    0x004DE0BF: "On reverse preference wrap, decrement weapon category by one modulo four.",
    0x004DE175: "Commit the admitted previous candidate's stable cycle-slot index to selector state.",
    0x004E11F6: "Primary action commits the selector's current cycle-slot weapon through the shared switch path.",
    0x004E15C5: "Action 7 dispatches unrestricted next-weapon selector traversal.",
    0x004E15DA: "Action 8 dispatches unrestricted previous-weapon selector traversal.",
    0x004E16F1: "Action 25 opens or advances the close-combat category.",
    0x004E1703: "Action 26 opens or advances the semi-auto category.",
    0x004E1715: "Action 27 opens or advances the heavy category.",
    0x004E1727: "Action 28 opens or advances the explosive category.",
    0x004E1764: "Actions 29..60 map directly to the corresponding fixed cycle-slot weapon.",
    0x005088B5: "Scale authored cycle position by the 16-byte selector-slot stride.",
    0x005088EB: "Store the parsed player weapon index at cycle slot +0x0.",
    0x00508900: "Load WeaponInfo+0x520 authored weapon category.",
    0x00508906: "Store authored weapon category at cycle slot +0xC.",
    0x0050D64E: "Clear the runtime icon field at cycle slot +0x4.",
    0x0050D661: "Clear the weapon index at cycle slot +0x0.",
    0x0050D674: "Clear the category at cycle slot +0xC.",
    0x0050D684: "Clear the corresponding default preference entry.",
}

STALE_INSTRUCTION_COMMENTS = {
    0x0050D674: "%s Clear the runtime icon field at cycle slot +0x4." % MARKER,
    0x0050D684: "%s Clear the weapon index at cycle slot +0x0." % MARKER,
}

DATA = {
    0x0087C10C: (
        "rf_weapon_selector_current_cycle_slot",
        "Current selector slot in the 32-entry cycle registry.",
    ),
    0x0087C110: (
        "rf_weapon_cycle_slots_weapon_index",
        "Cycle slot zero +0x0 weapon index; successive entries have a 16-byte stride.",
    ),
    0x0087C114: (
        "rf_weapon_cycle_slots_runtime_icon",
        "Cycle slot zero +0x4 runtime selector icon state; successive entries have a 16-byte stride.",
    ),
    0x0087C11C: (
        "rf_weapon_cycle_slots_category",
        "Cycle slot zero +0xC category: close combat 0, semi-auto 1, heavy 2, explosive 3.",
    ),
    0x0087C318: (
        "rf_local_fpgun_player",
        "Local player whose +0x1154 32-entry preference order drives selector traversal and drawing.",
    ),
    0x0087C530: (
        "rf_default_weapon_preference_order",
        "Thirty-two-entry default preference array populated from player_wep $Pref Position values.",
    ),
    0x0087C63D: (
        "rf_weapon_selector_is_open",
        "Nonzero while next/previous/category actions are navigating the retail weapon selector.",
    ),
    0x00912520: (
        "rf_weapon_records_category",
        "WeaponInfo record-zero +0x520 authored selector category; repeats every 1360 bytes.",
    ),
    0x00912530: (
        "rf_weapon_records_cycle_position",
        "WeaponInfo record-zero +0x530 stable selector slot position.",
    ),
    0x00912534: (
        "rf_weapon_records_preference_position",
        "WeaponInfo record-zero +0x534 default preference position copied into each player order.",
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
        existing_comment = ida_bytes.get_cmt(ea, True) or ""
        stale_comment = STALE_INSTRUCTION_COMMENTS.get(ea)
        if stale_comment and stale_comment in existing_comment:
            existing_comment = existing_comment.replace(stale_comment, "").strip()
            if not ida_bytes.set_cmt(ea, existing_comment, True):
                raise RuntimeError("Failed to remove stale comment at %s" % hex_ea(ea))
        comment, changed = append_comment(existing_comment, summary)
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
            "cycle_entries": 32,
            "cycle_slot_bytes": 16,
            "weapon_category_count": 4,
            "player_preference_order_offset": "0x1154",
            "unrestricted_cycle_requires_positive_ammo": True,
            "grenade_requires_positive_reserve": True,
            "riot_stick_zero_total_is_usable": True,
            "live_remote_charge_counts_as_ammo": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_CYCLE_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
