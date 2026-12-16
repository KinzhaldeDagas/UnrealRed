"""Persist verified RF full-score and notification-feed evidence."""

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
MARKER = "UNREALRED VERIFIED [hud-score-feed]"

FUNCTIONS = {
    0x00492250: (
        "rf_multiplayer_full_scoreboard_render",
        "Draws exact Player/Frags/Ping DM and TDM rows, adds Caps in CTF, splits Deathmatch above 16 players, and reads ping from Player+0x1200+0x5AC.",
    ),
    0x0049D0B0: (
        "rf_multiplayer_hud_status_compose",
        "Always renders notifications first; full-score active then suppresses timer, compact standings, transient status, and lower-left team/CTF status only.",
    ),
    0x0049D7C0: (
        "rf_multiplayer_notification_feed_render",
        "Renders the eight-row upper feed, starts a 750 ms whole-panel fade after the shared hold expires, and applies prefix or whole-row color style 0-4/default.",
    ),
    0x0049EE40: (
        "rf_multiplayer_notification_enqueue",
        "Sanitizes percent markers, wraps to viewport width minus 320 with at most eight lines, shifts older rows upward, stores style, and rearms the shared 8000 ms hold.",
    ),
}

INSTRUCTIONS = {
    0x00492708: "Deathmatch switches from one centered table to two columns only when player count exceeds 16.",
    0x004929B0: "Read the signed 16-bit Frags field at score-record offset +2 for a Deathmatch row.",
    0x00492A04: "Reach the network state through Player+0x1200 before reading the row ping.",
    0x00492A0A: "Read the integer Ping field at network-state offset +0x5AC for a Deathmatch row.",
    0x004937CE: "Read the signed 16-bit Frags field at score-record offset +2 for a CTF row.",
    0x00493824: "Read the signed 16-bit Caps field at score-record offset +4 for a CTF row.",
    0x0049387D: "Read the integer Ping field at network-state offset +0x5AC for a CTF row.",
    0x0049D0B6: "Render the notification feed before checking the full-score active state.",
    0x0049D84F: "Start the whole-feed fade timer at exactly 750 milliseconds after the hold timer expires.",
    0x0049DA60: "Style 0 colors the measured player prefix red and leaves the suffix white.",
    0x0049DAD8: "Style 1 colors the measured player prefix blue and leaves the suffix white.",
    0x0049DB50: "Style 2 selects red for a whole notification row.",
    0x0049DB76: "Style 3 selects blue for a whole notification row.",
    0x0049DB9C: "Style 4 selects white; every other style falls through to RF HUD green.",
    0x0049F421: "Wrap the combined notification against viewport width minus 320 with a hard maximum of eight lines.",
    0x0049F4BE: "Shift older notification prefixes toward higher row indices to make room at the bottom of the feed.",
    0x0049F4DF: "Shift matching notification suffixes with their prefix and style records.",
    0x0049F662: "Store the caller's notification color style beside the new prefix/suffix row.",
    0x0049F68C: "Rearm the shared notification hold timer for exactly 8000 milliseconds after an accepted message.",
}

DATA = {
    0x00758448: ("rf_multiplayer_score_player_list", "Intrusive player list consumed by full and compact multiplayer score presentation."),
    0x0077FE28: ("rf_multiplayer_notification_rendered_row_count", "Count of non-empty notification rows visited by the current render pass."),
    0x0077FE60: ("rf_multiplayer_notification_fade_timer", "Whole-feed 750 ms fade timer armed after the hold expires."),
    0x0077FE70: ("rf_multiplayer_notification_prefix_rows", "Base of eight 20-byte notification records; string at record offset zero is the colorable prefix."),
    0x0077FE78: ("rf_multiplayer_notification_suffix_rows", "String at notification record offset +8, rendered after the optional measured prefix."),
    0x0077FE80: ("rf_multiplayer_notification_style_rows", "Integer style at notification record offset +16: prefix red/blue, row red/blue/white, or default green."),
    0x0077FF10: ("rf_multiplayer_notification_hold_timer", "Shared 8000 ms hold timer rearmed by each accepted notification."),
    0x0088E370: ("rf_full_score_deathmatch_title", "Localized DEATHMATCH title pointer."),
    0x0088E374: ("rf_full_score_ctf_title", "Localized CAPTURE THE FLAG title pointer."),
    0x0088E378: ("rf_full_score_team_deathmatch_title", "Localized TEAM DEATHMATCH title pointer."),
    0x0088DEC4: ("rf_full_score_player_header", "Localized Player column header pointer."),
    0x0088DEC8: ("rf_full_score_frags_header", "Localized Frags column header pointer."),
    0x0088DECC: ("rf_full_score_ping_header", "Localized Ping column header pointer."),
    0x0088DEDC: ("rf_full_score_caps_header", "Localized Caps column header pointer used only by CTF."),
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
    print("UNREALRED_SCORE_FEED_ANNOTATIONS functions=%d instructions=%d data=%d" % (
        len(function_results), len(instruction_results), len(data_results)))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
