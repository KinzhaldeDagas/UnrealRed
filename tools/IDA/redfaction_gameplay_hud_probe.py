import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import idautils
import idc


TARGETS = {
    "gameplay_camera_hud_dispatch": 0x00442BC0,
    "general_player_hud_render": 0x0044A9E0,
    "reticle_render": 0x0044E150,
    "multiplayer_hud_render": 0x0048FD40,
    "post_gameplay_hud_pass_41e270": 0x0041E270,
    "pause_overlay_gate_query": 0x00448C10,
    "pause_overlay_render": 0x00448CB0,
    "post_gameplay_hud_pass_4b5650": 0x004B5650,
    "post_gameplay_hud_pass_41cc30": 0x0041CC30,
    "hud_bitmap_load": 0x0044ACC0,
    "hud_layout_select": 0x0044A580,
    "hud_table_parse": 0x0044A610,
    "hud_layout_profile_parse": 0x0044A860,
    "ordinary_message_render": 0x0044B360,
    "world_target_brackets_render": 0x0044C320,
    "persona_message_render": 0x0044D160,
    "status_bitmap_init": 0x0044D7E0,
    "directional_damage_render": 0x0044D9A0,
    "health_suit_vehicle_status_render": 0x0044DAC0,
    "ammo_vehicle_weapon_status_render": 0x0044F220,
    "ammo_clip_weapon_render": 0x0044E4E0,
    "ammo_special_weapon_render": 0x0044E970,
    "ammo_noclip_weapon_render": 0x0044EFB0,
    "countdown_render": 0x0044AC10,
    "multiplayer_powerup_render": 0x004ACE70,
    "hud_system_init": 0x0044A8D0,
    "ammo_bitmap_init": 0x0044E0C0,
    "ordinary_message_init": 0x0044B230,
    "persona_message_state_update": 0x0044CEE0,
    "damage_state_reset": 0x0044D930,
    "damage_state_update": 0x0044DFD0,
    "hud_flags_snapshot": 0x004E4C70,
    "hud_flags_restore": 0x004E5200,
}


HUD_STATE_OFFSETS = {
    "master_hud_enabled": 3899,
    "weapon_status_enabled": 3900,
    "player_status_enabled": 3901,
    "persona_messages_enabled": 3902,
    "reticle_enabled": 3903,
    "full_screen_tint_rgb": 4304,
    "full_screen_tint_alpha": 4308,
    "damage_front_alpha": 4576,
    "damage_left_alpha": 4580,
    "damage_back_alpha": 4584,
    "damage_right_alpha": 4588,
}


STRING_LITERALS = {
    "hud_table": "hud.tbl",
    "hud_personas_table": "hud_personas.tbl",
    "health_frame": "health0_0.tga",
    "envirosuit_frame": "enviro0_0.tga",
    "ammo_bar": "ammo_bar_0.tga",
    "ammo_power_bar": "ammo_bar_power_0.tga",
    "ammo_signal_green": "ammo_signal_green_0.tga",
    "ammo_signal_red": "ammo_signal_red_0.tga",
    "ammo_icon_bullet": "bullet_icon_0.tga",
    "noclip_ammo_bar": "noclip_ammo_bar_0.tga",
    "damage_indicator": "damage_indicator.tga",
    "damage_indicator_vertical": "damage_indicator_v.tga",
    "vehicle_damage_indicator": "vdamage_indicator.tga",
    "vehicle_damage_indicator_vertical": "vdamage_indicator_v.tga",
    "message_log": "message_log.vbm",
    "paused": "paused.tga",
    "hud_flag_red": "hud_flag_red.vbm",
    "hud_flag_blue": "hud_flag_blue.vbm",
    "hud_weapon_on_sound": "hud_weap_on.wav",
    "hud_weapon_off_sound": "hud_weap_off.wav",
    "hud_weapon_scroll_sound": "hud_weap_scroll.wav",
    "hud_weapon_select_sound": "hud_weap_select.wav",
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea, include_callers=True):
    function = ida_funcs.get_func(ea)
    if not function:
        return {"address": hex_ea(ea), "function_start": "", "function_name": ""}
    start = function.start_ea
    callees = []
    seen_callees = set()
    for item_ea in idautils.FuncItems(start):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target = ida_funcs.get_func(target_ea)
            if not target or target.start_ea in seen_callees:
                continue
            seen_callees.add(target.start_ea)
            callees.append({
                "reference": hex_ea(item_ea),
                "function_start": hex_ea(target.start_ea),
                "function_name": ida_funcs.get_func_name(target.start_ea),
            })
    callers = []
    if include_callers:
        seen_callers = set()
        for reference_ea in idautils.CodeRefsTo(start, False):
            caller = ida_funcs.get_func(reference_ea)
            if not caller or caller.start_ea in seen_callers:
                continue
            seen_callers.add(caller.start_ea)
            callers.append({
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea),
                "function_name": ida_funcs.get_func_name(caller.start_ea),
            })
    return {
        "address": hex_ea(ea),
        "function_start": hex_ea(start),
        "function_name": ida_funcs.get_func_name(start),
        "pseudocode": decompile(start),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            }
            for item_ea in idautils.FuncItems(start)
            if ida_bytes.is_code(ida_bytes.get_flags(item_ea))
        ],
        "callers": callers,
        "callees": callees,
    }


