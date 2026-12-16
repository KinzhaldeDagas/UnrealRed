"""Read-only RF probe for gameplay-HUD ammo dispatch and special formatting."""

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
    "special_ammo_display_value": 0x00419540,
    "special_ammo_display_value_core": 0x00419560,
    "ammo_icon_resolve": 0x0044E930,
    "ammo_clip_render": 0x0044E4E0,
    "ammo_special_render": 0x0044E970,
    "ammo_noclip_render": 0x0044EFB0,
    "ammo_dispatch": 0x0044F220,
    "weapon_has_positive_clip_size": 0x00510240,
}
GLOBALS = {
    "riot_stick_weapon_id": 0x00911C94,
    "second_special_weapon_id": 0x00911CAC,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:100000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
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
        "callers": [
            {
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(ida_funcs.get_func(reference_ea).start_ea),
                "function_name": ida_funcs.get_func_name(
                    ida_funcs.get_func(reference_ea).start_ea),
            }
            for reference_ea in idautils.CodeRefsTo(ea, False)
            if ida_funcs.get_func(reference_ea)
        ],
    }


def global_record(ea):
    references = []
    containing_functions = {}
    for reference_ea in idautils.XrefsTo(ea, 0):
        function = ida_funcs.get_func(reference_ea.frm)
        record = {
            "reference": hex_ea(reference_ea.frm),
            "type": int(reference_ea.type),
            "disassembly": idc.generate_disasm_line(reference_ea.frm, 0) or "",
        }
        if function:
            record["function_start"] = hex_ea(function.start_ea)
            record["function_name"] = ida_funcs.get_func_name(function.start_ea)
            if function.start_ea not in containing_functions:
                containing_functions[function.start_ea] = {
                    "address": hex_ea(function.start_ea),
                    "function_name": ida_funcs.get_func_name(function.start_ea),
                    "pseudocode": decompile(function.start_ea),
                }
        references.append(record)
    return {
        "address": hex_ea(ea),
        "name": ida_name.get_name(ea),
        "comment": ida_bytes.get_cmt(ea, True) or "",
        "references": references,
        "containing_functions": list(containing_functions.values()),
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
        "UNREALRED_GENERAL_HUD_AMMO_PROBE functions=%d globals=%d sha256=%s"
        % (len(TARGETS), len(GLOBALS), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
