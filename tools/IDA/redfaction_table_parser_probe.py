import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import idaapi
import idautils
import idc


TARGETS = {
    "table_open": 0x0040F150,
    "table_select_section": 0x0040F020,
    "table_match_token": 0x0040F560,
    "table_context_init": 0x0040ED20,
    "table_context_destroy": 0x0040F2C0,
    "strings_entry_parser": 0x00406D80,
    "weapon_ammo_type_resolver": 0x00507CE0,
    "ammo_table_loader": 0x00507B00,
    "ammo_definition_parser": 0x00507BF0,
    "weapon_mode_value_finalize": 0x005085B0,
    "weapon_multiplayer_value_finalize": 0x005086D0,
    "weapon_definition_finalize": 0x005087F0,
    "weapon_definition_parser": 0x00508990,
    "weapon_table_loader": 0x0050D5B0,
    "weapon_name_resolver": 0x0050FB80,
    "item_definition_parser": 0x00472AC0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def read_string(ea):
    contents = ida_bytes.get_strlit_contents(ea, -1, ida_nalt.STRTYPE_C)
    if contents is None:
        contents = ida_bytes.get_strlit_contents(ea, -1, ida_nalt.STRTYPE_C_16)
        if contents is not None:
            try:
                return contents.decode("utf-16-le", errors="replace")
            except Exception:
                return repr(contents)
    if contents is None:
        return ""
    try:
        return contents.decode("utf-8", errors="replace")
    except Exception:
        return repr(contents)


def collect_function_strings(function):
    strings = []
    seen = set()
    for item_ea in idautils.FuncItems(function.start_ea):
        for data_ea in idautils.DataRefsFrom(item_ea):
            value = read_string(data_ea)
            if not value or data_ea in seen:
                continue
            seen.add(data_ea)
            strings.append(
                {
                    "address": hex_ea(data_ea),
                    "value": value,
                    "referenced_from": hex_ea(item_ea),
                }
            )
    return strings


def collect_disassembly(function):
    lines = []
    for item_ea in idautils.FuncItems(function.start_ea):
        text = idc.generate_disasm_line(item_ea, 0) or ""
        lines.append(
            {
                "address": hex_ea(item_ea),
                "text": ida_lines.tag_remove(text),
            }
        )
        if len(lines) >= 600:
            break
    return lines


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:30000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_callers(target_ea, hexrays_available):
    callers = {}
    for xref in idautils.CodeRefsTo(target_ea, False):
        function = ida_funcs.get_func(xref)
        if not function:
            continue

        entry = callers.setdefault(
            function.start_ea,
            {
                "start": hex_ea(function.start_ea),
                "end": hex_ea(function.end_ea),
                "name": ida_funcs.get_func_name(function.start_ea),
                "call_sites": [],
            },
        )
        entry["call_sites"].append(hex_ea(xref))

    reports = []
    for function_ea in sorted(callers):
        function = ida_funcs.get_func(function_ea)
        entry = callers[function_ea]
        entry["strings"] = collect_function_strings(function)
        entry["disassembly"] = collect_disassembly(function)
        entry["pseudocode"] = (
            decompile(function_ea)
            if hexrays_available
            else ""
        )
        reports.append(entry)
    return reports


def collect_function_report(function, hexrays_available):
    if not function:
        return {}
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "strings": collect_function_strings(function),
        "disassembly": collect_disassembly(function),
        "pseudocode": (
            decompile(function.start_ea)
            if hexrays_available
            else ""
        ),
    }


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
            "function_name": (
                ida_funcs.get_func_name(function.start_ea)
                if function
                else ""
            ),
            "function": collect_function_report(function, hexrays_available),
            "callers": collect_callers(target_ea, hexrays_available),
        }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "hexrays_available": bool(hexrays_available),
                "targets": targets,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_TARGET=%s address=%s callers=%d"
            % (label, target["address"], len(target["callers"]))
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
