"""Hash-locked RF multiplayer HUD decode probe for the canonical RF.i64."""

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

TARGETS = {
    "multiplayer_full_scoreboard_gate": 0x00492230,
    "multiplayer_hud_dispatch": 0x0048FD40,
    "multiplayer_status_compose": 0x0049D0B0,
    "multiplayer_time_left_split": 0x0049D180,
    "multiplayer_time_left_render": 0x0049D460,
    "multiplayer_notification_feed_render": 0x0049D7C0,
    "multiplayer_team_ctf_status_render": 0x0049DCC0,
    "multiplayer_compact_scoreboard_render": 0x0049E850,
    "multiplayer_full_scoreboard_render": 0x00492250,
    "multiplayer_powerup_icons_render": 0x004ACE70,
}

DATA = {
    "time_left_alpha": 0x0077FE3C,
    "time_left_hours": 0x0077FE40,
    "time_left_minutes": 0x0077FE44,
    "time_left_seconds": 0x0077FE48,
    "time_left_visible": 0x0077FE4C,
    "powerup_invulnerability_bitmap": 0x007B253C,
    "powerup_nano_bitmap": 0x007B2540,
    "powerup_damage_bitmap": 0x007B2544,
    "full_score_logo_bitmap": 0x00757BC0,
    "full_score_red_flag_bitmap": 0x00757BAC,
    "full_score_red_microflag_bitmap": 0x00757BB4,
    "full_score_blue_microflag_bitmap": 0x00757BB8,
    "full_score_blue_flag_bitmap": 0x00757BBC,
}

STRINGS = {
    "time_left_format": "Time Left: %2.2d:%2.2d:%2.2d",
    "compact_name_header": "Name",
    "compact_team_header": "Team",
    "compact_score_header": "Score",
    "red_team_total": "Red Team: ",
    "blue_team_total": "Blue Team: ",
    "flag_at_base": "at base",
    "flag_missing": "missing",
    "server_loading": "Server is loading new level...",
    "powerup_damage": "hud_pow_damage.tga",
    "powerup_invulnerability": "hud_pow_invuln.tga",
    "powerup_nano": "hud_pow_nano.tga",
    "score_logo": "score_rflogo.tga",
    "red_flag": "hud_flag_red.tga",
    "blue_flag": "hud_flag_blue.tga",
    "red_microflag": "hud_microflag_red.tga",
    "blue_microflag": "hud_microflag_blue.tga",
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result) if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
    disassembly = []
    for item_ea in idautils.FuncItems(ea):
        if ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
            disassembly.append({
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            })
    digest_source = "\n".join(
        "%s %s" % (entry["address"], entry["text"])
        for entry in disassembly)
    return {
        "address": hex_ea(ea),
        "name": ida_funcs.get_func_name(ea),
        "instruction_count": len(disassembly),
        "disassembly_sha256": hashlib.sha256(
            digest_source.encode("utf-8")).hexdigest(),
        "pseudocode": decompile(ea),
        "disassembly": disassembly,
        "callers": [
            hex_ea(reference)
            for reference in idautils.CodeRefsTo(ea, False)
        ],
    }


def exact_string_references():
    by_value = {value.lower(): label for label, value in STRINGS.items()}
    result = {label: [] for label in STRINGS}
    for ida_string in idautils.Strings():
        value = str(ida_string)
        label = by_value.get(value.lower())
        if not label:
            continue
        for reference in idautils.DataRefsTo(ida_string.ea):
            function = ida_funcs.get_func(reference)
            result[label].append({
                "value": value,
                "string_address": hex_ea(ida_string.ea),
                "reference": hex_ea(reference),
                "function_start": hex_ea(function.start_ea) if function else "",
                "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "instruction": idc.generate_disasm_line(reference, 0) or "",
            })
    return result


def data_record(ea):
    references = []
    for reference in idautils.DataRefsTo(ea):
        function = ida_funcs.get_func(reference)
        references.append({
            "reference": hex_ea(reference),
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "instruction": idc.generate_disasm_line(reference, 0) or "",
        })
    return {
        "address": hex_ea(ea),
        "current_name": idc.get_name(ea),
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
        "targets": {
            label: function_record(ea)
            for label, ea in TARGETS.items()
        },
        "data": {
            label: data_record(ea)
            for label, ea in DATA.items()
        },
        "string_references": exact_string_references(),
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_MULTIPLAYER_HUD_PROBE targets=%d data=%d strings=%d sha256=%s" % (
        len(TARGETS),
        len(DATA),
        len(STRINGS),
        input_sha256,
    ))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
