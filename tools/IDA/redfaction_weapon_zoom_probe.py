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
    "parse_direct_sound": 0x00446750,
    "hud_scope_draw": 0x004EA6C0,
    "gameplay_camera_and_fov_render": 0x00442BC0,
    "player_look_input_scale": 0x00441580,
    "network_player_state_apply": 0x0049AF30,
    "player_first_person_weapon_update": 0x004E7A10,
    "player_weapon_switch": 0x004DF060,
    "player_zoom_toggle": 0x004EB880,
    "player_zoom_factor_query": 0x004EAE70,
    "player_zoom_active_query": 0x004EAEF0,
    "player_zoom_transition_update": 0x004EB430,
    "player_zoom_state_reset": 0x004EBC00,
    "player_action_dispatch": 0x004E1060,
    "player_weapon_hud_refresh": 0x004E72C0,
    "weapon_parser": 0x00508990,
    "weapon_has_alt_zoom": 0x005106F0,
    "sound_play_2d": 0x00568050,
}


PLAYER_STATE_OFFSETS = {
    "fpgun_data_base": 3968,
    "zooming_in": 3988,
    "zooming_out": 3989,
    "zoom_factor": 3992,
    "deferred_zoom_request": 4428,
}


ZOOM_DATA_ADDRESSES = {
    "hud_reticle_first_record": 0x00912248,
    "hud_zoomed_reticle_first_record": 0x0091224C,
    "zoom_sound_first_record": 0x00912254,
    "weapon_flags_first_record": 0x00912264,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:150000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    if not function:
        return []
    return [
        {
            "address": hex_ea(ea),
            "text": idc.generate_disasm_line(ea, 0) or "",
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
                "function_start": hex_ea(function_start) if function else "",
                "function_name": ida_funcs.get_func_name(function_start) if function else "",
                "pseudocode": decompile(function_start) if function else "",
            }
        )
    return result


def operand_references(offsets):
    """Find executable instructions that use the selected player-relative offsets."""
    result = {label: [] for label in offsets}
    function_cache = {}
    seen = {label: set() for label in offsets}

    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue

            matches = set()
            for operand_index in range(8):
                operand_type = idc.get_operand_type(ea, operand_index)
                if operand_type == 0:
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
                        "instruction": idc.generate_disasm_line(ea, 0) or "",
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
            for label, address in ZOOM_DATA_ADDRESSES.items()
        },
        "player_state_offset_xrefs": operand_references(PLAYER_STATE_OFFSETS),
        "weapon_record": {
            "stride": 1360,
            "flags": 612,
            "alt_zoom_flag": "0x00000100",
            "hud_reticle": 584,
            "hud_zoomed_reticle": 588,
            "zoom_sound": 596,
        },
        "player_fpgun_state": {
            "base_from_player": 3968,
            "zooming_in_from_player": 3988,
            "zooming_out_from_player": 3989,
            "zoom_factor_from_player": 3992,
            "deferred_zoom_request_from_player": 4428,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_WEAPON_ZOOM=%s address=%s start=%s callers=%d"
            % (
                label,
                target["address"],
                target["function_start"],
                len(target["callers"]),
            )
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
