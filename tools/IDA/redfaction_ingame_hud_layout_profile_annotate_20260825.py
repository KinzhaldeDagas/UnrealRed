"""Persist hash-locked RF gameplay-HUD layout-profile evidence."""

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
MARKER = "UNREALRED VERIFIED [hud-layout-profile]"

FUNCTIONS = {
    0x0044A580: (
        "rf_hud_layout_profile_select_width",
        "Selects a gameplay-HUD coordinate profile by exact width only. Widths 640, 800, 1024, and 1280 copy exactly 0x180 bytes into the active coordinate buffer; every other width returns without modifying that buffer.",
    ),
    0x0044A610: (
        "rf_hud_table_load_and_select_profile",
        "Loads hud.tbl colors and the #640x480, #800x600, #1024x768, and #1280x1024 coordinate sections, closes parsing, then selects a profile using its integer argument.",
    ),
    0x0044A860: (
        "rf_hud_layout_profile_parse_coordinates",
        "Parses sparse HUD coordinate records as index, x, y triples into one 48-pair destination block, stopping at #End or when the next index is at least 48.",
    ),
    0x0044A8D0: (
        "rf_hud_initialize",
        "One-time HUD initialization obtains two display values, passes the first into the hud.tbl loader/profile selector, then loads HUD fonts and initializes the remaining HUD subsystems.",
    ),
}

INSTRUCTIONS = {
    0x0044A58C: "Branch on the selector argument relative to exact width 1024; no height value is read by this function.",
    0x0044A59E: "Match exact width 640.",
    0x0044A5A7: "Match exact width 800.",
    0x0044A5B2: "Match exact width 1280.",
    0x0044A5BD: "Copy count is 0x60 dwords, exactly 0x180 bytes or 48 coordinate pairs, for width 640.",
    0x0044A5D0: "Copy count is 0x60 dwords, exactly 0x180 bytes or 48 coordinate pairs, for width 800.",
    0x0044A5E3: "Copy count is 0x60 dwords, exactly 0x180 bytes or 48 coordinate pairs, for width 1024.",
    0x0044A5F6: "Copy count is 0x60 dwords, exactly 0x180 bytes or 48 coordinate pairs, for width 1280.",
    0x0044A607: "Unsupported widths reach this common return without writing the active coordinate buffer.",
    0x0044A793: "Pass the #640x480 destination coordinate block to the sparse profile parser.",
    0x0044A7B9: "Pass the #800x600 destination coordinate block to the sparse profile parser.",
    0x0044A7DF: "Pass the #1024x768 destination coordinate block to the sparse profile parser.",
    0x0044A805: "Pass the #1280x1024 destination coordinate block to the sparse profile parser.",
    0x0044A828: "Select the active coordinate block using only the loader's integer argument after all four sections are parsed.",
    0x0044A86D: "Test for the #End section marker before reading another sparse coordinate record.",
    0x0044A88C: "Stop parsing when the next coordinate index is at least 48.",
    0x0044A8A2: "Store the parsed X value at destination[index].x.",
    0x0044A8B3: "Store the parsed Y value at destination[index].y.",
    0x0044A8FF: "Initialize hud.tbl using the first display value obtained by the HUD bootstrap.",
}

DATA = {
    0x006EDF10: (
        "rf_hud_active_layout_coordinates",
        "Active 48-pair gameplay-HUD coordinate block. Exact supported widths replace all 0x180 bytes; unsupported widths preserve its previous contents.",
    ),
    0x006EE098: (
        "rf_hud_layout_coordinates_800x600",
        "The 48-pair #800x600 coordinate block populated from hud.tbl before profile selection.",
    ),
    0x006EE218: (
        "rf_hud_layout_coordinates_1024x768",
        "The 48-pair #1024x768 coordinate block populated from hud.tbl before profile selection.",
    ),
    0x006EE398: (
        "rf_hud_layout_coordinates_1280x1024",
        "The 48-pair #1280x1024 coordinate block populated from hud.tbl before profile selection.",
    ),
    0x006EE518: (
        "rf_hud_layout_coordinates_640x480",
        "The 48-pair #640x480 coordinate block populated from hud.tbl before profile selection.",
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
            raise RuntimeError("Missing expected instruction at %s" % hex_ea(ea))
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
        raw = ida_bytes.get_bytes(ea, 0x180)
        if raw is None or len(raw) != 0x180:
            raise RuntimeError("Missing expected data at %s" % hex_ea(ea))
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
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "database_saved": True,
        "verified_invariants": {
            "selection_uses_width_only": True,
            "supported_widths": [640, 800, 1024, 1280],
            "profile_size_bytes": 0x180,
            "coordinate_pair_count": 48,
            "unsupported_width_preserves_active_profile": True,
            "coordinates_are_loaded_from_hud_tbl": True,
            "aspect_ratio_transform_observed": False,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_HUD_LAYOUT_PROFILE_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
