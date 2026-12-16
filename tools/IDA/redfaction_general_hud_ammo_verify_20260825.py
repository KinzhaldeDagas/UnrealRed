"""Clean-reopen verification for persisted RF gameplay-HUD ammo evidence."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_name
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [hud-ammo-general]"
FUNCTION_NAMES = {
    0x00419540: "rf_math_ceil_float",
    0x00419560: "rf_math_ceil_float_core",
    0x0044E4E0: "rf_hud_ammo_clip_render",
    0x0044E930: "rf_hud_ammo_icon_resolve",
    0x0044E970: "rf_hud_ammo_special_power_render",
    0x0044EFB0: "rf_hud_ammo_noclip_render",
    0x0044F220: "rf_hud_weapon_ammo_dispatch",
    0x00510240: "rf_weapon_has_positive_clip_size",
}
INSTRUCTION_ADDRESSES = [
    0x0041954A, 0x0041956D, 0x0044E9A2, 0x0044E9AB, 0x0044E9C1,
    0x0044E9D1, 0x0044EAB1, 0x0044EB5E, 0x0044EB6B, 0x0044EB99,
    0x0044EE66, 0x0044EEDF, 0x0044EF83, 0x0044F3C1, 0x0044F445,
    0x0044F450, 0x0044F464, 0x0044F47A, 0x0044F48C, 0x00510261,
]
DATA_NAMES = {
    0x00911C94: "rf_weapon_id_riot_stick",
    0x00911CAC: "rf_weapon_id_flamethrower",
}


def hex_ea(ea):
    return "0x%08X" % ea


def direct_call_target(ea):
    targets = list(idautils.CodeRefsFrom(ea, False))
    return targets[0] if len(targets) == 1 else None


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

    failures = []
    functions = []
    for ea, expected_name in sorted(FUNCTION_NAMES.items()):
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        if not function or function.start_ea != ea:
            failures.append("missing function %s" % hex_ea(ea))
        if actual_name != expected_name:
            failures.append("function name %s expected=%s actual=%s" % (hex_ea(ea), expected_name, actual_name))
        if MARKER not in (comment or ""):
            failures.append("function marker missing %s" % hex_ea(ea))
        functions.append({"address": hex_ea(ea), "name": actual_name, "comment": comment or ""})

    instructions = []
    for ea in INSTRUCTION_ADDRESSES:
        comment = ida_bytes.get_cmt(ea, True) or ""
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            failures.append("instruction missing %s" % hex_ea(ea))
        if MARKER not in comment:
            failures.append("instruction marker missing %s" % hex_ea(ea))
        instructions.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": comment,
        })

    data = []
    for ea, expected_name in sorted(DATA_NAMES.items()):
        actual_name = ida_name.get_name(ea)
        comment = ida_bytes.get_cmt(ea, True) or ""
        if actual_name != expected_name:
            failures.append("data name %s expected=%s actual=%s" % (hex_ea(ea), expected_name, actual_name))
        if MARKER not in comment:
            failures.append("data marker missing %s" % hex_ea(ea))
        data.append({"address": hex_ea(ea), "name": actual_name, "comment": comment})

    expected_calls = {
        0x0041954A: 0x00419560,
        0x0044E9D1: 0x00419540,
        0x0044F3C1: 0x00510240,
        0x0044F464: 0x0044E970,
        0x0044F47A: 0x0044E4E0,
        0x0044F48C: 0x0044EFB0,
    }
    for call_ea, expected_target in expected_calls.items():
        actual_target = direct_call_target(call_ea)
        if actual_target != expected_target:
            failures.append(
                "call target %s expected=%s actual=%s"
                % (hex_ea(call_ea), hex_ea(expected_target), hex_ea(actual_target or 0))
            )

    ceil_target = direct_call_target(0x0041956D)
    ceil_name = ida_name.get_name(ceil_target) if ceil_target is not None else ""
    if "ceil" not in ceil_name.lower():
        failures.append("ceiling core does not call a ceil symbol: %s" % ceil_name)

    special_function = ida_funcs.get_func(0x0044E970)
    numeral_draw_calls = []
    if special_function:
        for item_ea in idautils.FuncItems(special_function.start_ea):
            if direct_call_target(item_ea) == 0x0058CFC0:
                numeral_draw_calls.append(item_ea)
    if numeral_draw_calls != [0x0044EF83]:
        failures.append(
            "special renderer numeral draws expected=[0x0044EF83] actual=%s"
            % [hex_ea(ea) for ea in numeral_draw_calls]
        )

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "clean_reopen_verified": len(failures) == 0,
        "failures": failures,
        "semantic_checks": {
            "ceil_import_name": ceil_name,
            "special_numeral_draw_calls": [hex_ea(ea) for ea in numeral_draw_calls],
            "dispatcher_call_targets_verified": len(expected_calls),
        },
        "functions": functions,
        "instructions": instructions,
        "data": data,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    if failures:
        raise RuntimeError("Clean-reopen verification failed: %s" % "; ".join(failures))
    print(
        "UNREALRED_GENERAL_HUD_AMMO_REOPEN functions=%d instructions=%d data=%d sha256=%s"
        % (len(functions), len(instructions), len(data), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
