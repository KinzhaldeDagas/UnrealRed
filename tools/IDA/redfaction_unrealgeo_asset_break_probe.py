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
    "clutter_table_load": 0x00413CF0,
    "clutter_table_record_parse": 0x00413DD0,
    "clutter_damage_apply": 0x00414EF0,
    "clutter_update_and_death": 0x00414950,
    "clutter_create": 0x00415190,
    "clutter_class_resolve": 0x00415BD0,
    "clutter_authored_debris_spawn": 0x00419200,
    "clutter_remove": 0x004BCFD0,
    "clutter_explosion_spawn": 0x00448DC0,
    "table_flag_list_parse": 0x0057A720,
    "central_damage_dispatch": 0x004BB070,
    "radial_damage": 0x004BAA30,
    "radial_damage_visitor": 0x004BAD10,
}

DESTRUCTION_STRING_PARTS = (
    "$Debris Filename",
    "$Corpse Class Name",
    "$Debris Sound Set",
    "$Debris Velocity",
    "$Explode Anim",
    "$Explode Damage",
    "shatters",
)

CLUTTER_FLAG_TABLE = 0x006612AC
CLUTTER_FLAG_COUNT = 9


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:120000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_summary(function_ea, include_pseudocode=True):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {
            "address": hex_ea(function_ea),
            "name": "",
            "pseudocode": "",
            "callers": [],
            "callees": [],
        }

    callers = {}
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.setdefault(caller.start_ea, []).append(reference_ea)

    callees = {}
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                callees.setdefault(callee.start_ea, []).append(item_ea)

    return {
        "address": hex_ea(function.start_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea) if include_pseudocode else "",
        "callers": [
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "call_sites": [hex_ea(site) for site in sites],
            }
            for ea, sites in sorted(callers.items())
        ],
        "callees": [
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "call_sites": [hex_ea(site) for site in sites],
                "pseudocode": decompile(ea),
            }
            for ea, sites in sorted(callees.items())
        ],
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
            }
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
    }


def collect_destruction_strings():
    matches = []
    for string in idautils.Strings():
        value = str(string)
        if not any(part.lower() in value.lower() for part in DESTRUCTION_STRING_PARTS):
            continue

        references = []
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            references.append(
                {
                    "reference": hex_ea(reference_ea),
                    "function_address": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                    "pseudocode": decompile(function.start_ea) if function else "",
                }
            )
        matches.append(
            {
                "address": hex_ea(string.ea),
                "value": value,
                "references": references,
            }
        )
    return matches


def collect_clutter_flags():
    flags = []
    for index in range(CLUTTER_FLAG_COUNT):
        entry_ea = CLUTTER_FLAG_TABLE + index * 4
        name_ea = ida_bytes.get_dword(entry_ea)
        name_bytes = idc.get_strlit_contents(name_ea, -1, idc.STRTYPE_C)
        flags.append(
            {
                "index": index,
                "entry_address": hex_ea(entry_ea),
                "name_address": hex_ea(name_ea),
                "name": name_bytes.decode("ascii", errors="replace") if name_bytes else "",
                "value": 1 << index,
            }
        )
    return flags


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    targets = {
        label: function_summary(address)
        for label, address in TARGETS.items()
    }
    destruction_strings = collect_destruction_strings()
    clutter_flags = collect_clutter_flags()

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "targets": targets,
                "destruction_strings": destruction_strings,
                "clutter_flags": clutter_flags,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    print(
        "UNREALRED_IDA_ASSET_BREAK targets=%d strings=%d flags=%d"
        % (len(targets), len(destruction_strings), len(clutter_flags))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
