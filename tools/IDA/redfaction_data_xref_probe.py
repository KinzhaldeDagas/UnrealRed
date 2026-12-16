import json
import os
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import idaapi
import idautils
import idc


DATA_RANGES = {
    "item_records": (0x006F9130, 80),
    "ammo_records": (0x00911488, 20),
    "weapon_records": (0x00912000, 1360),
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:40000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_range_references(start_ea, size):
    references_by_function = {}
    for data_ea in range(start_ea, start_ea + size):
        for xref_ea in idautils.DataRefsTo(data_ea):
            function = ida_funcs.get_func(xref_ea)
            if not function:
                continue
            references_by_function.setdefault(function.start_ea, []).append(
                {
                    "instruction": hex_ea(xref_ea),
                    "data": hex_ea(data_ea),
                    "offset": data_ea - start_ea,
                }
            )
    return references_by_function


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)

    ida_auto.auto_wait()
    hexrays_available = ida_hexrays.init_hexrays_plugin()

    references_by_range = {}
    all_function_addresses = set()
    for label, (start_ea, size) in DATA_RANGES.items():
        references = collect_range_references(start_ea, size)
        references_by_range[label] = references
        all_function_addresses.update(references)

    functions = []
    for function_ea in sorted(all_function_addresses):
        function = ida_funcs.get_func(function_ea)
        touched_ranges = [
            label
            for label, references in references_by_range.items()
            if function_ea in references
        ]
        functions.append(
            {
                "start": hex_ea(function.start_ea),
                "end": hex_ea(function.end_ea),
                "name": ida_funcs.get_func_name(function.start_ea),
                "touched_ranges": touched_ranges,
                "references": {
                    label: references_by_range[label].get(function_ea, [])
                    for label in touched_ranges
                },
                "pseudocode": (
                    decompile(function.start_ea)
                    if hexrays_available
                    else ""
                ),
            }
        )

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "hexrays_available": bool(hexrays_available),
                "ranges": {
                    label: {
                        "start": hex_ea(start_ea),
                        "size": size,
                        "function_count": len(references_by_range[label]),
                    }
                    for label, (start_ea, size) in DATA_RANGES.items()
                },
                "functions": functions,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    for label, references in references_by_range.items():
        print(
            "UNREALRED_IDA_DATA_RANGE=%s functions=%d"
            % (label, len(references))
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
