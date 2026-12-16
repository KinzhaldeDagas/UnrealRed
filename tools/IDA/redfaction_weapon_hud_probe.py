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
    "gameplay_camera_and_hud_render": 0x00442BC0,
    "ordinary_weapon_reticle_render": 0x0044E150,
    "hud_bitmap_load": 0x0044ACC0,
    "first_person_resource_init": 0x004E6880,
    "player_weapon_hud_refresh": 0x004E72C0,
    "player_first_person_weapon_render": 0x004E8A70,
    "sniper_scope_render": 0x004EA1E0,
    "precision_scope_render": 0x004EA6C0,
    "player_zoom_factor_query": 0x004EAE70,
    "player_lock_complete_query": 0x004EAF00,
    "player_lock_update": 0x004EAF20,
    "weapon_parser": 0x00508990,
}


PLAYER_STATE_OFFSETS = {
    "show_first_person_weapon": 3899,
    "show_weapon_reticle": 3903,
    "zoom_factor": 3992,
    "lock_session_active": 3996,
    "lock_complete": 3997,
    "lock_target_handle": 4000,
    "lock_stability_event": 4004,
    "lock_scan_event": 4008,
    "lock_beep_event": 4012,
    "scanner_enabled": 4016,
}


SCOPE_ASSETS = {
    "precision_circle": "ass2_scope_circle.tga",
    "sniper_corner": "scope_zoom_corner256_red.tga",
    "sniper_numbers": "scope_numbers.vbm",
    "sniper_light": "scope_light.vbm",
    "precision_numbers": "ass2_scope_numbers.tga",
}


GLOBAL_DATA = {
    "precision_circle_bitmap": 0x00662FB4,
    "sniper_corner_bitmap": 0x00662FB8,
    "sniper_numbers_bitmap": 0x00662FBC,
    "sniper_light_bitmap": 0x00662FC0,
    "precision_numbers_bitmap": 0x00662FC4,
    "sniper_weapon_index": 0x00911CB4,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:250000] if result else ""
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
                "instruction": idc.generate_disasm_line(reference_ea, 0) or "",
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
                        "instruction": idc.generate_disasm_line(ea, 0) or "",
                        "function_start": hex_ea(function_start) if function else "",
                        "function_name": ida_funcs.get_func_name(function_start) if function else "",
                        "pseudocode": function_cache.get(function_start, ""),
                    }
                )
    return result


def string_references(literals):
    result = {label: [] for label in literals}
    normalized_literals = {label: value.lower() for label, value in literals.items()}
    for string in idautils.Strings():
        value = str(string)
        matching_labels = [
            label
            for label, literal in normalized_literals.items()
            if value.lower() == literal
        ]
        if not matching_labels:
            continue
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            function_start = function.start_ea if function else idc.BADADDR
            entry = {
                "string_address": hex_ea(string.ea),
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(function_start) if function else "",
                "function_name": ida_funcs.get_func_name(function_start) if function else "",
                "pseudocode": decompile(function_start) if function else "",
            }
            for label in matching_labels:
                result[label].append(entry)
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
        "player_state": PLAYER_STATE_OFFSETS,
        "player_state_offset_xrefs": operand_references(PLAYER_STATE_OFFSETS),
        "scope_asset_string_xrefs": string_references(SCOPE_ASSETS),
        "global_data": {
            label: {
                "address": hex_ea(address),
                "value_u32": ida_bytes.get_dword(address),
                "references": data_references(address),
            }
            for label, address in GLOBAL_DATA.items()
        },
        "weapon_record": {
            "stride": 1360,
            "hud_reticle": 584,
            "hud_zoomed_reticle": 588,
            "hud_locked_reticle": 592,
        },
        "decoded_constants": {
            "sniper_tint_rgba": [180, 0, 0, 90],
            "precision_tint_rgba": [0, 180, 0, 90],
            "sniper_scope_progress_divisor": 12.0,
            "precision_numbers_progress_denominator": 11.0,
            "precision_numbers_clip_height_pixels": 40,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_WEAPON_HUD=%s address=%s start=%s callers=%d callees=%d"
            % (
                label,
                target["address"],
                target["function_start"],
                len(target["callers"]),
                len(target["callees"]),
            )
        )
    for label, references in report["player_state_offset_xrefs"].items():
        print(
            "UNREALRED_IDA_WEAPON_HUD_OFFSET=%s offset=%d xrefs=%d"
            % (label, PLAYER_STATE_OFFSETS[label], len(references))
        )
    for label, references in report["scope_asset_string_xrefs"].items():
        print("UNREALRED_IDA_WEAPON_HUD_ASSET=%s xrefs=%d" % (label, len(references)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
