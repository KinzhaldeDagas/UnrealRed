"""Verify persisted RF weapon holding annotations after a clean database reopen."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [weapon-holding-variants]"

FUNCTIONS = {
    0x004AE300: "rf_splitscreen_match_initialize",
    0x004AEDD0: "rf_splitscreen_player_entity_create",
    0x004E1B00: "rf_player_viewport_mode_set",
    0x004E7A10: "rf_player_update_fpgun_presentation",
    0x004E8A70: "rf_player_render_fpgun",
    0x00508990: "rf_weapon_definition_parse",
}

INSTRUCTIONS = (
    0x004AE306,
    0x004AE3CC,
    0x004AE3DC,
    0x004AE3EF,
    0x004E1CF2,
    0x004E7A6C,
    0x004E7A7A,
    0x004E7A8C,
    0x004E7AB3,
    0x004E8D2E,
    0x004E8D3C,
    0x004E8D4D,
    0x004E8D79,
    0x00508E8F,
    0x00508E9D,
    0x00508EC0,
    0x00508ECE,
    0x00508EE1,
    0x00508EFD,
)

DATA = {
    0x00662C6C: "rf_splitscreen_local_player_count",
    0x007B25D0: "rf_splitscreen_runtime_active",
    0x00912000: "rf_weapon_records",
    0x0091204C: "rf_weapon_records_first_person_offset",
    0x00912058: "rf_weapon_records_first_person_offset_ss",
    0x00912074: "rf_weapon_records_first_person_fov",
    0x00912078: "rf_weapon_records_splitscreen_fov",
}


def require_marker(comment, kind, ea):
    if MARKER not in (comment or ""):
        raise RuntimeError("Missing %s marker at 0x%08X" % (kind, ea))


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
    for ea, expected_name in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing function at 0x%08X" % ea)
        actual_name = ida_funcs.get_func_name(ea)
        if actual_name != expected_name:
            raise RuntimeError("Unexpected name at 0x%08X: %s" % (ea, actual_name))
        comment = ida_funcs.get_func_cmt(function, True) or ""
        require_marker(comment, "function", ea)
        function_results.append({"address": "0x%08X" % ea, "name": actual_name})

    instruction_results = []
    for ea in INSTRUCTIONS:
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing instruction at 0x%08X" % ea)
        require_marker(ida_bytes.get_cmt(ea, True), "instruction", ea)
        instruction_results.append({"address": "0x%08X" % ea})

    data_results = []
    for ea, expected_name in sorted(DATA.items()):
        actual_name = ida_name.get_name(ea)
        if actual_name != expected_name:
            raise RuntimeError("Unexpected data name at 0x%08X: %s" % (ea, actual_name))
        require_marker(ida_bytes.get_cmt(ea, True), "data", ea)
        data_results.append({"address": "0x%08X" % ea, "name": actual_name})

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "clean_reopen_verified": True,
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_HOLD_VERIFY functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
