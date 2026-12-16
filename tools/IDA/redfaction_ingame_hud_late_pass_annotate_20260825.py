"""Persist verified RF pause, screen-tint, and countdown HUD evidence."""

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
MARKER = "UNREALRED VERIFIED [hud-late-pass]"

FUNCTIONS = {
    0x0041CC30: (
        "rf_player_hud_screen_tint_render_decay",
        "Draws Player+0x10D0 RGB with Player+0x10D4 alpha over the viewport, then decreases alpha by trunc(frame_delta*170) only while the game is not paused.",
    ),
    0x0041CD00: (
        "rf_player_hud_screen_tint_set",
        "Stores the caller's exact RGB bytes at Player+0x10D0 and exact integer alpha at Player+0x10D4; producers own color and initial opacity.",
    ),
    0x00448110: (
        "rf_hud_late_font_initialize",
        "Loads rfpc-large.vf for the mission countdown and also initializes rfpc-medium.vf when the alternate presentation backend is not active.",
    ),
    0x00448C10: (
        "rf_game_pause_gate_query",
        "Returns the shared paused byte used by level update, pause rendering, and screen-tint decay.",
    ),
    0x00448C20: (
        "rf_pause_overlay_backing_render",
        "Draws a black overlay with alpha min(trunc(scale*128),255), selecting physical-display dimensions when requested and viewport dimensions otherwise.",
    ),
    0x00448CB0: (
        "rf_pause_overlay_render",
        "For game modes 11 and 24, lazily creates centered PAUSED text 64 logical pixels above center, draws a half-alpha black physical-display backing, then renders the focused UI root.",
    ),
    0x0044AC10: (
        "rf_mission_countdown_hud_render",
        "Formats global countdown time as %02d:%04.1f and renders it with hud.tbl countdown position/color and the rfpc-large.vf handle.",
    ),
    0x004E27A0: (
        "rf_player_hud_damage_tint_red",
        "Applies the local player's exact damage screen tint RGB(255,0,0) with initial alpha 128.",
    ),
    0x004FC830: (
        "rf_event_countdown_end_apply",
        "Countdown_End event handler clears the shared mission countdown to zero.",
    ),
    0x005017F0: (
        "rf_event_when_countdown_reaches_update",
        "Detects the authored countdown threshold crossing and activates each target once, with a level-specific countdown_sound compatibility branch for L17S1-L17S3.",
    ),
    0x00501CC0: (
        "rf_event_countdown_begin_apply",
        "Countdown_Begin sets the shared timer from authored event state, except station_blowup maps difficulty 0/1/2/3 to 90/55/45/35 seconds.",
    ),
}

