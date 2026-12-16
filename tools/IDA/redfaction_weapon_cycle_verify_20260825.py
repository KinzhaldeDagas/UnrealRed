"""Verify saved RF weapon-cycle annotations after a clean reopen."""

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
MARKER = "UNREALRED VERIFIED [weapon-cycle]"

FUNCTIONS = {
    0x004DC860: "rf_weapon_selector_draw",
    0x004DCF70: "rf_player_weapon_available_ammo",
    0x004DD780: "rf_player_cycle_weapon_next",
    0x004DDCB0: "rf_player_cycle_candidate_is_usable",
    0x004DDD80: "rf_player_cycle_weapon_previous",
    0x004DF180: "rf_player_request_weapon_switch",
    0x004E1060: "rf_player_dispatch_action_input",
    0x005087F0: "rf_weapon_definition_register_player_order",
    0x0050D5B0: "rf_weapon_table_initialize",
}

INSTRUCTIONS = (
    0x004DCC47, 0x004DCFAC, 0x004DCFC8, 0x004DCFF5, 0x004DD011,
    0x004DD909, 0x004DD936, 0x004DDA5E, 0x004DDAEE, 0x004DDAFA,
    0x004DDB62, 0x004DDB7B, 0x004DDBB4, 0x004DDCBF, 0x004DDD15,
    0x004DDD28, 0x004DDD3D, 0x004DDD4A, 0x004DDD64, 0x004DDF7B,
    0x004DDFF9, 0x004DE005, 0x004DE06E, 0x004DE085, 0x004DE0BF,
    0x004DE175, 0x004E11F6, 0x004E15C5, 0x004E15DA, 0x004E16F1,
    0x004E1703, 0x004E1715, 0x004E1727, 0x004E1764, 0x005088B5,
    0x005088EB, 0x00508900, 0x00508906, 0x0050D64E, 0x0050D661,
    0x0050D674, 0x0050D684,
)

DATA = {
    0x0087C10C: "rf_weapon_selector_current_cycle_slot",
    0x0087C110: "rf_weapon_cycle_slots_weapon_index",
    0x0087C114: "rf_weapon_cycle_slots_runtime_icon",
    0x0087C11C: "rf_weapon_cycle_slots_category",
    0x0087C318: "rf_local_fpgun_player",
    0x0087C530: "rf_default_weapon_preference_order",
    0x0087C63D: "rf_weapon_selector_is_open",
    0x00912520: "rf_weapon_records_category",
    0x00912530: "rf_weapon_records_cycle_position",
    0x00912534: "rf_weapon_records_preference_position",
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
        "UNREALRED_WEAPON_CYCLE_VERIFY functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
