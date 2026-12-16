"""Export hash-locked RF in-game HUD visibility and damage-direction evidence."""

import hashlib
import json
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "general_player_hud_render": 0x0044A9E0,
    "status_bitmap_init": 0x0044D7E0,
    "directional_damage_render": 0x0044D9A0,
    "health_suit_vehicle_status_render": 0x0044DAC0,
    "directional_damage_state_update": 0x0044DFD0,
    "ordinary_reticle_render": 0x0044E150,
    "player_state_snapshot": 0x004E4C70,
    "player_state_restore": 0x004E5200,
}

HUD_OFFSETS = {
    0x0F3B: "master_hud_enabled",
    0x0F3C: "weapon_status_enabled",
    0x0F3D: "player_status_enabled",
    0x0F3E: "persona_messages_enabled",
    0x0F3F: "reticle_enabled",
}

DAMAGE_ALPHA_OFFSETS = {
    0x11E0: "front_damage_alpha",
    0x11E4: "left_damage_alpha",
    0x11E8: "back_damage_alpha",
    0x11EC: "right_damage_alpha",
}

DAMAGE_EVENT_BITS = {
    0x00002000: "front_damage_event",
    0x00004000: "left_damage_event",
    0x00008000: "back_damage_event",
    0x00010000: "right_damage_event",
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
        "function_start": hex_ea(function.start_ea) if function else "",
        "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
        "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
    }


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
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
        "callers": [instruction_record(xref.frm) for xref in idautils.XrefsTo(ea, 0)],
    }


def scan_displacements(offsets):
    records = {label: [] for label in offsets.values()}
    needles = {
        offset: re.compile(r"(?:\+|\b)0*%Xh(?:\]|\b)" % offset, re.IGNORECASE)
        for offset in offsets
    }
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            text = ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or "")
            for offset, pattern in needles.items():
                if pattern.search(text):
                    records[offsets[offset]].append(instruction_record(ea))
    return records


def scan_damage_event_writers():
    records = {label: [] for label in DAMAGE_EVENT_BITS.values()}
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            mnemonic = (idc.print_insn_mnem(ea) or "").lower()
            if mnemonic not in ("or", "bts"):
                continue
            text = ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or "")
            for mask, label in DAMAGE_EVENT_BITS.items():
                hex_token = "%Xh" % mask
                decimal_token = str(mask)
                if re.search(r"\b(?:0*%s|%s)\b" % (hex_token, decimal_token), text, re.IGNORECASE):
                    records[label].append(instruction_record(ea))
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
        "hud_visibility_references": scan_displacements(HUD_OFFSETS),
        "damage_alpha_references": scan_displacements(DAMAGE_ALPHA_OFFSETS),
        "damage_event_direct_writers": scan_damage_event_writers(),
        "verified_layout": {
            "hud_visibility_offsets": {
                label: hex(offset) for offset, label in HUD_OFFSETS.items()
            },
            "damage_alpha_offsets": {
                label: hex(offset) for offset, label in DAMAGE_ALPHA_OFFSETS.items()
            },
            "damage_event_bits": {
                label: hex(mask) for mask, label in DAMAGE_EVENT_BITS.items()
            },
            "damage_alpha_decay_seconds": 1.0,
            "visibility_snapshot_bit_base": "0x40",
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_INGAME_HUD targets=%d visibility_refs=%d damage_writers=%d sha256=%s"
        % (
            len(report["targets"]),
            sum(len(value) for value in report["hud_visibility_references"].values()),
            sum(len(value) for value in report["damage_event_direct_writers"].values()),
            input_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