INSTRUCTIONS = {
    0x0041CC37: "Require positive Player+0x10D4 alpha before drawing the player's full-screen tint.",
    0x0041CC95: "Query pause after drawing the tint; pause freezes decay but does not suppress tint composition.",
    0x0041CCA1: "Begin the exact alpha decrement calculation from the global frame delta; RF's two constants reduce to 170 alpha units per second.",
    0x0041CCC1: "Compare trunc(frame_delta*170) against current alpha before subtracting or clamping the tint to zero.",
    0x0041CD16: "Address the player's packed tint RGB bytes at offset +0x10D0.",
    0x0041CD27: "Store the caller-provided tint alpha without an internal clamp at Player+0x10D4.",
    0x00422189: "Living player damage, excluding RF damage type 10, invokes the local red screen-tint producer.",
    0x0044447D: "Render multiplayer HUD layers before the later pause and screen-tint compositor passes.",
    0x0044449F: "Render the pause overlay after ordinary and multiplayer HUD layers when split-screen is inactive.",
    0x00444519: "Render the player screen tint after the pause overlay, so an active tint also colors the paused frame.",
    0x00444D47: "A paused game exits the main level update before mission-countdown decrement and world simulation.",
    0x00444DB7: "Only a positive shared mission countdown enters the frame-delta decrement path.",
    0x00444DD0: "Subtract the global frame delta from the active mission countdown.",
    0x00444DF5: "Set global level-event bit 2 when the countdown crosses below zero, immediately before clamping it to zero.",
    0x00448123: "Load rfpc-large.vf as the dedicated late-HUD/countdown font.",
    0x00448C27: "Scale pause backing opacity by 128 before truncation and the upper clamp to 255.",
    0x00448C5D: "Select full physical-display dimensions for the pause backing when the caller passes true.",
    0x00448CDA: "Create the persistent pause UI text from the exact literal PAUSED.",
    0x00448CFF: "Horizontally center PAUSED in RF's 640-unit logical UI space.",
    0x00448D14: "Move PAUSED 64 logical pixels above the vertical center of RF's 480-unit UI space.",
    0x00448D33: "Request the physical-display pause backing with opacity scale 1.0, yielding black alpha 128.",
    0x0044ABEA: "Ordinary non-zoom HUD composition renders the mission countdown only while its global remaining time is positive.",
    0x0044AC55: "Format countdown text with exact RF layout %02d:%04.1f (two-digit minutes and one-decimal seconds).",
    0x0044AC66: "Apply the hud.tbl countdown color before drawing the countdown string.",
    0x0044AC7A: "Render countdown text with the rfpc-large.vf font handle initialized at 0x00448110.",
    0x004E27A3: "Use exact initial alpha 128 for the local-player red damage tint.",
    0x004E27AC: "Use exact red channel 255, with green and blue zero, for the local-player damage tint.",
    0x004FC835: "Countdown_End writes zero to the shared mission-countdown seconds global.",
    0x00501D03: "station_blowup difficulty 0 sets the countdown to 90 seconds.",
    0x00501D11: "station_blowup difficulty 1 sets the countdown to 55 seconds.",
    0x00501D1F: "station_blowup difficulty 2 sets the countdown to 45 seconds.",
    0x00501D2D: "station_blowup difficulty 3 sets the countdown to 35 seconds.",
    0x00501D38: "All other Countdown_Begin events convert authored integer state at event +0x2B8 to countdown seconds.",
}

DATA = {
    0x006EDD3A: ("rf_game_paused", "Shared pause byte read by the pause gate query."),
    0x006EDD3C: ("rf_pause_overlay_initialized", "One-time initialization byte for the persistent PAUSED UI root."),
    0x006EDD68: ("rf_pause_overlay_ui_root", "Persistent UI record containing the PAUSED text object."),
    0x006EDD74: ("rf_pause_text_x", "Logical 640-wide horizontal origin of centered PAUSED text."),
    0x006EDD78: ("rf_pause_text_y", "Logical 480-high vertical origin of PAUSED text, offset 64 pixels above center."),
    0x006EDD7C: ("rf_pause_text_width", "Measured logical width of the persistent PAUSED text."),
    0x006EDD80: ("rf_pause_text_height", "Measured logical height of the persistent PAUSED text."),
    0x006EE048: ("rf_hud_countdown_x", "hud.tbl logical X coordinate for mission-countdown text."),
    0x006EE04C: ("rf_hud_countdown_y", "hud.tbl logical Y coordinate for mission-countdown text."),
    0x006EE6A0: ("rf_hud_countdown_color", "hud.tbl color applied to mission-countdown text."),
    0x006F29A4: ("rf_pause_font", "Font handle used when the persistent PAUSED UI text is created."),
    0x006FC430: ("rf_mission_countdown_remaining_seconds", "Shared pause-aware level mission countdown, saved and restored with level state."),
    0x0088E438: ("rf_hud_countdown_font", "rfpc-large.vf handle used by mission-countdown rendering."),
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
        function_results.append({"address": hex_ea(ea), "name": ida_funcs.get_func_name(ea)})

    instruction_results = []
    for ea, summary in sorted(INSTRUCTIONS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing expected instruction at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment instruction at %s" % hex_ea(ea))
        instruction_results.append({"address": hex_ea(ea), "disassembly": idc.generate_disasm_line(ea, 0) or ""})

    data_results = []
    for ea, (desired_name, summary) in sorted(DATA.items()):
        if not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name data at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment data at %s" % hex_ea(ea))
        data_results.append({"address": hex_ea(ea), "name": ida_name.get_name(ea)})

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")
    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "database_saved": True,
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print("UNREALRED_LATE_HUD_ANNOTATIONS functions=%d instructions=%d data=%d" % (
        len(function_results), len(instruction_results), len(data_results)))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
