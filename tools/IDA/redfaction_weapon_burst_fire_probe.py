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
    "burst_tick": 0x0040BD80,
    "entity_update": 0x004275B0,
    "weapon_fire": 0x00431FD0,
    "secondary_weapon_fire": 0x00433A90,
    "parse_direct_sound": 0x00446750,
    "player_weapon_switch": 0x004DF060,
    "player_weapon_input": 0x004DF6C0,
    "weapon_parser": 0x00508990,
    "burst_selected_for_mode": 0x005103A0,
    "weapon_fire_wait": 0x00510280,
    "timestamp_elapsed": 0x0055F040,
    "timestamp_set": 0x0055EF80,
}


BURST_DATA_ADDRESSES = {
    "weapon_flags_first_record": 0x00912264,
    "burst_count_first_record": 0x00912444,
    "burst_delay_first_record": 0x00912448,
    "burst_launch_sound_first_record": 0x0091244C,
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
            "callers": callers(address),
            "callees": callees(function),
        }

    data_xrefs = {
        label: {
            "address": hex_ea(address),
            "references": data_references(address),
        }
        for label, address in BURST_DATA_ADDRESSES.items()
    }

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": targets,
        "data_xrefs": data_xrefs,
        "weapon_record": {
            "stride": 1360,
            "flags": 612,
            "primary_burst_flag": "0x08000000",
            "alternate_burst_flag": "0x10000000",
            "burst_count": 1092,
            "burst_delay_seconds": 1096,
            "burst_launch_sound": 1100,
        },
        "entity_state": {
            "primary_burst_timer_from_entity": 1276,
            "primary_burst_remaining_from_entity": 1280,
            "secondary_burst_timer_from_entity": 1284,
            "secondary_burst_remaining_from_entity": 1288,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_WEAPON_BURST=%s address=%s callers=%d"
            % (label, target["address"], len(target["callers"]))
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
