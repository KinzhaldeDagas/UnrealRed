"""Hash-locked RF pause, screen-tint, and countdown HUD probe."""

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
    "screen_tint_script_message_dispatch": 0x0041AB70,
    "screen_tint_render": 0x0041CC30,
    "screen_tint_set": 0x0041CD00,
    "character_apply_damage": 0x00421BA0,
    "gameplay_camera_hud_dispatch": 0x00442BC0,
    "countdown_font_initialize": 0x00448110,
    "pause_gate_query": 0x00448C10,
    "pause_overlay_state_update": 0x00448C20,
    "pause_overlay_render": 0x00448CB0,
    "pause_overlay_initialize": 0x00449B00,
    "ordinary_hud_compose": 0x0044A9E0,
    "countdown_render": 0x0044AC10,
    "ui_presentation_initialize": 0x00458860,
    "screen_tint_damage_producer": 0x004A5BB0,
    "screen_tint_player_producer": 0x004E27A0,
    "mission_event_generic_activate": 0x004FB980,
    "screen_tint_pickup_producer": 0x0050B0D0,
}

DATA_SITES = {
    "frame_delta_seconds": 0x00663EC8,
    "pause_overlay_initialized": 0x006EDD3C,
    "pause_overlay_root": 0x006EDD68,
    "pause_text_x": 0x006EDD74,
    "pause_text_y": 0x006EDD78,
    "pause_text_width": 0x006EDD7C,
    "pause_text_height": 0x006EDD80,
    "countdown_x": 0x006EE048,
    "countdown_y": 0x006EE04C,
    "countdown_color": 0x006EE6A0,
    "pause_font": 0x006F29A4,
    "countdown_remaining_seconds": 0x006FC430,
    "countdown_font": 0x0088E438,
}

DATA_RANGES = {
    "countdown_remaining_seconds": (0x006FC430, 0x006FC434),
    "countdown_color": (0x006EE6A0, 0x006EE6A4),
}

STRINGS = {
    "pause_label": "PAUSED",
    "countdown_format": "%02d:%04.1f",
}

PLAYER_OFFSETS = {
    "screen_tint_rgb": (0x10D0, "10D0h"),
    "screen_tint_alpha": (0x10D4, "10D4h"),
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
    for target_ea in range(start_ea, end_ea):
        for reference in idautils.DataRefsTo(target_ea):
            key = (reference, target_ea)
            if key not in records:
                record = code_reference_record(reference)
                record["target"] = hex_ea(target_ea)
                records[key] = record
    return sorted(records.values(), key=lambda entry: (entry["reference"], entry["target"]))


def exact_string_references():
    by_value = {}
    for label, value in STRINGS.items():
        by_value.setdefault(value.lower(), []).append(label)
    result = {label: [] for label in STRINGS}
    for ida_string in idautils.Strings():
        value = str(ida_string)
        for label in by_value.get(value.lower(), []):
            for reference in idautils.DataRefsTo(ida_string.ea):
                record = code_reference_record(reference)
                record["string_address"] = hex_ea(ida_string.ea)
                record["value"] = value
                result[label].append(record)
    return result


def player_offset_references():
    result = {label: [] for label in PLAYER_OFFSETS}
    for function_ea in idautils.Functions():
        for item_ea in idautils.FuncItems(function_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
                continue
            instruction = idc.generate_disasm_line(item_ea, 0) or ""
            for label, (_, token) in PLAYER_OFFSETS.items():
                if token.lower() in instruction.lower():
                    result[label].append(code_reference_record(item_ea))
    return result


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return None
    start_ea = function.start_ea
    instructions = []
    calls = []
    for item_ea in idautils.FuncItems(start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
            continue
        instructions.append({
            "address": hex_ea(item_ea),
            "text": idc.generate_disasm_line(item_ea, 0) or "",
        })
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target_function = ida_funcs.get_func(target_ea)
            if target_function and target_function.start_ea == target_ea:
                calls.append({
                    "site": hex_ea(item_ea),
                    "target": hex_ea(target_ea),
                    "name": ida_funcs.get_func_name(target_ea),
                })
    return {
        "address": hex_ea(start_ea),
        "name": ida_funcs.get_func_name(start_ea),
        "pseudocode": decompile(start_ea),
        "instructions": instructions,
        "callers": [code_reference_record(reference) for reference in idautils.CodeRefsTo(start_ea, False)],
        "calls": calls,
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
    offsets = player_offset_references()
    function_addresses = set(FIXED_TARGETS.values())
    for collection in list(ranges.values()) + list(strings.values()) + list(offsets.values()):
        for reference in collection:
            if reference["function_start"]:
                function_addresses.add(int(reference["function_start"], 16))

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "fixed_targets": {label: hex_ea(ea) for label, ea in FIXED_TARGETS.items()},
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
        "player_offsets": offsets,
        "functions": {
            hex_ea(ea): function_record(ea)
            for ea in sorted(function_addresses)
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_LATE_HUD_PROBE functions=%d range_refs=%d offset_refs=%d sha256=%s" % (
        len(function_addresses),
        sum(len(references) for references in ranges.values()),
        sum(len(references) for references in offsets.values()),
        input_sha256,
    ))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
