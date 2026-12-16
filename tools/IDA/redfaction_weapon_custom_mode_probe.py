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
    "entity_custom_mode_active_query": 0x004387A0,
    "entity_custom_mode_enabled_query": 0x004387E0,
    "entity_custom_mode_disable": 0x00438820,
    "entity_custom_mode_enable": 0x00438940,
    "inventory_add_weapon": 0x00403AB0,
    "weapon_pickup": 0x004750C0,
    "player_weapon_input": 0x004DF6C0,
    "player_action_dispatch": 0x004E1060,
    "first_person_action_start": 0x004E6070,
    "player_first_person_weapon_update": 0x004E7A10,
    "player_first_person_weapon_render": 0x004E8A70,
    "player_alt_lock_update": 0x004EAF20,
    "player_scanner_update": 0x004EB600,
    "player_alt_lock_begin": 0x004EB690,
    "player_scanner_toggle": 0x004EB7D0,
    "player_custom_mode_enter": 0x004EBF20,
    "player_custom_mode_leave": 0x004EBF70,
    "weapon_default_field_copier": 0x005085B0,
    "weapon_parser": 0x00508990,
    "weapon_table_loader": 0x0050D5B0,
    "weapon_has_alt_lock": 0x00510730,
    "weapon_has_scanner": 0x00510770,
    "weapon_has_alt_custom_mode": 0x00511260,
    "weapon_silencer_prop_lookup": 0x00510A90,
    "weapon_special_id_initializer": 0x0050D2E0,
}


WEAPON_DATA_ADDRESSES = {
    "undercover_handgun_weapon_id": 0x00911C6C,
    "machine_pistol_special_weapon_id": 0x00911C98,
    "handgun_weapon_id": 0x00911CBC,
    "machine_pistol_weapon_id": 0x00911CC4,
    "silent_launch_first_record": 0x00912168,
    "weapon_flags_first_record": 0x00912264,
    "silencer_v3d_first_record": 0x009124E8,
}


RUNTIME_OFFSETS = {
    "player_scanner_enabled": 4016,
    "entity_custom_mode_enabled_weapon_mask": 5160,
    "entity_custom_mode_weapon_mask": 5164,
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
            for label, address in WEAPON_DATA_ADDRESSES.items()
        },
        "runtime_offset_xrefs": operand_references(RUNTIME_OFFSETS),
        "weapon_record": {
            "stride": 1360,
            "silent_launch": 360,
            "flags": 612,
            "alt_lock_flag": "0x00004000",
            "alt_custom_mode_flag": "0x00080000",
            "silencer_v3d": 1256,
        },
        "player_state": {
            "scanner_enabled": 4016,
        },
        "entity_state": {
            "custom_mode_enabled_weapon_mask": 5160,
            "custom_mode_weapon_mask": 5164,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print("%s %s %s" % (label, target["function_start"], target["function_name"]))
    for label, entry in report["data_xrefs"].items():
        print("%s %s xrefs=%d" % (label, entry["address"], len(entry["references"])))
    for label, references in report["runtime_offset_xrefs"].items():
        print("%s offset=%d xrefs=%d" % (label, RUNTIME_OFFSETS[label], len(references)))


try:
    main()
except Exception:
    traceback.print_exc()
    raise
finally:
    idc.qexit(0)
