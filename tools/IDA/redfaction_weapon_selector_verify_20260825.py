"""Verify saved RF weapon-selector annotations after a clean reopen."""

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
MARKER = "UNREALRED VERIFIED [weapon-selector]"

FUNCTIONS = {
    0x004DBC30: "rf_weapon_selector_initialize",
    0x004DC860: "rf_weapon_selector_draw",
    0x004DD780: "rf_player_cycle_weapon_next",
    0x004DDD80: "rf_player_cycle_weapon_previous",
    0x004E1060: "rf_player_dispatch_action_input",
    0x00508990: "rf_weapon_definition_parse",
}

INSTRUCTIONS = (
    0x004DBD36, 0x004DBD5B, 0x004DBD78, 0x004DBD95, 0x004DBDB2,
    0x004DC874, 0x004DC885, 0x004DC8A4, 0x004DC8B3, 0x004DC8EC,
    0x004DCD20, 0x004DCD43, 0x004DCD5A, 0x004DCD71, 0x004DCDA3,
    0x004DCE89, 0x004DCEDA, 0x004DCF0F, 0x004DD848, 0x004DD84D,
    0x004DDA94, 0x004DDC62, 0x004DDE48, 0x004DDE4D, 0x004DDE57,
    0x004DDE5C, 0x004DDFA1, 0x004DE190, 0x004E11DE, 0x004E11F6,
    0x004E1209, 0x004E1210, 0x004E1231, 0x004E1270, 0x004E127B,
    0x004E1282, 0x004E12A3, 0x005089E7, 0x00508D63,
)

DATA = {
    0x0087C100: "rf_weapon_selector_off_sound_event",
    0x0087C104: "rf_weapon_selector_on_sound_event",
    0x0087C108: "rf_weapon_selector_scroll_sound_event",
    0x0087C10C: "rf_weapon_selector_current_cycle_slot",
    0x0087C310: "rf_weapon_selector_select_sound_event",
    0x0087C5B8: "rf_weapon_selector_icon_cache",
    0x0087C63D: "rf_weapon_selector_is_open",
    0x0087C64C: "rf_weapon_selector_deadline_event",
    0x00912008: "rf_weapon_records_display_name",
    0x00912524: "rf_weapon_records_selector_icon",
}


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
    for ea, expected_name in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
        if actual_name != expected_name:
            raise RuntimeError("Function name mismatch at %s: %s" % (hex_ea(ea), actual_name))
        if MARKER not in (comment or ""):
            raise RuntimeError("Function marker missing at %s" % hex_ea(ea))
        function_results.append({
            "address": hex_ea(ea),
            "name": actual_name,
            "comment": comment or "",
        })

    instruction_results = []
    for ea in INSTRUCTIONS:
        comment = ida_bytes.get_cmt(ea, True) or ""
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing instruction at %s" % hex_ea(ea))
        if MARKER not in comment:
            raise RuntimeError("Instruction marker missing at %s" % hex_ea(ea))
        instruction_results.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": comment,
        })

    data_results = []
    for ea, expected_name in sorted(DATA.items()):
        actual_name = ida_name.get_name(ea) or ""
        comment = ida_bytes.get_cmt(ea, True) or ""
        if actual_name != expected_name:
            raise RuntimeError("Data name mismatch at %s: %s" % (hex_ea(ea), actual_name))
        if MARKER not in comment:
            raise RuntimeError("Data marker missing at %s" % hex_ea(ea))
        data_results.append({
            "address": hex_ea(ea),
            "name": actual_name,
            "comment": comment,
        })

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
        "UNREALRED_WEAPON_SELECTOR_VERIFY functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
