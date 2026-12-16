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


SEARCH_TERMS = (
    "$Respawn Time:",
    "$Force Respawn:",
    "Force respawn",
    "Force Respawn",
    "$Weapons Stay:",
    "Weapons stay",
    "respawn.vfx",
    "respawn_request",
    "respawn",
    "suicide",
    "Multi Invulnerability",
    "You are invulnerable!",
    "Item_Pickup_State",
)


KNOWN_TARGETS = {
    "item_table_loader": 0x004729C0,
    "item_record_parser": 0x00472AC0,
    "weapon_pickup_handler": 0x004750C0,
    "life_pickup_handler": 0x00474BD0,
    "armor_pickup_handler": 0x00474A90,
}


DATA_ADDRESSES = {
    "item_definition_count": 0x006F9124,
    "item_definition_base": 0x006F9130,
    "item_first_respawn_time_ms": 0x006F9168,
    "local_player_entity": 0x00681E38,
    "multiplayer_active": 0x00704E81,
    "multiplayer_game_flags": 0x00704ED8,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:200000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_disassembly(function):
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


def collect_callers(function_ea):
    callers = []
    seen = set()
    for reference_ea in idautils.CodeRefsTo(function_ea, False):
        function = ida_funcs.get_func(reference_ea)
        if not function or function.start_ea in seen:
            continue
        seen.add(function.start_ea)
        callers.append(
            {
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(function.start_ea),
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": decompile(function.start_ea),
            }
        )
    return callers


def describe_function(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {
            "function_start": "",
            "function_name": "",
            "pseudocode": "",
            "disassembly": [],
            "callers": [],
        }
    return {
        "function_start": hex_ea(function.start_ea),
        "function_name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "disassembly": collect_disassembly(function),
        "callers": collect_callers(function.start_ea),
    }


def describe_reference(reference_ea):
    function = ida_funcs.get_func(reference_ea)
    function_start = function.start_ea if function else idc.BADADDR
    return {
        "reference": hex_ea(reference_ea),
        "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
        **describe_function(function_start),
    }


def data_references(address):
    return [describe_reference(reference_ea) for reference_ea in idautils.DataRefsTo(address)]


def pointer_locations(target_ea):
    results = []
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        ea = segment_start
        while ea + 4 <= segment_end:
            if ida_bytes.get_dword(ea) == target_ea:
                results.append(
                    {
                        "address": hex_ea(ea),
                        "references": data_references(ea),
                    }
                )
            ea += 4
    return results


def matching_strings():
    results = []
    seen = set()
    strings = idautils.Strings()
    strings.setup(strtypes=[0, 1], minlen=4)
    for string in strings:
        value = str(string)
        matching_terms = [term for term in SEARCH_TERMS if term.lower() in value.lower()]
        if not matching_terms:
            continue

        references = []
        for xref in idautils.XrefsTo(string.ea, 0):
            function = ida_funcs.get_func(xref.frm)
            function_start = function.start_ea if function else idc.BADADDR
            key = (xref.frm, function_start)
            if key in seen:
                continue
            seen.add(key)
            references.append(
                {
                    "reference": hex_ea(xref.frm),
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(xref.frm, 0) or ""),
                    **describe_function(function_start),
                }
            )

        results.append(
            {
                "address": hex_ea(string.ea),
                "value": value,
                "matching_terms": matching_terms,
                "references": references,
                "pointer_locations": pointer_locations(string.ea),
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

    report = {
        "idb_path": idc.get_idb_path(),
        "strings": matching_strings(),
        "known_targets": {
            label: {
                "address": hex_ea(address),
                **describe_function(address),
            }
            for label, address in KNOWN_TARGETS.items()
        },
        "data_addresses": {
            label: {
                "address": hex_ea(address),
                "references": data_references(address),
            }
            for label, address in DATA_ADDRESSES.items()
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for entry in report["strings"]:
        print("RESPAWN_STRING %s %r xrefs=%d" % (entry["address"], entry["value"], len(entry["references"])))
    for label, target in report["known_targets"].items():
        print("RESPAWN_TARGET %s %s %s" % (label, target["function_start"], target["function_name"]))
    for label, entry in report["data_addresses"].items():
        print("RESPAWN_DATA %s %s xrefs=%d" % (label, entry["address"], len(entry["references"])))


try:
    main()
except Exception:
    traceback.print_exc()
    raise
finally:
    idc.qexit(0)
