"""Verify persisted RF in-game HUD annotations after a clean reopen."""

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
MARKER = "UNREALRED VERIFIED [ingame-hud-layers]"

FUNCTIONS = {
    0x0044A9E0: "rf_player_hud_render_ordinary",
    0x0044D7E0: "rf_hud_status_bitmaps_initialize",
    0x0044D9A0: "rf_hud_directional_damage_render",
    0x0044DAC0: "rf_hud_player_status_render",
    0x0044DFD0: "rf_hud_directional_damage_update",
    0x0044E150: "rf_hud_reticle_render",
    0x004E4C70: "rf_player_runtime_state_snapshot",
    0x004E5200: "rf_player_runtime_state_restore",
}

INSTRUCTIONS = (
    0x0044A9FA, 0x0044AA06, 0x0044AB36, 0x0044AB51, 0x0044AB6B,
    0x0044AB73, 0x0044ABA7, 0x0044CF1C, 0x0044D85A, 0x0044D886,
    0x0044D9FD, 0x0044DA08, 0x0044DA4A, 0x0044DFE4, 0x0044DFE7,
    0x0044E01C, 0x0044E032, 0x0044E067, 0x0044E076, 0x0044E2F8,
    0x004E4E09, 0x004E4E26, 0x004E4E45, 0x004E4E65, 0x004E4E85,
    0x004E5340, 0x004E5357, 0x004E536F, 0x004E5387, 0x004E539E,
)

DATA = {
    0x00661868: "rf_hud_damage_indicator_on_foot_bitmap",
    0x0066186C: "rf_hud_damage_indicator_vehicle_bitmap",
    0x00661870: "rf_hud_damage_indicator_on_foot_vertical_bitmap",
    0x00661874: "rf_hud_damage_indicator_vehicle_vertical_bitmap",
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
        name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
        if name != expected_name:
            raise RuntimeError("Function name mismatch at %s: %s" % (hex_ea(ea), name))
        if MARKER not in (comment or ""):
            raise RuntimeError("Function marker missing at %s" % hex_ea(ea))
        function_results.append({"address": hex_ea(ea), "name": name, "comment": comment or ""})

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
        name = ida_name.get_name(ea) or ""
        comment = ida_bytes.get_cmt(ea, True) or ""
        if name != expected_name:
            raise RuntimeError("Data name mismatch at %s: %s" % (hex_ea(ea), name))
        if MARKER not in comment:
            raise RuntimeError("Data marker missing at %s" % hex_ea(ea))
        data_results.append({"address": hex_ea(ea), "name": name, "comment": comment})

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
        "UNREALRED_INGAME_HUD_VERIFY functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
