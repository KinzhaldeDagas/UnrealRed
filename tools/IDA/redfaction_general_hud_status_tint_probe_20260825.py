"""Read-only RF probe for HUD color state and on-foot status formatting."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_name
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TARGETS = {
    "integer_max": 0x0044E090,
    "ammo_clip_render": 0x0044E4E0,
    "ammo_special_render": 0x0044E970,
    "ammo_noclip_render": 0x0044EFB0,
    "player_status_render": 0x0044DAC0,
    "render_color_set_rgba": 0x00571E50,
    "render_color_set_packed_rgba": 0x00571ED0,
    "render_color_set_alpha": 0x00571F00,
    "bitmap_draw_unscaled_clipped": 0x005721E0,
}
GLOBALS = {
    "current_render_red": 0x0187CCE4,
    "current_render_green": 0x0187CCE5,
    "current_render_blue": 0x0187CCE6,
    "current_render_alpha": 0x0187CCE7,
    "hud_mid_color": 0x006EE6B4,
    "hud_full_color": 0x006EE6C0,
    "hud_default_color": 0x006EE6C4,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:120000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
    callees = []
    for item_ea in idautils.FuncItems(ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target = ida_funcs.get_func(target_ea)
            if target:
                callees.append({
                    "reference": hex_ea(item_ea),
                    "function_start": hex_ea(target.start_ea),
                    "function_name": ida_funcs.get_func_name(target.start_ea),
                })
    return {
        "address": hex_ea(ea),
        "function_name": ida_funcs.get_func_name(ea),
        "function_comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(ea),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            }
            for item_ea in idautils.FuncItems(ea)
            if ida_bytes.is_code(ida_bytes.get_flags(item_ea))
        ],
        "callees": callees,
    }


def global_record(ea):
    references = []
    for reference in idautils.XrefsTo(ea, 0):
        function = ida_funcs.get_func(reference.frm)
        references.append({
            "reference": hex_ea(reference.frm),
            "instruction": idc.generate_disasm_line(reference.frm, 0) or "",
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
        })
    return {
        "address": hex_ea(ea),
        "name": ida_name.get_name(ea),
        "comment": ida_bytes.get_cmt(ea, True) or "",
        "byte_value": ida_bytes.get_byte(ea),
        "references": references,
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
        "globals": {label: global_record(ea) for label, ea in GLOBALS.items()},
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GENERAL_HUD_STATUS_TINT_PROBE functions=%d globals=%d sha256=%s"
        % (len(TARGETS), len(GLOBALS), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
