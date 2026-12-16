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
    "object_is_hidden": 0x0040D190,
    "entity_is_dead": 0x00433F60,
    "entity_is_underwater": 0x00438FD0,
    "homing_line_of_sight": 0x004D0220,
    "damage_type_resolve": 0x004BCFF0,
    "weapon_parser": 0x00508990,
    "projectile_update": 0x0050D850,
    "projectile_auto_acquire": 0x0050DDA0,
    "projectile_cone_test": 0x0050DF90,
    "projectile_steer": 0x0050E020,
    "projectile_create": 0x0050EBB0,
}


POINTER_TABLES = {
    "entity_flags": (0x00661320, 28),
    "damage_types": (0x00662D94, 11),
    "weapon_flags": (0x00663A40, 23),
    "weapon_flags2": (0x00663A9C, 11),
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:240000] if result else ""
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


def read_c_string(ea):
    if not ea:
        return ""
    value = ida_bytes.get_strlit_contents(ea, -1, idc.STRTYPE_C)
    return value.decode("ascii", errors="replace") if value else ""


def read_pointer_table(table_ea, count):
    result = []
    for index in range(count):
        string_ea = ida_bytes.get_dword(table_ea + index * 4)
        result.append(
            {
                "index": index,
                "mask": hex_ea(1 << index),
                "string_address": hex_ea(string_ea) if string_ea else "",
                "value": read_c_string(string_ea),
            }
        )
    return result


def matching_strings(wanted_values):
    wanted = {value.casefold() for value in wanted_values}
    result = []
    for string in idautils.Strings():
        value = str(string)
        if value.casefold() not in wanted:
            continue
        references = []
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            references.append(
                {
                    "reference": hex_ea(reference_ea),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                }
            )
        result.append(
            {
                "address": hex_ea(string.ea),
                "value": value,
                "references": references,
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
        }

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": targets,
        "pointer_tables": {
            label: {
                "address": hex_ea(address),
                "entries": read_pointer_table(address, count),
            }
            for label, (address, count) in POINTER_TABLES.items()
        },
        "parser_strings": matching_strings(
            [
                "$Homing:",
                "+Turn Time:",
                "+View Cone:",
                "+Scanning Range:",
                "+Wakeup Time:",
                "$Flags:",
                "$Flags2:",
            ]
        ),
        "decoded_layout": {
            "weapon_record_stride": 1360,
            "weapon_lifetime_runtime_copy_offset": 176,
            "weapon_homing_turn_time_offset": 304,
            "weapon_homing_view_cone_offset": 308,
            "weapon_homing_scan_range_offset": 312,
            "weapon_homing_wakeup_offset": 316,
            "weapon_flags_offset": 612,
            "weapon_flags2_offset": 616,
            "weapon_damage_type_offset": 1324,
            "generic_homing_flag": "0x00800000",
            "torpedo_flag": "0x00010000",
            "no_world_collide_flag2": "0x00000010",
            "projectile_target_handle_offset": 744,
            "projectile_target_retry_event_offset": 748,
            "entity_hidden_flag_offset": 124,
            "entity_hidden_flag": "0x00004000",
            "entity_collision_radius_offset": 384,
            "entity_definition_offset": 660,
            "entity_definition_flags_offset": 1828,
            "entity_ambient_flag": "0x00800000",
            "entity_aim_point_offset": 2004,
            "entity_underwater_flags_offset": 2064,
            "entity_underwater_flag": "0x00002000",
            "scan_retry_milliseconds": 200,
            "minimum_candidate_radius_meters": 0.5,
            "overshoot_distance_meters": 3.0,
            "overshoot_alignment_dot": 0.9,
            "overshoot_exempt_damage_type_index": 5,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_GENERIC_HOMING=%s address=%s callers=%d"
            % (label, target["address"], len(target["callers"]))
        )
    for label, table in report["pointer_tables"].items():
        print(
            "UNREALRED_IDA_GENERIC_HOMING_TABLE=%s address=%s entries=%d"
            % (label, table["address"], len(table["entries"]))
        )


try:
    main()
except Exception:
    traceback.print_exc()
    raise
finally:
    idc.qexit(0)
