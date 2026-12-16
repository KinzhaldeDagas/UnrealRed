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
    "projectile_world_contact_a": 0x0050B4D0,
    "projectile_world_contact_b": 0x0050B590,
    "projectile_collision": 0x0050C340,
    "projectile_lifetime_update": 0x0050D850,
    "projectile_create": 0x0050EBB0,
    "projectile_contact_effect": 0x0050B0D0,
    "projectile_explosion": 0x0050BC70,
    "projectile_finish": 0x0050C0C0,
    "projectile_world_register": 0x004BFCF0,
    "projectile_destroy": 0x004BCFD0,
}

PARSER_STRINGS = (
    "$Flags:",
    "$Flags2:",
    "$Velocity:",
    "$Velocity Multi:",
    "$Lifetime:",
    "$Lifetime Multi:",
    "$Impact Delay:",
    "$Alt Impact Delay:",
    "$Damage Radius:",
    "$Damage Radius Multi:",
    "$Sticky:",
    "gravity",
    "sticky",
    "remote_charge",
)


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:60000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_disassembly(function):
    if not function:
        return []
    return [
        {
            "address": hex_ea(item_ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
        }
        for item_ea in idautils.FuncItems(function.start_ea)
    ]


def collect_callers(target_ea, hexrays_available):
    callers = {}
    for call_ea in idautils.CodeRefsTo(target_ea, False):
        function = ida_funcs.get_func(call_ea)
        if function:
            callers.setdefault(function.start_ea, []).append(call_ea)
    return [
        {
            "start": hex_ea(function_ea),
            "name": ida_funcs.get_func_name(function_ea),
            "call_sites": [hex_ea(call_ea) for call_ea in callers[function_ea]],
            "pseudocode": decompile(function_ea) if hexrays_available else "",
        }
        for function_ea in sorted(callers)
    ]


def find_strings():
    matches = []
    wanted = set(PARSER_STRINGS)
    for string in idautils.Strings():
        value = str(string)
        if value not in wanted:
            continue
        references = []
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            references.append(
                {
                    "address": hex_ea(reference_ea),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                }
            )
        matches.append({"value": value, "address": hex_ea(string.ea), "references": references})
    return matches


def read_c_string(ea):
    if not ea:
        return ""
    value = ida_bytes.get_strlit_contents(ea, -1, idc.STRTYPE_C)
    return value.decode("ascii", errors="replace") if value else ""


def read_flag_table(table_ea, count):
    result = []
    for index in range(count):
        string_ea = ida_bytes.get_dword(table_ea + index * 4)
        result.append(
            {
                "index": index,
                "mask": hex_ea(1 << index),
                "string_address": hex_ea(string_ea),
                "value": read_c_string(string_ea),
            }
        )
    return result


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    hexrays_available = ida_hexrays.init_hexrays_plugin()

    targets = {}
    for label, target_ea in TARGETS.items():
        function = ida_funcs.get_func(target_ea)
        targets[label] = {
            "address": hex_ea(target_ea),
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "pseudocode": decompile(function.start_ea) if function and hexrays_available else "",
            "disassembly": collect_disassembly(function),
            "callers": collect_callers(target_ea, hexrays_available),
        }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "hexrays_available": bool(hexrays_available),
                "targets": targets,
                "parser_strings": find_strings(),
                "weapon_flags": read_flag_table(0x00663A40, 23),
                "weapon_flags2": read_flag_table(0x00663A9C, 11),
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_PROJECTILE=%s address=%s callers=%d"
            % (label, target["address"], len(target["callers"]))
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
