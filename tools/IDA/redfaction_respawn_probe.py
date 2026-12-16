import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


TARGETS = {
    "corpse_create_from_entity": 0x0041D2D0,
    "entity_death_callback_stub": 0x0041FDC0,
    "entity_death_finalize": 0x00420140,
    "entity_death_update": 0x004283B0,
    "entity_death_begin": 0x00429820,
    "entity_presentation_update": 0x0042B370,
    "entity_presentation_render": 0x0042C520,
    "death_posture_flag_query": 0x0040CED0,
    "entity_crouch_enter": 0x00436100,
    "entity_crouch_exit": 0x004361B0,
    "death_explosion_debris_finalize": 0x00420790,
    "contextual_death_action_selector": 0x0042AE10,
    "directional_death_clearance": 0x0042AF70,
    "death_action_request": 0x00436490,
    "death_action_remaining": 0x00436540,
    "body_state_request": 0x00438650,
    "body_state_query": 0x00438750,
    "game_constants_parser": 0x00445C90,
    "item_table_loader": 0x004729C0,
    "item_record_parser": 0x00472AC0,
    "item_spawn": 0x00473280,
    "item_pickup_dispatch": 0x00473940,
    "weapon_pickup_handler": 0x004750C0,
    "level_respawn_section_parser": 0x004811C0,
    "level_item_section_parser": 0x00482750,
    "multiplayer_rules_parser": 0x0048E0B0,
    "respawn_point_safety_score": 0x00491940,
    "respawn_point_selector": 0x00491A50,
    "respawn_point_score_comparator": 0x00491D40,
    "respawn_rank_sqrt_wrapper": 0x0040CFF0,
    "respawn_rank_sqrt_core": 0x00605A10,
    "player_respawn_finalize": 0x00499EB0,
    "player_entity_broadcast": 0x00499F30,
    "player_dead_query": 0x004E1830,
    "player_input_dispatch": 0x004E1060,
    "player_death_transition": 0x004E1D70,
    "player_entity_create": 0x004DE480,
    "server_player_respawn": 0x004ADDE0,
    "client_respawn_request": 0x004AE010,
    "object_deactivate": 0x004BC7D0,
    "object_destroy": 0x004BCFD0,
    "event_delay_accumulate": 0x0055EF80,
    "event_handle_clear": 0x0055F020,
    "event_handle_ready": 0x0055F040,
    "vfx_asset_load": 0x005641A0,
    "vfx_instance_update": 0x00564F30,
    "vfx_instance_start": 0x00564F90,
    "vfx_instance_remaining": 0x00564FC0,
}


DATA_ADDRESSES = {
    "item_definition_count": 0x006F9124,
    "item_definition_base": 0x006F9130,
    "item_first_respawn_time_ms": 0x006F9168,
    "multiplayer_active": 0x00704E81,
    "multiplayer_server": 0x00704E82,
    "multiplayer_game_flags": 0x00704ED8,
    "respawn_point_count": 0x00757660,
    "respawn_point_base": 0x00757BC8,
    "default_multiplayer_weapon_name": 0x0087C65C,
    "manual_respawn_gate": 0x0087C688,
}


