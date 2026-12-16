"""Persist verified RF multiplayer HUD names and evidence into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [multiplayer-hud]"

FUNCTIONS = {
    0x00492230: (
        "rf_multiplayer_full_scoreboard_gate",
        "Forwards the caller's active byte to the full multiplayer score screen unless the decoded suppressor byte is set.",
    ),
    0x00492250: (
        "rf_multiplayer_full_scoreboard_render",
        "Draws the held full score screen in a centered 572x370 panel, sets the shared full-score active byte, and selects DM, CTF, or team layouts with score-logo and flag art.",
    ),
    0x0048FD40: (
        "rf_multiplayer_hud_render",
        "Post-gameplay multiplayer HUD dispatcher: chat input, status composition, power-up icons, notification overlay, and the gated server-level-transition notice.",
    ),
    0x0049D0B0: (
        "rf_multiplayer_hud_status_compose",
        "Composes notification feed, synchronized time-left, optional compact standings, transient match messages, target notice, and team/CTF status while the full score screen is inactive.",
    ),
    0x0049D180: (
        "rf_multiplayer_time_left_split",
        "Truncates synchronized end-time minus current-time to whole seconds, then splits the result into hours, minutes, and seconds globals.",
    ),
    0x0049D460: (
        "rf_multiplayer_time_left_render",
        "Formats Time Left as hours:minutes:seconds, advances green alpha by frame_delta*500 to 192, and right-aligns it 161 pixels from the viewport edge and 16 from the bottom.",
    ),
    0x0049D7C0: (
        "rf_multiplayer_notification_feed_render",
        "Draws the upper notification feed in a viewport-spanning black panel with a 750 ms fade-out and up to eight color-classified rows.",
    ),
    0x0049DCC0: (
        "rf_multiplayer_team_ctf_status_render",
        "Draws the 185x55 lower-left team status panel, CTF carrier/at-base/missing rows, team/flag art, local-carrier microflag, and right-aligned red/blue totals.",
    ),
    0x0049E850: (
        "rf_multiplayer_compact_scoreboard_render",
        "Draws the game-rule-gated compact Name/Team/Score table for 1-32 sorted players and a separate Red Team/Blue Team totals panel in team modes.",
    ),
    0x004ACE70: (
        "rf_multiplayer_powerup_icons_render",
        "Lazily loads and draws damage amplifier, invulnerability, and nano HUD icons from local-player flags 0x20000, 0x40000, and 0x80000 at decoded bottom anchors.",
    ),
}

INSTRUCTIONS = {
    0x0044AA75: "Request the full multiplayer score screen for the decoded multiplayer input state before ordinary HUD composition.",
    0x0044AA7F: "Read the shared full-score active byte; a rendered full score screen suppresses the remaining ordinary HUD.",
    0x0044ABD4: "Pass inactive to the score-screen gate during the ordinary path so its shared active byte is cleared.",
    0x00492283: "Reject the full score screen when the caller's held/active byte is clear.",
    0x004922B0: "Mark the full score screen active for the multiplayer status compositor's suppression check.",
    0x004923A7: "Draw the centered full-score backing panel at width 572, height 370, black alpha 150.",
    0x004923BC: "Lazily request score_rflogo.tga for the full score screen.",
    0x004931EE: "Lazily request the full red CTF flag art; the adjacent branch also requests its microflag.",
    0x0049325D: "Lazily request the full blue CTF flag art; the adjacent branch also requests its microflag.",
    0x00494523: "Clear the shared full-score active byte when the input is released or the full screen is ineligible.",
    0x0048FD55: "Compose multiplayer timer, standings, transient notices, and team/CTF status after optional chat input.",
    0x0048FD66: "Draw independently flagged local-player multiplayer power-up icons after status composition.",
    0x0048FDA9: "Require local multiplayer state flag 0x20 before drawing the server-level-transition notice.",
    0x0048FDCC: "Use the exact transition text Server is loading new level... at centered X, Y 10, green alpha 128.",
    0x0049D1B4: "Store trunc(end_time-current_time) as the whole synchronized seconds remaining.",
    0x0049D1B9: "Split an hour only when at least 3600 seconds remain.",
    0x0049D1EF: "Split a minute only when at least 60 post-hour seconds remain.",
    0x0049D473: "Require the multiplayer time-left visibility byte before formatting or drawing the clock.",
    0x0049D4CC: "Advance time-left alpha by RF frame delta multiplied by 500.",
    0x0049D4F1: "Clamp time-left alpha to the decoded maximum of 192.",
    0x0049D512: "Format the synchronized match clock as Time Left: %2.2d:%2.2d:%2.2d.",
    0x0049E880: "Compact standings are independently enabled by multiplayer game-rule flag bit 0 unless forced by the caller.",
    0x0049E8A3: "Reject compact standings above RF's fixed 32-player local array capacity.",
    0x0049E8F6: "Draw compact backing at X 185, Y 35, width 305, height 15*(players+1)+30, black alpha 128.",
    0x0049E91C: "Draw compact Name header at X 200, Y 50; Team and Score follow at X 300 and X 400.",
    0x0049EA3C: "Sort compact rows with the multiplayer score comparator when more than two players are present.",
    0x0049EC69: "Draw the separate compact team-total backing at width 115 and height 55.",
    0x0049ECFA: "Format the first team-total row with the exact Red Team: prefix.",
    0x0049EDBA: "Format the second team-total row with the exact Blue Team: prefix.",
    0x0049DD1E: "Draw the persistent lower-left team/CTF backing at X 10, bottom-65, width 185, height 55, black alpha 150.",
    0x0049DE02: "Only shorten the first CTF carrier name when it exceeds 15 characters.",
    0x0049DE15: "Take the first seven carrier-name characters before appending an ellipsis.",
    0x0049DEEE: "Render missing when the first flag has neither a carrier nor an at-base predicate.",
    0x0049DF13: "Render at base when the first flag's base predicate is true.",
    0x0049DF6A: "Only shorten the second CTF carrier name when it exceeds 15 characters.",
    0x0049DF7D: "Take the first seven second-carrier characters before appending an ellipsis.",
    0x0049E056: "Render missing when the second flag has neither a carrier nor an at-base predicate.",
    0x0049E07B: "Render at base when the second flag's base predicate is true.",
    0x0049E165: "Draw the first full flag icon at X 17, bottom-61.",
    0x0049E185: "Draw the second full flag icon at X 17, bottom-35.",
    0x004ACE97: "Player flag 0x20000 selects the damage-amplifier icon at X 324, bottom-53.",
    0x004ACF0C: "Player flag 0x40000 selects the invulnerability icon at X 271, bottom-53.",
    0x004ACF81: "Player flag 0x80000 selects the nano icon at X 384, bottom-53.",
}

DATA = {
    0x0077FE3C: ("rf_multiplayer_time_left_alpha", "Green time-left alpha advanced by frame_delta*500 and clamped to 192."),
    0x0077FE40: ("rf_multiplayer_time_left_hours", "Whole hours split from synchronized multiplayer seconds remaining."),
    0x0077FE44: ("rf_multiplayer_time_left_minutes", "Whole post-hour minutes split from synchronized multiplayer seconds remaining."),
    0x0077FE48: ("rf_multiplayer_time_left_seconds", "Whole post-minute seconds remaining for the multiplayer clock."),
    0x0077FE4C: ("rf_multiplayer_time_left_visible", "Visibility byte gating multiplayer time-left rendering."),
    0x007B253C: ("rf_hud_powerup_invulnerability_bitmap", "Lazy bitmap handle loaded from hud_pow_invuln.tga."),
    0x007B2540: ("rf_hud_powerup_nano_bitmap", "Lazy bitmap handle loaded from hud_pow_nano.tga."),
    0x007B2544: ("rf_hud_powerup_damage_bitmap", "Lazy bitmap handle loaded from hud_pow_damage.tga."),
    0x00757BAC: ("rf_full_score_red_flag_bitmap", "Full scoreboard red-flag bitmap loaded from hud_flag_red.tga."),
    0x00757BB4: ("rf_full_score_red_microflag_bitmap", "Full scoreboard red microflag bitmap loaded from hud_microflag_red.tga."),
    0x00757BB8: ("rf_full_score_blue_microflag_bitmap", "Full scoreboard blue microflag bitmap loaded from hud_microflag_blue.tga."),
    0x00757BBC: ("rf_full_score_blue_flag_bitmap", "Full scoreboard blue-flag bitmap loaded from hud_flag_blue.tga."),
    0x00757BC0: ("rf_full_score_logo_bitmap", "Full scoreboard RF logo bitmap loaded from score_rflogo.tga."),
    0x00662920: ("rf_compact_score_red_flag_bitmap", "First full flag bitmap used at X 17, bottom-61 by compact team/CTF status."),
    0x00662924: ("rf_compact_score_blue_flag_bitmap", "Second full flag bitmap used at X 17, bottom-35 by compact team/CTF status."),
    0x00662928: ("rf_compact_score_team_logo_bitmap", "Team-logo bitmap drawn behind the local player's compact team row."),
    0x0066292C: ("rf_compact_score_red_microflag_bitmap", "First local-carrier microflag bitmap drawn by compact CTF status."),
    0x00662930: ("rf_compact_score_blue_microflag_bitmap", "Second local-carrier microflag bitmap drawn by compact CTF status."),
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
    print("UNREALRED_MULTIPLAYER_HUD_ANNOTATIONS functions=%d instructions=%d data=%d" % (
        len(function_results), len(instruction_results), len(data_results)))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