def string_references():
    normalized = {label: value.lower() for label, value in STRING_LITERALS.items()}
    result = {label: [] for label in STRING_LITERALS}
    for string in idautils.Strings():
        value = str(string)
        labels = [label for label, literal in normalized.items() if value.lower() == literal]
        if not labels:
            continue
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            function_start = function.start_ea if function else idc.BADADDR
            entry = {
                "value": value,
                "string_address": hex_ea(string.ea),
                "reference": hex_ea(reference_ea),
                "instruction": idc.generate_disasm_line(reference_ea, 0) or "",
                "function_start": hex_ea(function_start) if function else "",
                "function_name": ida_funcs.get_func_name(function_start) if function else "",
                "pseudocode": decompile(function_start) if function else "",
            }
            for label in labels:
                result[label].append(entry)
    return result


def operand_references():
    result = {label: [] for label in HUD_STATE_OFFSETS}
    seen = {label: set() for label in HUD_STATE_OFFSETS}
    for segment_start in idautils.Segments():
        for ea in idautils.Heads(segment_start, idc.get_segm_end(segment_start)):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            values = set()
            for operand_index in range(8):
                if idc.get_operand_type(ea, operand_index) == 0:
                    break
                values.add(idc.get_operand_value(ea, operand_index))
            for label, offset in HUD_STATE_OFFSETS.items():
                if offset not in values:
                    continue
                function = ida_funcs.get_func(ea)
                function_start = function.start_ea if function else idc.BADADDR
                key = (ea, function_start)
                if key in seen[label]:
                    continue
                seen[label].add(key)
                result[label].append({
                    "reference": hex_ea(ea),
                    "instruction": idc.generate_disasm_line(ea, 0) or "",
                    "function_start": hex_ea(function_start) if function else "",
                    "function_name": ida_funcs.get_func_name(function_start) if function else "",
                })
    return result


def closure(root_ea, depth=2):
    records = {}
    frontier = [(root_ea, 0)]
    while frontier:
        ea, level = frontier.pop(0)
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea in records:
            continue
        start = function.start_ea
        record = function_record(start, include_callers=False)
        record["depth"] = level
        records[start] = record
        if level >= depth:
            continue
        for callee in record.get("callees", []):
            frontier.append((int(callee["function_start"], 16), level + 1))
    return [records[ea] for ea in sorted(records)]


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    targets = {label: function_record(ea) for label, ea in TARGETS.items()}
    references = string_references()
    roots = {TARGETS["general_player_hud_render"], TARGETS["multiplayer_hud_render"], TARGETS["pause_overlay_render"]}
    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": idc.get_input_file_path(),
        "targets": targets,
        "string_references": references,
        "hud_state_offsets": HUD_STATE_OFFSETS,
        "hud_state_offset_references": operand_references(),
        "closures": {hex_ea(root): closure(root, 2) for root in roots},
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print("UNREALRED_IDA_GAMEPLAY_HUD=%s start=%s callers=%d callees=%d" % (
            label,
            target.get("function_start", ""),
            len(target.get("callers", [])),
            len(target.get("callees", [])),
        ))
    for label, entries in references.items():
        print("UNREALRED_IDA_GAMEPLAY_HUD_STRING=%s xrefs=%d" % (label, len(entries)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
