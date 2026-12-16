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
    "weapon_fire": 0x00431FD0,
    "weapon_mode_query": 0x004387E0,
    "weapon_mode_enter": 0x00438820,
    "weapon_mode_leave": 0x00438940,
    "entity_has_lock_target": 0x00438FD0,
    "player_weapon_input": 0x004DF6C0,
    "player_fpgun_update": 0x004E7A10,
    "player_lock_finish": 0x004E71A0,
    "player_lock_update": 0x004EAF20,
    "player_lock_target_scan": 0x004EB210,
    "player_lock_candidate_test": 0x004EB390,
    "player_lock_begin": 0x004EB690,
    "player_muzzle_transform": 0x004EB9E0,
    "player_input_is_held": 0x00441F40,
    "entity_is_dead": 0x00433F60,
    "lock_candidate_relation": 0x004BCE50,
    "lock_line_of_sight": 0x004D0220,
    "vector_distance": 0x005598F0,
    "network_weapon_fire": 0x004A7580,
    "weapon_parser": 0x00508990,
    "projectile_lifetime_update": 0x0050D850,
    "projectile_auto_acquire": 0x0050DDA0,
    "projectile_steer": 0x0050E020,
    "projectile_create": 0x0050EBB0,
    "projectile_bubble_effect": 0x005117B0,
    "weapon_is_alt_lock": 0x00510730,
    "weapon_is_alt_custom_mode": 0x00511260,
}


DATA_ADDRESSES = {
    "rocket_launcher_weapon_id": 0x00911CC0,
    "local_player": 0x0087C318,
    "weapon_flag_name_table": 0x00663A40,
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


def functions_in_range(start_ea, end_ea):
    result = []
    for function_ea in idautils.Functions(start_ea, end_ea):
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        result.append(
            {
                "function_start": hex_ea(function.start_ea),
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": decompile(function.start_ea),
                "callers": callers(function.start_ea),
            }
        )
    return result


def instruction_matches(patterns):
    result = []
    seen = set()
    lowered_patterns = [pattern.lower() for pattern in patterns]
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            text = idc.generate_disasm_line(ea, 0) or ""
            if not any(pattern in text.lower() for pattern in lowered_patterns):
                continue
            function = ida_funcs.get_func(ea)
            function_start = function.start_ea if function else idc.BADADDR
            key = (ea, function_start)
            if key in seen:
                continue
            seen.add(key)
            result.append(
                {
                    "address": hex_ea(ea),
                    "instruction": text,
                    "function_start": hex_ea(function_start) if function else "",
                    "function_name": ida_funcs.get_func_name(function_start) if function else "",
                    "pseudocode": decompile(function_start) if function else "",
                }
            )
    return result


def matching_strings(patterns):
    result = []
    lowered_patterns = [pattern.lower() for pattern in patterns]
    for string in idautils.Strings():
        value = str(string)
        if not any(pattern in value.lower() for pattern in lowered_patterns):
            continue
        address = int(string.ea)
        result.append(
            {
                "address": hex_ea(address),
                "value": value,
                "references": data_references(address),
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
        "weapon_helper_range": functions_in_range(0x00510F00, 0x00511320),
        "projectile_target_offset_references": instruction_matches(
            ["+2e8h]", "+2ech]", "+2f0h]", "+2f8h]"]
        ),
        "player_lock_state_offset_references": instruction_matches(
            [
                "+f9ch]", "+0f9ch]", "+f9dh]", "+0f9dh]",
                "+fa0h]", "+0fa0h]", "+fa4h]", "+0fa4h]",
                "+fa8h]", "+0fa8h]", "+fach]", "+0fach]",
            ]
        ),
        "lock_strings": matching_strings(["lock", "target acquired"]),
        "decoded_constants": {
            "weapon_record_stride": 1360,
            "weapon_flags_offset": 612,
            "infrared_flag": "0x00000800",
            "alt_lock_flag": "0x00004000",
            "generic_homing_flag": "0x00800000",
            "homing_turn_time_offset": 304,
            "homing_view_cone_offset": 308,
            "homing_scan_range_offset": 312,
            "homing_wakeup_time_offset": 316,
            "hud_locked_reticle_offset": 592,
            "projectile_target_handle_offset": 744,
            "projectile_target_retry_event_offset": 748,
            "projectile_runtime_flags_offset": 760,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_ROCKET_LOCK=%s address=%s callers=%d callees=%d"
            % (label, target["address"], len(target["callers"]), len(target["callees"]))
        )
    for label, entry in report["data_xrefs"].items():
        print("%s %s xrefs=%d" % (label, entry["address"], len(entry["references"])))


try:
    main()
except Exception:
    traceback.print_exc()
    raise
finally:
    idc.qexit(0)
