import json
import os
import sys
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import ida_ida
import ida_kernwin
import ida_nalt
import ida_segment
import idaapi
import idautils
import idc


MATCH_TERMS = (
    "tables.vpp",
    "weapon",
    "ammo",
    ".tbl",
    ".rfa",
    ".v3m",
    ".vcm",
    ".v3c",
    "rf.exe",
    "red faction launcher",
    "updatelauncher.exe",
)


def hex_ea(ea):
    return "0x%08X" % ea


def collect_imports():
    imports = []

    def import_callback(ea, name, ordinal):
        imports.append(
            {
                "address": hex_ea(ea),
                "name": name or "",
                "ordinal": ordinal,
            }
        )
        return True

    for module_index in range(ida_nalt.get_import_module_qty()):
        module_name = ida_nalt.get_import_module_name(module_index) or ""
        module_imports = []
        imports = module_imports
        ida_nalt.enum_import_names(module_index, import_callback)
        yield {
            "module": module_name,
            "symbols": module_imports,
        }


def collect_segments():
    segments = []
    for start_ea in idautils.Segments():
        segment = ida_segment.getseg(start_ea)
        if not segment:
            continue
        segments.append(
            {
                "name": ida_segment.get_segm_name(segment),
                "start": hex_ea(segment.start_ea),
                "end": hex_ea(segment.end_ea),
                "permissions": segment.perm,
            }
        )
    return segments


def decompile_function(function_ea):
    try:
        pseudocode = ida_hexrays.decompile(function_ea)
        if not pseudocode:
            return ""
        return str(pseudocode)[:12000]
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_matching_strings():
    matches = []
    function_addresses = set()
    strings = idautils.Strings()
    strings.setup(strtypes=[ida_nalt.STRTYPE_C, ida_nalt.STRTYPE_C_16])

    for string_item in strings:
        value = str(string_item)
        lower_value = value.lower()
        matched_terms = [term for term in MATCH_TERMS if term in lower_value]
        if not matched_terms:
            continue

        references = []
        for xref in idautils.XrefsTo(string_item.ea):
            function = ida_funcs.get_func(xref.frm)
            function_start = function.start_ea if function else idaapi.BADADDR
            if function:
                function_addresses.add(function_start)
            references.append(
                {
                    "from": hex_ea(xref.frm),
                    "function_start": (
                        hex_ea(function_start)
                        if function_start != idaapi.BADADDR
                        else ""
                    ),
                    "function_name": (
                        ida_funcs.get_func_name(function_start)
                        if function_start != idaapi.BADADDR
                        else ""
                    ),
                    "type": xref.type,
                }
            )

        matches.append(
            {
                "address": hex_ea(string_item.ea),
                "value": value,
                "matched_terms": matched_terms,
                "references": references,
            }
        )

    return matches, sorted(function_addresses)


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)

    ida_auto.auto_wait()

    matching_strings, referenced_functions = collect_matching_strings()
    hexrays_available = ida_hexrays.init_hexrays_plugin()
    function_reports = []
    for function_ea in referenced_functions[:64]:
        function_reports.append(
            {
                "start": hex_ea(function_ea),
                "end": hex_ea(ida_funcs.get_func(function_ea).end_ea),
                "name": ida_funcs.get_func_name(function_ea),
                "pseudocode": (
                    decompile_function(function_ea)
                    if hexrays_available
                    else ""
                ),
            }
        )

    report = {
        "input_file": ida_nalt.get_input_file_path(),
        "idb_path": idc.get_idb_path(),
        "processor": ida_ida.inf_get_procname(),
        "is_64bit": ida_ida.inf_is_64bit(),
        "image_base": hex_ea(ida_nalt.get_imagebase()),
        "entry_point": hex_ea(ida_ida.inf_get_start_ea()),
        "function_count": sum(1 for _ in idautils.Functions()),
        "hexrays_available": bool(hexrays_available),
        "segments": collect_segments(),
        "imports": list(collect_imports()),
        "matching_strings": matching_strings,
        "referenced_functions": function_reports,
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_REPORT=%s" % report_path)
    print("UNREALRED_IDA_MATCHES=%d" % len(matching_strings))
    print("UNREALRED_IDA_REFERENCED_FUNCTIONS=%d" % len(referenced_functions))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