RUNTIME_OFFSETS = {
    "item_respawn_time_milliseconds": 684,
    "item_respawn_event": 688,
    "item_flags": 700,
    "entity_death_anim_index": 2084,
    "entity_runtime_flags": 2064,
    "entity_flinch_anim_index": 2088,
    "entity_custom_death_anim_index": 2108,
    "entity_info_explode_vclip_index": 1784,
    "entity_info_explode_vclip_radius": 1788,
    "entity_info_explode_local_offset": 1792,
    "entity_info_flags": 1828,
    "entity_state_vmesh_base": 2276,
    "entity_action_vmesh_base": 2644,
    "entity_action_sound_base": 2652,
    "entity_current_state": 5004,
    "entity_pending_state": 5008,
    "entity_state_transition_total": 5012,
    "entity_state_transition_elapsed": 5016,
    "player_weapon_fire_event": 1300,
    "entity_respawn_vfx": 5260,
    "entity_respawn_vfx_event": 5264,
    "corpse_state_vmesh_anim_index": 692,
    "corpse_action_vmesh_anim_index": 696,
    "corpse_drop_vmesh_anim_index": 700,
    "corpse_carry_vmesh_anim_index": 704,
    "corpse_pose": 708,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:200000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    if not function:
        return []
    return [
        {
            "address": hex_ea(ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        }
        for ea in idautils.FuncItems(function.start_ea)
        if ida_bytes.is_code(ida_bytes.get_flags(ea))
    ]


def callers(target_ea):
    result = []
    seen = set()
    for reference_ea in idautils.CodeRefsTo(target_ea, False):
        function = ida_funcs.get_func(reference_ea)
        if not function or function.start_ea in seen:
            continue
        seen.add(function.start_ea)
        result.append(
            {
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(function.start_ea),
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": decompile(function.start_ea),
            }
        )
    return result


def callees(function):
    if not function:
        return []
    result = []
    seen = set()
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            target_function = ida_funcs.get_func(target_ea)
            if not target_function or target_function.start_ea in seen:
                continue
            seen.add(target_function.start_ea)
            result.append(
                {
                    "reference": hex_ea(ea),
                    "function_start": hex_ea(target_function.start_ea),
                    "function_name": ida_funcs.get_func_name(target_function.start_ea),
                    "pseudocode": decompile(target_function.start_ea),
                }
            )
    return result


def data_references(address):
    result = []
    seen = set()
    for reference_ea in idautils.DataRefsTo(address):
        function = ida_funcs.get_func(reference_ea)
        function_start = function.start_ea if function else idc.BADADDR
        key = (reference_ea, function_start)
        if key in seen:
            continue
        seen.add(key)
        result.append(
            {
                "reference": hex_ea(reference_ea),
                "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
                "function_start": hex_ea(function_start) if function else "",
                "function_name": ida_funcs.get_func_name(function_start) if function else "",
                "pseudocode": decompile(function_start) if function else "",
            }
        )
    return result


def operand_references(offsets):
    result = {label: [] for label in offsets}
    seen = {label: set() for label in offsets}
    function_cache = {}

    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue

            matches = set()
            for operand_index in range(8):
                if idc.get_operand_type(ea, operand_index) == 0:
                    break
                operand_value = idc.get_operand_value(ea, operand_index)
                for label, offset in offsets.items():
                    if operand_value == offset:
                        matches.add(label)

            if not matches:
                continue

            function = ida_funcs.get_func(ea)
            function_start = function.start_ea if function else idc.BADADDR
            if function and function_start not in function_cache:
                function_cache[function_start] = decompile(function_start)

            for label in matches:
                key = (ea, function_start)
                if key in seen[label]:
                    continue
                seen[label].add(key)
                result[label].append(
                    {
                        "reference": hex_ea(ea),
                        "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                        "function_start": hex_ea(function_start) if function else "",
                        "function_name": ida_funcs.get_func_name(function_start) if function else "",
                        "pseudocode": function_cache.get(function_start, ""),
                    }
                )

    return result


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    targets = {}
    for label, address in TARGETS.items():
        function = ida_funcs.get_func(address)
        start = function.start_ea if function else address
        targets[label] = {
            "address": hex_ea(address),
            "function_start": hex_ea(start) if function else "",
            "function_name": ida_funcs.get_func_name(start) if function else "",
            "pseudocode": decompile(start) if function else "",
            "disassembly": disassembly(function),
            "callers": callers(start),
            "callees": callees(function),
        }

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": targets,
        "data_xrefs": {
            label: {
                "address": hex_ea(address),
                "references": data_references(address),
            }
            for label, address in DATA_ADDRESSES.items()
        },
        "runtime_offset_xrefs": operand_references(RUNTIME_OFFSETS),
        "item_definition": {
            "stride": 80,
            "count_single_player": 48,
            "count_multiplayer": 52,
            "respawn_time_milliseconds": 56,
            "ammo_for_weapon_index": 60,
            "gives_weapon_index": 64,
            "flags": 68,
        },
        "item_instance": {
            "definition": 660,
            "definition_index": 664,
            "count": 676,
            "respawn_time_milliseconds": 684,
            "respawn_event": 688,
            "flags": 700,
        },
        "multiplayer_rules": {
            "weapons_stay": "0x00000010",
            "force_respawn": "0x00000020",
        },
        "player_respawn": {
            "manual_input_gate_milliseconds": 1000,
            "client_request_packet_type": 14,
            "server_entity_broadcast_packet_type": 44,
            "server_entity_broadcast_excludes_local_player": True,
            "server_entity_broadcast_requires_peer_state": 2,
            "default_player_weapon": "12mm handgun",
            "default_player_weapon_selected_clips": 3,
            "secondary_weapon": "Riot Stick",
            "secondary_weapon_selected_clips": 1,
            "spawn_invulnerability_verified": False,
            "presentation_asset": "respawn.vfx",
            "presentation_entity_offset": 5260,
            "presentation_local_player_hidden": True,
            "presentation_destroyed_on_death": True,
            "presentation_stock_version": "4.6",
            "presentation_stock_frames": 3,
            "presentation_stock_frames_per_second": 5,
            "presentation_stock_duration_seconds": 0.5,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print("RESPAWN_TARGET %s %s %s" % (label, target["function_start"], target["function_name"]))
    for label, entry in report["data_xrefs"].items():
        print("RESPAWN_DATA %s %s xrefs=%d" % (label, entry["address"], len(entry["references"])))
    for label, references in report["runtime_offset_xrefs"].items():
        print("RESPAWN_OFFSET %s %d xrefs=%d" % (label, RUNTIME_OFFSETS[label], len(references)))


try:
    main()
except Exception:
    traceback.print_exc()
    raise
finally:
    idc.qexit(0)
