import json
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import idautils
import idc


TARGETS = {
    "ai_weapon_update": 0x00401670,
    "ai_fire_eligibility": 0x00401B60,
    "ai_attack_range_resolve": 0x00401FD0,
    "vector_length": 0x0040CFA0,
    "vector_length_squared": 0x0040D1C0,
    "scalar_square_root": 0x00605A10,
    "scalar_square_root_body": 0x00605A2D,
    "weapon_single_player_values": 0x005085B0,
    "weapon_multiplayer_values": 0x005086D0,
    "weapon_definition_parser": 0x00508990,
    "vector_distance": 0x00559890,
    "vector_distance_squared": 0x005598C0,
}

FIELD_DISPLACEMENTS = {
    "ai_attack_range_single_player": 0x50C,
    "ai_attack_range_multiplayer": 0x510,
    "ai_attack_range_selected": 0x514,
}

WEAPON_TABLE_BASE = 0x00912000
WEAPON_RECORD_SIZE = 1360


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:100000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    if not function:
        return []

    lines = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        lines.append(
            {
                "address": hex_ea(ea),
                "text": idc.generate_disasm_line(ea, 0) or "",
            }
        )
    return lines[:5000]


def find_field_references():
    results = {label: [] for label in FIELD_DISPLACEMENTS}
    seen = {label: set() for label in FIELD_DISPLACEMENTS}

    patterns = {
        label: re.compile(r"(?:\+|\-)%Xh(?:\]|\+|\-|\s|$)" % displacement, re.IGNORECASE)
        for label, displacement in FIELD_DISPLACEMENTS.items()
    }

    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue

        matching_instructions = {label: [] for label in FIELD_DISPLACEMENTS}
        for ea in idautils.FuncItems(function.start_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            instruction = idc.generate_disasm_line(ea, 0) or ""
            for label, pattern in patterns.items():
                if pattern.search(instruction):
                    matching_instructions[label].append(
                        {"address": hex_ea(ea), "text": instruction}
                    )

        for label, instructions in matching_instructions.items():
            if not instructions or function.start_ea in seen[label]:
                continue
            seen[label].add(function.start_ea)
            results[label].append(
                {
                    "function_start": hex_ea(function.start_ea),
                    "function_name": ida_funcs.get_func_name(function.start_ea),
                    "instructions": instructions,
                    "pseudocode": decompile(function.start_ea),
                }
            )

    return results


def find_weapon_table_field_references():
    results = {label: [] for label in FIELD_DISPLACEMENTS}
    seen = {label: set() for label in FIELD_DISPLACEMENTS}

    absolute_patterns = {
        label: re.compile(
            r"%Xh(?:\]|\+|\-|\s|$)" % (WEAPON_TABLE_BASE + displacement),
            re.IGNORECASE,
        )
        for label, displacement in FIELD_DISPLACEMENTS.items()
    }

    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue

        matching_instructions = {label: [] for label in FIELD_DISPLACEMENTS}
        for ea in idautils.FuncItems(function.start_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            instruction = idc.generate_disasm_line(ea, 0) or ""
            for label, pattern in absolute_patterns.items():
                if pattern.search(instruction):
                    matching_instructions[label].append(
                        {"address": hex_ea(ea), "text": instruction}
                    )

        for label, instructions in matching_instructions.items():
            if not instructions or function.start_ea in seen[label]:
                continue
            seen[label].add(function.start_ea)
            results[label].append(
                {
                    "function_start": hex_ea(function.start_ea),
                    "function_name": ida_funcs.get_func_name(function.start_ea),
                    "instructions": instructions,
                    "pseudocode": decompile(function.start_ea),
                }
            )

    return results


def data_references_to_weapon_fields():
    results = {label: [] for label in FIELD_DISPLACEMENTS}
    for label, displacement in FIELD_DISPLACEMENTS.items():
        seen = set()
        for weapon_index in range(64):
            field_ea = WEAPON_TABLE_BASE + WEAPON_RECORD_SIZE * weapon_index + displacement
            for reference_ea in idautils.DataRefsTo(field_ea):
                function = ida_funcs.get_func(reference_ea)
                function_start = function.start_ea if function else idc.BADADDR
                key = (reference_ea, function_start)
                if key in seen:
                    continue
                seen.add(key)
                results[label].append(
                    {
                        "field_address": hex_ea(field_ea),
                        "weapon_index": weapon_index,
                        "reference": hex_ea(reference_ea),
                        "instruction": idc.generate_disasm_line(reference_ea, 0) or "",
                        "function_start": hex_ea(function_start) if function else "",
                        "function_name": ida_funcs.get_func_name(function_start) if function else "",
                        "pseudocode": decompile(function_start) if function else "",
                    }
                )
    return results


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
        }

    field_references = find_field_references()
    weapon_table_field_references = find_weapon_table_field_references()
    weapon_table_data_references = data_references_to_weapon_fields()
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "targets": targets,
                "field_references": field_references,
                "weapon_table_field_references": weapon_table_field_references,
                "weapon_table_data_references": weapon_table_data_references,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    for label, references in field_references.items():
        print("UNREALRED_IDA_AI_RANGE=%s functions=%d" % (label, len(references)))
    for label, references in weapon_table_data_references.items():
        print("UNREALRED_IDA_AI_RANGE_DATA=%s references=%d" % (label, len(references)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
