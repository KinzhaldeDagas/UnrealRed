"""Hash-locked RF full-score and multiplayer notification probe."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

FIXED_TARGETS = {
    "multiplayer_full_scoreboard_render": 0x00492250,
    "multiplayer_notification_feed_render": 0x0049D7C0,
}

DATA_SITES = {
    "full_score_active": 0x00757658,
    "full_score_player_list": 0x00758448,
    "notification_rendered_rows": 0x0077FE28,
    "notification_fade_timer": 0x0077FE60,
    "notification_rows": 0x0077FE70,
    "notification_hold_timer": 0x0077FF10,
    "full_score_deathmatch_title": 0x0088E370,
    "full_score_ctf_title": 0x0088E374,
    "full_score_team_deathmatch_title": 0x0088E378,
    "full_score_player_header": 0x0088DEC4,
    "full_score_frags_header": 0x0088DEC8,
    "full_score_ping_header": 0x0088DECC,
    "full_score_caps_header": 0x0088DEDC,
}

DATA_RANGES = {
    "notification_fade_timer": (0x0077FE60, 0x0077FE70),
    "notification_rows": (0x0077FE70, 0x0077FF10),
    "notification_hold_timer": (0x0077FF10, 0x0077FF20),
}

STRINGS = {
    "deathmatch_title": "DEATHMATCH",
    "ctf_title": "CAPTURE THE FLAG",
    "team_deathmatch_title": "TEAM DEATHMATCH",
    "player_header": "Player",
    "frags_header": "Frags",
    "caps_header": "Caps",
    "ping_header": "Ping",
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result) if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def code_reference_record(reference):
    function = ida_funcs.get_func(reference)
    return {
        "reference": hex_ea(reference),
        "function_start": hex_ea(function.start_ea) if function else "",
        "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
        "instruction": idc.generate_disasm_line(reference, 0) or "",
    }


def data_references(ea):
    return [code_reference_record(reference) for reference in idautils.DataRefsTo(ea)]


def range_references(start_ea, end_ea):
    records = {}
    for ea in range(start_ea, end_ea):
        for reference in idautils.DataRefsTo(ea):
            key = (reference, ea)
            if key not in records:
                record = code_reference_record(reference)
                record["target"] = hex_ea(ea)
                records[key] = record
    return sorted(records.values(), key=lambda entry: (entry["reference"], entry["target"]))


def exact_string_references():
    by_value = {}
    for label, value in STRINGS.items():
        by_value.setdefault(value.lower(), []).append(label)
    result = {label: [] for label in STRINGS}
    for ida_string in idautils.Strings():
        value = str(ida_string)
        labels = by_value.get(value.lower(), [])
        for label in labels:
            for reference in idautils.DataRefsTo(ida_string.ea):
                record = code_reference_record(reference)
                record["string_address"] = hex_ea(ida_string.ea)
                record["value"] = value
                result[label].append(record)
    return result


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return None
    start_ea = function.start_ea
    instructions = []
    for item_ea in idautils.FuncItems(start_ea):
        if ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
            instructions.append({
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            })
    return {
        "address": hex_ea(start_ea),
        "name": ida_funcs.get_func_name(start_ea),
        "pseudocode": decompile(start_ea),
        "instructions": instructions,
        "callers": [hex_ea(reference) for reference in idautils.CodeRefsTo(start_ea, False)],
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

    strings = exact_string_references()
    ranges = {
        label: range_references(start_ea, end_ea)
        for label, (start_ea, end_ea) in DATA_RANGES.items()
    }
    function_addresses = set(FIXED_TARGETS.values())
    for references in ranges.values():
        for reference in references:
            if reference["function_start"]:
                function_addresses.add(int(reference["function_start"], 16))
    for references in strings.values():
        for reference in references:
            if reference["function_start"]:
                function_addresses.add(int(reference["function_start"], 16))

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "fixed_targets": {
            label: hex_ea(ea)
            for label, ea in FIXED_TARGETS.items()
        },
        "data": {
            label: {
                "address": hex_ea(ea),
                "current_name": idc.get_name(ea),
                "references": data_references(ea),
            }
            for label, ea in DATA_SITES.items()
        },
        "ranges": ranges,
        "strings": strings,
        "functions": {
            hex_ea(ea): function_record(ea)
            for ea in sorted(function_addresses)
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_SCORE_FEED_PROBE functions=%d range_refs=%d strings=%d sha256=%s" % (
        len(function_addresses),
        sum(len(references) for references in ranges.values()),
        len(STRINGS),
        input_sha256,
    ))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
