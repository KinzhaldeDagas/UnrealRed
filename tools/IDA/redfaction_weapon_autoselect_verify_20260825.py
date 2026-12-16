"""Verify saved RF weapon automatic-selection annotations after a clean reopen."""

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
MARKER = "UNREALRED VERIFIED [weapon-autoselect]"

FUNCTIONS = {
    0x0046B720: "rf_settings_toggle_autoswitch_weapons",
    0x0046B790: "rf_settings_toggle_autoswitch_explosives",
    0x0046BD50: "rf_gameplay_settings_menu_initialize",
    0x004750C0: "rf_inventory_apply_weapon_pickup",
    0x004DBB50: "rf_player_initialize_weapon_preference_order",
    0x004DBBA0: "rf_player_weapon_preference_rank",
    0x004DF180: "rf_player_request_weapon_switch",
    0x004E1EE0: "rf_player_find_usable_preferred_weapon",
    0x004E1FE0: "rf_player_autoswitch_exhausted_weapon",
    0x005087F0: "rf_weapon_definition_register_player_order",
    0x00508990: "rf_weapon_definition_parse",
    0x00511C00: "rf_weapon_can_damage_self",
}

INSTRUCTIONS = (
    0x0046B742, 0x0046B7BA, 0x0046C1AF, 0x0046C219,
    0x0047555D, 0x0047556F, 0x00475575, 0x00475587,
    0x0047559A, 0x004755B0, 0x004755C1, 0x004755CF,
    0x004DBB7D, 0x004DBB84,
    0x004E1F2F, 0x004E1F96, 0x004E1FA8, 0x004E1FBC,
    0x004E1FC4, 0x004E1FCE, 0x004E2020, 0x004E223E, 0x004E225B,
    0x004E202E,
    0x0050887E, 0x00508940, 0x00508978,
    0x00508B73, 0x00508B9C, 0x00508BBA, 0x00508C70, 0x00508C7D,
    0x00511C18, 0x00511C1E,
)

DATA = {
    0x0087C530: "rf_default_weapon_preference_order",
    0x00911CA8: "rf_weapon_index_grenade",
    0x00912268: "rf_weapon_records_flags2",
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
        "UNREALRED_WEAPON_AUTOSELECT_VERIFY functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
