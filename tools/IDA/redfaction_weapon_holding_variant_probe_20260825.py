"""Hash-locked RF first-person weapon placement and split-screen probe."""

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
import ida_segment
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "render_local_player_view": 0x00442BC0,
    "splitscreen_match_initialize": 0x004AE300,
    "splitscreen_player_entity_create": 0x004AEDD0,
    "player_viewport_mode_set": 0x004E1B00,
    "fpgun_process": 0x004E7A10,
    "fpgun_render": 0x004E8A70,
    "weapon_record_parse": 0x00508990,
}

DATA_TARGETS = {
    "splitscreen_runtime_active": 0x007B25D0,
    "splitscreen_player_count": 0x00662C6C,
    "weapon_records": 0x00912000,
    "weapon_first_person_offset": 0x0091204C,
    "weapon_first_person_offset_ss": 0x00912058,
    "weapon_first_person_fov": 0x00912074,
    "weapon_splitscreen_fov": 0x00912078,
}

STRING_NEEDLES = (
    "$1st Person Mesh:",
    "$1st person FOV:",
    "$Splitscreen FOV:",
    "$1st Person offset:",
    "$1st Person offset SS:",
    "multi_splitscreen.cpp",
)


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    return [
        {
            "address": hex_ea(ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        }
        for ea in idautils.FuncItems(function.start_ea)
        if ida_bytes.is_code(ida_bytes.get_flags(ea))
    ]


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {
            "start": hex_ea(ea),
            "end": hex_ea(ea + 0x80),
            "name": ida_name.get_name(ea) or "",
            "comment": "",
            "pseudocode": "",
            "disassembly": [
                {
                    "address": hex_ea(item),
                    "text": ida_lines.tag_remove(idc.generate_disasm_line(item, 0) or ""),
                }
                for item in idautils.Heads(ea, ea + 0x80)
                if ida_bytes.is_code(ida_bytes.get_flags(item))
            ],
            "exact_function": False,
        }
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(function.start_ea),
        "disassembly": disassembly(function),
        "exact_function": function.start_ea == ea,
    }


def data_references(ea):
    records = []
    for reference in sorted(set(idautils.DataRefsTo(ea))):
        function = ida_funcs.get_func(reference)
        records.append({
            "reference": hex_ea(reference),
            "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference, 0) or ""),
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "pseudocode": decompile(function.start_ea) if function else "",
        })
    return records


def matching_strings():
    records = []
    for string in idautils.Strings():
        value = str(string)
        if not any(needle.lower() in value.lower() for needle in STRING_NEEDLES):
            continue
        references = []
        for reference in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference)
            references.append({
                "reference": hex_ea(reference),
                "function_start": hex_ea(function.start_ea) if function else "",
                "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            })
        records.append({
            "address": hex_ea(string.ea),
            "value": value,
            "references": references,
        })
    return records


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
                "segment": ida_segment.get_segm_name(ida_segment.getseg(ea)),
                "references": data_references(ea),
            }
            for label, ea in DATA_TARGETS.items()
        },
        "strings": matching_strings(),
        "verified_layout": {
            "weapon_record_bytes": 1360,
            "first_person_mesh_offset": "0x40",
            "first_person_offset": "0x4C",
            "first_person_offset_ss": "0x58",
            "first_person_fov": "0x74",
            "splitscreen_fov": "0x78",
            "player_split_view_selector_offset": "0xDC",
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_HOLD_VARIANTS targets=%d strings=%d sha256=%s"
        % (len(report["targets"]), len(report["strings"]), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
