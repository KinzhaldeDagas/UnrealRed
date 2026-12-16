import json
import os
import struct
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import idautils
import idc


TARGETS = {
    "scanner_extra_render_pass_dispatch": 0x00442950,
    "gameplay_camera_and_hud_render": 0x00442BC0,
    "player_look_input_scale": 0x00441580,
    "world_object_render": 0x004150A0,
    "item_render": 0x0041DD50,
    "entity_render": 0x0042BD40,
    "entity_weapon_render": 0x0042C240,
    "entity_attachment_render": 0x0042C520,
    "ordinary_hud_render": 0x0044A9E0,
    "weapon_reticle_render": 0x0044E150,
    "player_weapon_input": 0x004DF6C0,
    "player_action_dispatch": 0x004E1060,
    "player_weapon_switch_reset": 0x004E71E0,
    "player_first_person_weapon_render": 0x004E8A70,
    "player_scanner_update": 0x004EB600,
    "player_scanner_toggle": 0x004EB7D0,
    "scanner_extra_render_pass": 0x004EC140,
    "scanner_render_target_create": 0x004EDA20,
    "player_first_person_resources_update": 0x004EDA50,
    "scanner_render_target_release": 0x004EE740,
    "weapon_parser": 0x00508990,
    "weapon_has_scanner": 0x00510770,
}


PLAYER_STATE_OFFSETS = {
    "scanner_enabled": 4016,
    "scanner_extra_pass": 4017,
    "scanner_entity_color": 4018,
    "scanner_center_bitmap": 4232,
}


STRING_LITERALS = {
    "goggle_mask": "gogglemask.tga",
    "railgun_text": "railgun_text.vbm",
}


FLOAT_DATA = {
    "scanner_range_multiplayer": 0x00663010,
    "scanner_range_singleplayer": 0x00663014,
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
                    "pseudocode": decompile(target_function.start_ea),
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


def read_float(address):
    raw = ida_bytes.get_bytes(address, 4)
    return struct.unpack("<f", raw)[0] if raw and len(raw) == 4 else None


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
        "player_state_offset_xrefs": operand_references(PLAYER_STATE_OFFSETS),
        "string_xrefs": string_references(STRING_LITERALS),
        "float_data": {
            label: {
                "address": hex_ea(address),
                "value": read_float(address),
            }
            for label, address in FLOAT_DATA.items()
        },
        "weapon_record": {
            "stride": 1360,
            "flags2": 616,
            "has_scanner_flag": "0x00000080",
        },
        "player_state": PLAYER_STATE_OFFSETS,
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_WEAPON_SCANNER=%s address=%s start=%s callers=%d callees=%d"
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
            "UNREALRED_IDA_WEAPON_SCANNER_OFFSET=%s offset=%d xrefs=%d"
            % (label, PLAYER_STATE_OFFSETS[label], len(references))
        )
    for label, references in report["string_xrefs"].items():
        print("UNREALRED_IDA_WEAPON_SCANNER_STRING=%s xrefs=%d" % (label, len(references)))
    for label, entry in report["float_data"].items():
        print(
            "UNREALRED_IDA_WEAPON_SCANNER_FLOAT=%s address=%s value=%s"
            % (label, entry["address"], entry["value"])
        )


try:
    main()
except Exception:
    traceback.print_exc()
    raise
finally:
    idc.qexit(0)
