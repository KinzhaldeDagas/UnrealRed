"""Hash-locked RF timed weapon-selector presentation and input probe."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_name
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "weapon_selector_initialize": 0x004DBC30,
    "weapon_selector_draw": 0x004DC860,
    "player_cycle_weapon_next": 0x004DD780,
    "player_cycle_weapon_previous": 0x004DDD80,
    "player_dispatch_action_input": 0x004E1060,
    "weapon_table_parse_definition": 0x00508990,
}

DATA_TARGETS = {
    "selector_cancel_sound_event": 0x0087C100,
    "selector_open_sound_event": 0x0087C104,
    "selector_navigation_sound_event": 0x0087C108,
    "selector_current_cycle_slot": 0x0087C10C,
    "selector_confirm_sound_event": 0x0087C310,
    "selector_icon_cache": 0x0087C5B8,
    "selector_is_open": 0x0087C63D,
    "selector_deadline_event": 0x0087C64C,
    "weapon_records_display_name": 0x00912008,
    "weapon_records_selector_icon": 0x00912524,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def instruction_record(ea):
    function = ida_funcs.get_func(ea)
    return {
        "address": hex_ea(ea),
        "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        "function_start": hex_ea(function.start_ea) if function else "",
        "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
    }


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {
            "start": hex_ea(ea),
            "name": ida_name.get_name(ea) or "",
            "comment": "",
            "pseudocode": "",
            "disassembly": [],
            "xrefs": [],
            "exact_function": False,
        }
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            instruction_record(item)
            for item in idautils.FuncItems(function.start_ea)
            if ida_bytes.is_code(ida_bytes.get_flags(item))
        ],
        "xrefs": [instruction_record(xref.frm) for xref in idautils.XrefsTo(function.start_ea, 0)],
        "exact_function": function.start_ea == ea,
    }


def references_to_data(ea):
    return [instruction_record(reference) for reference in sorted(set(idautils.DataRefsTo(ea)))]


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
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
        "data": {
            label: {
                "address": hex_ea(ea),
                "name": ida_name.get_name(ea) or "",
                "references": references_to_data(ea),
            }
            for label, ea in DATA_TARGETS.items()
        },
        "verified_layout": {
            "selector_lifetime_milliseconds": 4000,
            "post_confirm_cancel_gate_milliseconds": 400,
            "weapon_record_bytes": 1360,
            "weapon_display_name_offset": "0x0",
            "weapon_category_offset": "0x520",
            "weapon_selector_icon_offset": "0x524",
            "selector_icon_width": 128,
            "selector_icon_height": 34,
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_SELECTOR targets=%d data=%d sha256=%s"
        % (len(report["targets"]), len(report["data"]), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
