"""Persist hash-locked RF HUD color-state and health-format evidence."""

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
MARKER = "UNREALRED VERIFIED [hud-status-tint-general]"

FUNCTIONS = {
    0x0044E090: (
        "rf_int_max",
        "Returns the greater of its two signed integer arguments. On-foot and supported vehicle HUD health formatting call it with a minimum value of one.",
    ),
    0x0044E4E0: (
        "rf_hud_ammo_clip_render",
        "Ordinary positive-clip renderer. It selects white RGB, truncates visibility-scaled alpha, and lets the bar and red/green signal inherit that white state before resetting the icon to white with 255-based alpha.",
    ),
    0x0044E970: (
        "rf_hud_ammo_special_power_render",
        "Special power-ammo renderer. Its bar and red/green signal inherit the packed default HUD color; only the ammo icon resets the current color to white.",
    ),
    0x0044EFB0: (
        "rf_hud_ammo_noclip_render",
        "No-positive-clip renderer. Its bar and red/green signal inherit the packed default HUD color; only the ammo icon resets the current color to white.",
    ),
    0x0044DAC0: (
        "rf_hud_player_status_render",
        "Renders vehicle or on-foot status. On-foot numeric health is trunc(life) passed through signed max with one before formatting; armor remains direct truncation.",
    ),
    0x00571E50: (
        "rf_render_color_set_rgba8",
        "Sets all four current render-color bytes R, G, B, and A when any channel differs, then invalidates the active backend state when required.",
    ),
    0x00571ED0: (
        "rf_render_color_set_packed_rgba8",
        "Reads four consecutive bytes from a packed RGBA value and forwards them to rf_render_color_set_rgba8 in R, G, B, A order.",
    ),
    0x00571F00: (
        "rf_render_color_set_alpha8",
        "Reuses the current render R, G, and B bytes while replacing only alpha through rf_render_color_set_rgba8.",
    ),
    0x005721E0: (
        "rf_bitmap_draw_unscaled_clipped",
        "Queries bitmap dimensions, clips an unscaled draw against the active integer clip rectangle, and submits the visible rectangle with the current render color state.",
    ),
}

INSTRUCTIONS = {
    0x0044DDDC: "Load on-foot life before truncating it to the numeric HUD integer.",
    0x0044DDD7: "Supply signed minimum value one for the on-foot health numeral.",
    0x0044DDE5: "Clamp truncated on-foot health upward through rf_int_max before formatting.",
    0x0044E548: "Set ordinary clip assembly color to R=255, G=255, B=255 with initial alpha 120.",
    0x0044E5A6: "Convert default-color alpha multiplied by weapon visibility with the truncating runtime helper.",
    0x0044E5AC: "Replace only alpha after white RGB was selected, preserving white for the ordinary clip assembly.",
    0x0044E5D2: "Draw the ordinary ammo bar with inherited white RGB and visibility-scaled alpha.",
    0x0044E608: "Draw the loaded-positive signal without changing the ordinary bar's inherited white color.",
    0x0044E62F: "Draw the loaded-empty signal without changing the ordinary bar's inherited white color.",
    0x0044E65E: "Reset the ordinary ammo icon to white with alpha based directly on 255 times visibility.",
    0x0044EA25: "Load the packed default HUD RGBA before the special power bar and signal.",
    0x0044EA77: "Truncate default-color alpha multiplied by weapon visibility for the ordinary special-ammo path.",
    0x0044EA7D: "Replace only alpha while preserving default HUD RGB for the power bar and signal.",
    0x0044EAA3: "Draw the special power bar with inherited default HUD color.",
    0x0044EAD9: "Draw the loaded-positive special signal without changing inherited default HUD color.",
    0x0044EB01: "Draw the loaded-empty special signal without changing inherited default HUD color.",
    0x0044EB30: "Reset the special ammo icon to white with alpha based directly on 255 times visibility.",
    0x0044F024: "Load the packed default HUD RGBA before the no-clip bar and signal.",
    0x0044F03F: "Truncate default-color alpha multiplied by weapon visibility for no-clip status.",
    0x0044F045: "Replace only alpha while preserving default HUD RGB for the no-clip bar and signal.",
    0x0044F067: "Draw the no-clip bar with inherited default HUD color.",
    0x0044F090: "Draw the reserve-positive no-clip signal without changing inherited default HUD color.",
    0x0044F0B5: "Draw the reserve-empty no-clip signal without changing inherited default HUD color.",
    0x0044F0E4: "Reset the no-clip ammo icon to white with alpha based directly on 255 times visibility.",
    0x00571E89: "Store the current render red byte.",
    0x00571E92: "Store the current render green byte.",
    0x00571E9B: "Store the current render blue byte.",
    0x00571EA3: "Store the current render alpha byte.",
    0x00571EF2: "Forward packed R, G, B, and A bytes to the full RGBA setter.",
    0x00571F07: "Reload current blue while constructing an alpha-only color update.",
    0x00571F0F: "Reload current green while constructing an alpha-only color update.",
    0x00571F17: "Reload current red while constructing an alpha-only color update.",
    0x00571F1F: "Forward preserved RGB plus the replacement alpha to the full RGBA setter.",
}

DATA = {
    0x006EE6B4: ("rf_hud_color_mid_rgba", "Packed RGBA loaded from hud.tbl $HUD mid color."),
    0x006EE6C0: ("rf_hud_color_full_rgba", "Packed RGBA loaded from hud.tbl $HUD full color."),
    0x006EE6C4: ("rf_hud_color_default_rgba", "Packed RGBA loaded from hud.tbl $HUD default color."),
    0x0187CCE4: ("rf_render_current_red", "Current 8-bit render red channel."),
    0x0187CCE5: ("rf_render_current_green", "Current 8-bit render green channel."),
    0x0187CCE6: ("rf_render_current_blue", "Current 8-bit render blue channel."),
    0x0187CCE7: ("rf_render_current_alpha", "Current 8-bit render alpha channel."),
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
        if ida_bytes.get_bytes(ea, 1) is None:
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
            "ordinary_clip_bar_signal_rgb": [255, 255, 255],
            "power_and_noclip_bar_signal_color": "hud_default_rgba",
            "ammo_icon_rgb": [255, 255, 255],
            "visibility_alpha_conversion": "truncate",
            "living_health_display_formula": "max(trunc(life), 1)",
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GENERAL_HUD_STATUS_TINT_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
