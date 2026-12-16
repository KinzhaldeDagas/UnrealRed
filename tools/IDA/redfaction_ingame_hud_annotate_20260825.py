"""Persist verified RF in-game HUD layer and damage-indicator evidence."""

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
MARKER = "UNREALRED VERIFIED [ingame-hud-layers]"

FUNCTIONS = {
    0x0044A9E0: (
        "rf_player_hud_render_ordinary",
        "Composes RF's master-gated ordinary HUD: independently gated weapon status, ordinary/persona messages, player status, target brackets, and countdown; alternate zoom bypasses all but weapon status before the zoom test.",
    ),
    0x0044D7E0: (
        "rf_hud_status_bitmaps_initialize",
        "Loads eleven health and envirosuit frames plus on-foot/vehicle directional damage, corpse, jeep, driller, and common vehicle-frame HUD bitmaps.",
    ),
    0x0044D9A0: (
        "rf_hud_directional_damage_render",
        "Draws four front/left/back/right alphas at table coordinates using rotations 0, 3pi/2, pi, and pi/2; chooses on-foot or vehicle art from the controlled entity attachment.",
    ),
    0x0044DAC0: (
        "rf_hud_player_status_render",
        "Renders vehicle-specific health or on-foot health/suit, then directional damage, followed by the independent carried-body status branch.",
    ),
    0x0044DFD0: (
        "rf_hud_directional_damage_update",
        "Consumes Player flags bits 13-16 into four alphas at +0x11E0..+0x11EC, setting active directions to one, fading inactive directions by frame delta, clamping at zero, then clearing producer bits.",
    ),
    0x0044E150: (
        "rf_hud_reticle_render",
        "Renders the native centered ordinary or lock-complete weapon reticle only under master/reticle, scanner, action, vehicle, ownership, death, and alternate-zoom gates.",
    ),
    0x004E4C70: (
        "rf_player_runtime_state_snapshot",
        "Snapshots broad player state; HUD master, weapon status, player status, persona-message, and reticle bytes +0xF3B..+0xF3F map independently to save-mask bits 0x40..0x400.",
    ),
    0x004E5200: (
        "rf_player_runtime_state_restore",
        "Restores broad player state, including the five independent HUD visibility bytes from save-mask bits 0x40, 0x80, 0x100, 0x200, and 0x400.",
    ),
}

INSTRUCTIONS = {
    0x0044A9FA: "Build the +0xE4 player subobject base used by ordinary-HUD visibility reads.",
    0x0044AA06: "Require master HUD byte Player+0xF3B (subobject +0xE57) before entering the ordinary compositor.",
    0x0044AB36: "Read weapon-status byte Player+0xF3C (subobject +0xE58) before the ammo/weapon-status pass.",
    0x0044AB51: "Query alternate zoom after weapon status; positive zoom bypasses messages, player status, brackets, and countdown.",
    0x0044AB6B: "Ordinary messages are master-gated but do not use the persona-message byte.",
    0x0044AB73: "Read persona-message byte Player+0xF3E (subobject +0xE5A) before persona panel rendering.",
    0x0044ABA7: "Read player-status byte Player+0xF3D (subobject +0xE59) before health/suit/vehicle/damage/corpse status.",
    0x0044CF1C: "Reject persona-message activation and voice lifecycle when Player+0xF3E is clear, absent the separate retail override.",
    0x0044D85A: "Load the on-foot directional damage bitmap damage_indicator.tga.",
    0x0044D886: "Load the vehicle directional damage bitmap vdamage_indicator.tga.",
    0x0044D9FD: "Attached vehicle classification selects the vehicle damage-indicator bitmap.",
    0x0044DA08: "The non-vehicle path selects the on-foot damage-indicator bitmap.",
    0x0044DA4A: "Read one of four contiguous front/left/back/right alphas from Player+0x11E0.",
    0x0044DFE4: "Read Player flags +0x10 containing transient direction events in bits 13-16.",
    0x0044DFE7: "Shift bits 13-16 down to the four-direction update mask.",
    0x0044E01C: "An active direction event refreshes its corresponding HUD alpha to 1.0.",
    0x0044E032: "An inactive direction fades by the shared RF frame delta, giving a one-second full-alpha decay.",
    0x0044E067: "Clamp a faded directional alpha at zero.",
    0x0044E076: "Clear transient Player direction-event bits 13-16 after all four alphas are updated.",
    0x0044E2F8: "Require reticle byte Player+0xF3F after the master/scanner/action/ownership gates.",
    0x004E4E09: "Snapshot master HUD byte Player+0xF3B into mask bit 0x40.",
    0x004E4E26: "Snapshot weapon-status byte Player+0xF3C into mask bit 0x80.",
    0x004E4E45: "Snapshot player-status byte Player+0xF3D into mask bit 0x100.",
    0x004E4E65: "Snapshot persona-message byte Player+0xF3E into mask bit 0x200.",
    0x004E4E85: "Snapshot reticle byte Player+0xF3F into mask bit 0x400.",
    0x004E5340: "Restore master HUD byte Player+0xF3B from mask bit 0x40.",
    0x004E5357: "Restore weapon-status byte Player+0xF3C from mask bit 0x80.",
    0x004E536F: "Restore player-status byte Player+0xF3D from mask bit 0x100.",
    0x004E5387: "Restore persona-message byte Player+0xF3E from mask bit 0x200.",
    0x004E539E: "Restore reticle byte Player+0xF3F from mask bit 0x400.",
}

DATA = {
    0x00661868: (
        "rf_hud_damage_indicator_on_foot_bitmap",
        "Runtime bitmap handle for damage_indicator.tga, used by all four rotated on-foot directions.",
    ),
    0x0066186C: (
        "rf_hud_damage_indicator_vehicle_bitmap",
        "Runtime bitmap handle for vdamage_indicator.tga, used by all four rotated vehicle directions.",
    ),
    0x00661870: (
        "rf_hud_damage_indicator_on_foot_vertical_bitmap",
        "Loaded damage_indicator_v.tga handle; no consumer is proven by this ordinary-HUD slice.",
    ),
    0x00661874: (
        "rf_hud_damage_indicator_vehicle_vertical_bitmap",
        "Loaded vdamage_indicator_v.tga handle; no consumer is proven by this ordinary-HUD slice.",
    ),
}


def append_comment(existing, summary):
    tagged = "%s %s" % (MARKER, summary)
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
            "default_visibility_mask": "0x7C0",
            "master_hud_offset": "0xF3B",
            "weapon_status_offset": "0xF3C",
            "player_status_offset": "0xF3D",
            "persona_messages_offset": "0xF3E",
            "reticle_offset": "0xF3F",
            "direction_event_bits": "0x2000..0x10000",
            "direction_alpha_offsets": "0x11E0..0x11EC",
            "direction_alpha_decay_seconds": 1.0,
            "scanner_owned_outside_ordinary_hud": True,
            "zoom_scope_owned_outside_ordinary_hud": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_INGAME_HUD_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
