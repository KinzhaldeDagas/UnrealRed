"""Persist hash-locked RF weapon holding variant evidence into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [weapon-holding-variants]"

FUNCTIONS = {
    0x004AE300: (
        "rf_splitscreen_match_initialize",
        "Activates RF split-screen runtime state, creates one entity per configured local player, and assigns viewport modes 2 and 3 for two players or mode 0 for one player.",
    ),
    0x004AEDD0: (
        "rf_splitscreen_player_entity_create",
        "Creates and initializes the gameplay entity owned by one split-screen Player record before viewport assignment.",
    ),
    0x004E1B00: (
        "rf_player_viewport_mode_set",
        "Builds the viewport rectangle and base FOV for modes 0..7, then persists the selected mode at Player+0xDC. Modes 2 and 3 are the top and bottom two-player split-screen views.",
    ),
    0x004E7A10: (
        "rf_player_update_fpgun_presentation",
        "Updates the local first-person gun. Base placement selects WeaponInfo+0x58 only when split-screen runtime is active and Player+0xDC is nonzero; otherwise it selects WeaponInfo+0x4C, then rotates by camera orientation and adds camera position before sway/pivot processing.",
    ),
    0x004E8A70: (
        "rf_player_render_fpgun",
        "Renders the local first-person gun. Foreground projection selects WeaponInfo+0x78 under the same split-screen-active and nonzero Player+0xDC gate, otherwise WeaponInfo+0x74, then restores the ordinary camera projection after rendering.",
    ),
    0x00508990: (
        "rf_weapon_definition_parse",
        "Parses one 1360-byte WeaponInfo record. With a first-person mesh it stores required normal and SS offsets at +0x4C/+0x58 and optional normal and split-screen FOVs at +0x74/+0x78; absent FOV entries receive the current default camera FOV.",
    ),
}

INSTRUCTIONS = {
    0x004AE306: "Set the split-screen runtime-active byte before local player/entity and viewport initialization.",
    0x004AE3CC: "Two-player setup assigns viewport mode 2 to local player one.",
    0x004AE3DC: "Two-player setup assigns viewport mode 3 to local player two.",
    0x004AE3EF: "Single-player setup assigns viewport mode 0, which leaves SS weapon fields unselected.",
    0x004E1CF2: "Persist viewport mode at Player+0xDC; fpgun placement and rendering test this field for nonzero.",
    0x004E7A6C: "Begin the shared split-screen selector used for authored fpgun placement.",
    0x004E7A7A: "Require Player+0xDC to be nonzero in addition to split-screen runtime state.",
    0x004E7A8C: "Select WeaponInfo+0x58, the authored $1st Person offset SS vector, with 1360-byte record stride.",
    0x004E7AB3: "Fallback selects WeaponInfo+0x4C, the authored ordinary $1st Person offset vector.",
    0x004E8D2E: "Begin the identical split-screen selector for first-person gun projection.",
    0x004E8D3C: "Require the persisted Player+0xDC viewport mode to be nonzero.",
    0x004E8D4D: "Load WeaponInfo+0x78, the split-screen foreground FOV.",
    0x004E8D79: "Fallback loads WeaponInfo+0x74, the ordinary foreground FOV.",
    0x00508E8F: "Store an authored $1st person FOV at WeaponInfo+0x74.",
    0x00508E9D: "When ordinary fpgun FOV is absent, store the current default camera FOV at +0x74.",
    0x00508EC0: "Store an authored $Splitscreen FOV at WeaponInfo+0x78.",
    0x00508ECE: "When split-screen FOV is absent, store the current default camera FOV at +0x78; it does not inherit +0x74.",
    0x00508EE1: "Parse required $1st Person offset into WeaponInfo+0x4C.",
    0x00508EFD: "Parse required $1st Person offset SS into WeaponInfo+0x58.",
}

DATA = {
    0x00662C6C: (
        "rf_splitscreen_local_player_count",
        "Configured local player count consumed by RF split-screen match initialization.",
    ),
    0x007B25D0: (
        "rf_splitscreen_runtime_active",
        "Split-screen runtime-active byte. Fpgun placement and projection additionally require Player+0xDC to be nonzero before selecting SS weapon fields.",
    ),
    0x00912000: (
        "rf_weapon_records",
        "Base of the fixed 1360-byte WeaponInfo record array.",
    ),
    0x0091204C: (
        "rf_weapon_records_first_person_offset",
        "WeaponInfo record-zero +0x4C; authored ordinary first-person offset vector, repeated every 1360 bytes.",
    ),
    0x00912058: (
        "rf_weapon_records_first_person_offset_ss",
        "WeaponInfo record-zero +0x58; authored split-screen first-person offset vector, repeated every 1360 bytes.",
    ),
    0x00912074: (
        "rf_weapon_records_first_person_fov",
        "WeaponInfo record-zero +0x74; ordinary first-person foreground FOV, repeated every 1360 bytes.",
    ),
    0x00912078: (
        "rf_weapon_records_splitscreen_fov",
        "WeaponInfo record-zero +0x78; split-screen foreground FOV, repeated every 1360 bytes.",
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
            "ordinary_offset": "0x4C",
            "splitscreen_offset": "0x58",
            "ordinary_fov": "0x74",
            "splitscreen_fov": "0x78",
            "player_viewport_mode": "0xDC",
            "splitscreen_fov_missing_uses_default_not_ordinary": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_HOLD_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
