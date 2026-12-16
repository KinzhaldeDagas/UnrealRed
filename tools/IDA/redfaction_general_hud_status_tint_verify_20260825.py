"""Clean-reopen verification for RF HUD color-state and health evidence."""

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
MARKER = "UNREALRED VERIFIED [hud-status-tint-general]"
FUNCTION_NAMES = {
    0x0044E090: "rf_int_max",
    0x0044E4E0: "rf_hud_ammo_clip_render",
    0x0044E970: "rf_hud_ammo_special_power_render",
    0x0044EFB0: "rf_hud_ammo_noclip_render",
    0x0044DAC0: "rf_hud_player_status_render",
    0x00571E50: "rf_render_color_set_rgba8",
    0x00571ED0: "rf_render_color_set_packed_rgba8",
    0x00571F00: "rf_render_color_set_alpha8",
    0x005721E0: "rf_bitmap_draw_unscaled_clipped",
}
INSTRUCTION_ADDRESSES = [
    0x0044DDDC, 0x0044DDD7, 0x0044DDE5,
    0x0044E548, 0x0044E5A6, 0x0044E5AC, 0x0044E5D2, 0x0044E608,
    0x0044E62F, 0x0044E65E,
    0x0044EA25, 0x0044EA77, 0x0044EA7D, 0x0044EAA3, 0x0044EAD9,
    0x0044EB01, 0x0044EB30,
    0x0044F024, 0x0044F03F, 0x0044F045, 0x0044F067, 0x0044F090,
    0x0044F0B5, 0x0044F0E4,
    0x00571E89, 0x00571E92, 0x00571E9B, 0x00571EA3, 0x00571EF2,
    0x00571F07, 0x00571F0F, 0x00571F17, 0x00571F1F,
]
DATA_NAMES = {
    0x006EE6B4: "rf_hud_color_mid_rgba",
    0x006EE6C0: "rf_hud_color_full_rgba",
    0x006EE6C4: "rf_hud_color_default_rgba",
    0x0187CCE4: "rf_render_current_red",
    0x0187CCE5: "rf_render_current_green",
    0x0187CCE6: "rf_render_current_blue",
    0x0187CCE7: "rf_render_current_alpha",
}


def hex_ea(ea):
    return "0x%08X" % ea


def direct_call_target(ea):
    targets = list(idautils.CodeRefsFrom(ea, False))
    return targets[0] if len(targets) == 1 else None


def color_setter_calls(start_ea, end_ea):
    setters = {0x00571E50, 0x00571ED0, 0x00571F00}
    calls = []
    ea = start_ea
    while ea < end_ea and ea != idc.BADADDR:
        target = direct_call_target(ea)
        if target in setters:
            calls.append(ea)
        ea = idc.next_head(ea, end_ea)
    return calls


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
        0x0044DDE5: 0x0044E090,
        0x0044E548: 0x00571E50,
        0x0044E5AC: 0x00571F00,
        0x0044E5D2: 0x005721E0,
        0x0044EA25: 0x00571ED0,
        0x0044EA7D: 0x00571F00,
        0x0044EAA3: 0x005721E0,
        0x0044F024: 0x00571ED0,
        0x0044F045: 0x00571F00,
        0x0044F067: 0x005721E0,
        0x00571EF2: 0x00571E50,
        0x00571F1F: 0x00571E50,
    }
    for call_ea, expected_target in expected_calls.items():
        actual_target = direct_call_target(call_ea)
        if actual_target != expected_target:
            failures.append(
                "call target %s expected=%s actual=%s"
                % (hex_ea(call_ea), hex_ea(expected_target), hex_ea(actual_target or 0))
            )

    expected_immediates = {
        0x0044DDD7: 1,
        0x0044E537: 120,
        0x0044E539: 255,
        0x0044E53E: 255,
        0x0044E543: 255,
    }
    for ea, expected_value in expected_immediates.items():
        actual_value = idc.get_operand_value(ea, 0)
        if actual_value != expected_value:
            failures.append(
                "immediate %s expected=%d actual=%d" % (hex_ea(ea), expected_value, actual_value)
            )

    inherited_ranges = {
        "ordinary_bar_to_signal": (0x0044E5D7, 0x0044E637),
        "special_bar_to_signal": (0x0044EAA8, 0x0044EB09),
        "noclip_bar_to_signal": (0x0044F06C, 0x0044F0BD),
    }
    inherited_calls = {}
    for label, (start_ea, end_ea) in inherited_ranges.items():
        calls = color_setter_calls(start_ea, end_ea)
        inherited_calls[label] = [hex_ea(ea) for ea in calls]
        if calls:
            failures.append("unexpected color setter in %s: %s" % (label, inherited_calls[label]))

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "clean_reopen_verified": len(failures) == 0,
        "failures": failures,
        "semantic_checks": {
            "direct_call_targets_verified": len(expected_calls),
            "immediates_verified": len(expected_immediates),
            "inherited_color_ranges": inherited_calls,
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
        "UNREALRED_GENERAL_HUD_STATUS_TINT_REOPEN functions=%d instructions=%d data=%d sha256=%s"
        % (len(functions), len(instructions), len(data), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
