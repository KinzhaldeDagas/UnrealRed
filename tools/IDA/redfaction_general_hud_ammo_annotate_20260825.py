"""Persist hash-locked RF gameplay-HUD ammo rendering evidence."""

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
MARKER = "UNREALRED VERIFIED [hud-ammo-general]"

FUNCTIONS = {
    0x00419540: (
        "rf_math_ceil_float",
        "Thin float wrapper that forwards to rf_math_ceil_float_core and returns its ceiling result. The prior imported-symbol-derived log name was not faithful to the called implementation.",
    ),
    0x00419560: (
        "rf_math_ceil_float_core",
        "Converts one float to its ceiling by calling the CRT ceil routine and returning the result as a float.",
    ),
    0x0044E4E0: (
        "rf_hud_ammo_clip_render",
        "Renders ordinary positive-clip ammo status, including loaded and reserve integer numerals at their separate hud.tbl coordinate pairs.",
    ),
    0x0044E930: (
        "rf_hud_ammo_icon_resolve",
        "Resolves a weapon's ammo-record index and returns that ammo record's HUD bitmap handle, or -1 when no icon is available.",
    ),
    0x0044E970: (
        "rf_hud_ammo_special_power_render",
        "Renders Riot Stick and Flamethrower power ammo. It fills the bar from loaded/clip, formats reserve as ceil(reserve/clip), and emits only that one reserve numeral.",
    ),
    0x0044EFB0: (
        "rf_hud_ammo_noclip_render",
        "Renders the no-positive-clip ammo branch from the owning entity's reserve pool as one integer numeral.",
    ),
    0x0044F220: (
        "rf_hud_weapon_ammo_dispatch",
        "Dispatches selected-weapon HUD ammo rendering after ownership and HUD gates: positive clips use ordinary rendering except the paired machine-pistol branch and Riot Stick/Flamethrower power rendering; non-positive clips use the reserve-only renderer.",
    ),
    0x00510240: (
        "rf_weapon_has_positive_clip_size",
        "Returns true only for a valid weapon index whose 1360-byte WeaponInfo record has a clip-size dword greater than zero at offset 0x88.",
    ),
}

INSTRUCTIONS = {
    0x0041954A: "Forward the wrapper's float argument to the decoded ceiling core.",
    0x0041956D: "Call the CRT ceil routine; this disproves the stale log interpretation.",
    0x0044E9A2: "Read the selected weapon's ammo-record index from WeaponInfo offset 0x24.",
    0x0044E9AB: "Read reserve ammo from Entity +0x2AC plus four bytes per ammo-record index.",
    0x0044E9C1: "Divide reserve ammo by the selected WeaponInfo clip-size dword at offset 0x88.",
    0x0044E9D1: "Apply float ceiling before converting the special reserve display to an integer.",
    0x0044EAB1: "Select the red or green signal from loaded ammo at Entity +0x32C plus four bytes per weapon index.",
    0x0044EB5E: "Read loaded special ammo from Entity +0x32C plus four bytes per weapon index.",
    0x0044EB6B: "Read selected clip size from WeaponInfo offset 0x88 for power-bar normalization.",
    0x0044EB99: "Normalize power-bar fill as loaded ammo divided by clip size.",
    0x0044EE66: "Draw the normalized power-bar fill rectangle when its integer width is positive.",
    0x0044EEDF: "Pass the ceiling-derived reserve clip count into the only numeral string built by this renderer.",
    0x0044EF83: "Draw the renderer's sole numeral at the reserve coordinate pair; no loaded-ammo numeral draw occurs in this function.",
    0x0044F3C1: "Gate clip/no-clip dispatch through the positive-clip-size predicate.",
    0x0044F445: "Compare the selected weapon against the resolved Riot Stick id.",
    0x0044F450: "Compare the selected weapon against the resolved Flamethrower id.",
    0x0044F464: "Dispatch Riot Stick or Flamethrower to the special power-ammo renderer.",
    0x0044F47A: "Dispatch all other ordinary positive-clip weapons to the clip renderer.",
    0x0044F48C: "Dispatch weapons without a positive clip size to the reserve-only renderer.",
    0x00510261: "Require WeaponInfo clip size at offset 0x88 to be strictly greater than zero.",
}

DATA = {
    0x00911C94: (
        "rf_weapon_id_riot_stick",
        "Runtime weapon id resolved from the exact authored name Riot Stick and selected for special HUD power-ammo rendering.",
    ),
    0x00911CAC: (
        "rf_weapon_id_flamethrower",
        "Runtime weapon id initialized from the exact authored name flamethrower and selected for special HUD power-ammo rendering.",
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
        if ida_bytes.get_bytes(ea, 4) is None:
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
            "special_weapons": ["Riot Stick", "flamethrower"],
            "special_reserve_formula": "ceil(reserve_ammo / clip_size)",
            "special_loaded_numeral_draw_count": 0,
            "special_reserve_numeral_draw_count": 1,
            "special_bar_formula": "loaded_ammo / clip_size",
            "positive_clip_record_offset": "0x88",
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GENERAL_HUD_AMMO_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
