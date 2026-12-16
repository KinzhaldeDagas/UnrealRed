"""Probe RF.exe target-bracket ownership and adjacent player-status branches."""

import hashlib
import json
import os
import struct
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
    "ordinary_hud_root": 0x0044A9E0,
    "target_registry_reset": 0x0044C310,
    "target_brackets_render": 0x0044C320,
    "target_registry_add": 0x0044CA20,
    "target_registry_remove": 0x0044CA90,
    "target_registry_arm_red_state": 0x0044CB80,
    "status_bitmap_initialize": 0x0044D7E0,
    "directional_damage_render": 0x0044D9A0,
    "player_vehicle_body_status_render": 0x0044DAC0,
    "body_carry_query": 0x00437B40,
    "vehicle_jeep_mode_query": 0x00439000,
    "vehicle_special_mode_query": 0x00439070,
    "vehicle_driller_query": 0x0043C910,
    "target_object_resolve": 0x0040CE70,
    "target_definition_resolve": 0x00505C80,
    "target_definition_default_eligible": 0x005041A0,
    "target_definition_team_eligible": 0x00505ED0,
    "target_definition_color_eligible": 0x005059A0,
    "target_project_world_to_screen": 0x00582130,
    "target_object_creation_register": 0x00414680,
    "mission_target_runtime_update": 0x005054C0,
    "mission_target_activate_forward": 0x004F73F0,
    "mission_target_activate_reverse": 0x004F74A0,
    "mission_target_definition_update": 0x00504B30,
    "mission_target_definition_finalize": 0x00505720,
}

PROBE_RANGES = {
    "target_registry": (0x006EEF80, 0x006EF020),
    "status_coordinates": (0x006EDF00, 0x006EE0A0),
    "status_bitmaps": (0x00661860, 0x00661890),
    "body_message": (0x0088D440, 0x0088D460),
    "target_definition_registry": (0x0090B790, 0x0090B7B0),
}

STRING_LITERALS = {
    "body_label": "BODY",
    "body_indicator": "body_indicator.tga",
    "jeep_health": "health_jeep.tga",
    "driller_health": "health_driller.tga",
    "vehicle_frame": "health_vehicleframe.tga",
}

SCALAR_CONSTANTS = {
    "target_radius_scale": (0x00634488, "float"),
    "target_opposite_projection_blend": (0x00631140, "double"),
    "target_corner_segment_fraction": (0x006330F8, "double"),
    "target_pulse_amplitude_pixels": (0x006616F8, "float"),
    "target_pulse_angular_frequency": (0x006616FC, "float"),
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
        "function_comment": ida_funcs.get_func_cmt(function, True) or "",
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


def code_range_references():
    discovered = {label: {} for label in PROBE_RANGES}
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            operand_values = set()
            for operand_index in range(8):
                if idc.get_operand_type(ea, operand_index) == 0:
                    break
                operand_values.add(idc.get_operand_value(ea, operand_index))
            for label, (range_start, range_end) in PROBE_RANGES.items():
                matching = sorted(value for value in operand_values if range_start <= value < range_end)
                if not matching:
                    continue
                function = ida_funcs.get_func(ea)
                if not function:
                    continue
                record = discovered[label].setdefault(function.start_ea, {
                    "function_start": hex_ea(function.start_ea),
                    "function_name": ida_funcs.get_func_name(function.start_ea),
                    "references": [],
                })
                record["references"].append({
                    "address": hex_ea(ea),
                    "values": [hex_ea(value) for value in matching],
                    "text": idc.generate_disasm_line(ea, 0) or "",
                })
    result = {}
    for label, functions in discovered.items():
        result[label] = []
        for function_start in sorted(functions):
            record = functions[function_start]
            record["pseudocode"] = decompile(function_start)
            result[label].append(record)
    return result


def direct_data_references():
    result = {label: [] for label in PROBE_RANGES}
    for label, (range_start, range_end) in PROBE_RANGES.items():
        seen = set()
        for data_ea in idautils.Heads(range_start, range_end):
            for reference_ea in idautils.DataRefsTo(data_ea):
                if reference_ea in seen:
                    continue
                seen.add(reference_ea)
                function = ida_funcs.get_func(reference_ea)
                result[label].append({
                    "data_address": hex_ea(data_ea),
                    "data_name": idc.get_name(data_ea),
                    "reference": hex_ea(reference_ea),
                    "instruction": idc.generate_disasm_line(reference_ea, 0) or "",
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                })
    return result


def string_references():
    result = {label: [] for label in STRING_LITERALS}
    expected = {label: value.lower() for label, value in STRING_LITERALS.items()}
    for string in idautils.Strings():
        value = str(string)
        labels = [label for label, literal in expected.items() if value.lower() == literal]
        if not labels:
            continue
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            entry = {
                "value": value,
                "string_address": hex_ea(string.ea),
                "reference": hex_ea(reference_ea),
                "instruction": idc.generate_disasm_line(reference_ea, 0) or "",
                "function_start": hex_ea(function.start_ea) if function else "",
                "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "pseudocode": decompile(function.start_ea) if function else "",
            }
            for label in labels:
                result[label].append(entry)
    return result


def scalar_constants():
    result = {}
    for label, (ea, scalar_type) in SCALAR_CONSTANTS.items():
        size = 4 if scalar_type == "float" else 8
        value_bytes = ida_bytes.get_bytes(ea, size)
        if not value_bytes or len(value_bytes) != size:
            result[label] = {"address": hex_ea(ea), "type": scalar_type, "value": None}
            continue
        unpack_format = "<f" if scalar_type == "float" else "<d"
        result[label] = {
            "address": hex_ea(ea),
            "type": scalar_type,
            "value": struct.unpack(unpack_format, value_bytes)[0],
        }
    return result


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
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
        "range_references": code_range_references(),
        "direct_data_references": direct_data_references(),
        "string_references": string_references(),
        "scalar_constants": scalar_constants(),
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_HUD_TARGET_STATUS_PROBE targets=%d range_functions=%d sha256=%s" % (
        len(TARGETS),
        sum(len(records) for records in report["range_references"].values()),
        input_sha256,
    ))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
