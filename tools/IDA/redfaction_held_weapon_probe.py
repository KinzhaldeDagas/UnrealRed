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
    "held_weapon_transform": 0x00420020,
    "held_weapon_update": 0x00421480,
    "entity_frame_update": 0x004275B0,
    "weapon_grip_lookup": 0x00510000,
    "weapon_mesh_lookup": 0x0050FFA0,
    "model_prop_world_transform": 0x005651D0,
    "vector_copy": 0x0040CDF0,
    "vector_subtract": 0x0040CF10,
    "matrix_identity": 0x0055A710,
    "matrix_transpose_or_inverse": 0x0040D520,
    "vector_negate": 0x0041C860,
}

STRING_LITERALS = (
    "primary_weapon_",
    "secondary_weapon_",
    "grip_1",
    "hand_right",
)


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:200000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function_ea):
    function = ida_funcs.get_func(function_ea)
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


def function_record(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return None

    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append({
                "call_site": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea),
                "function_name": ida_funcs.get_func_name(caller.start_ea),
            })

    callees = []
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                callees.append({
                    "call_site": hex_ea(ea),
                    "function_start": hex_ea(callee.start_ea),
                    "function_name": ida_funcs.get_func_name(callee.start_ea),
                })

    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "disassembly": disassembly(function.start_ea),
        "callers": callers,
        "callees": callees,
    }


def matching_string_references():
    records = []
    expected = {value.lower() for value in STRING_LITERALS}
    for string in idautils.Strings():
        value = str(string)
        if value.lower() not in expected:
            continue
        references = []
        for reference_ea in sorted(set(idautils.DataRefsTo(string.ea))):
            function = ida_funcs.get_func(reference_ea)
            references.append({
                "address": hex_ea(reference_ea),
                "function_start": hex_ea(function.start_ea) if function else "",
                "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
            })
        records.append({
            "value": value,
            "address": hex_ea(string.ea),
            "references": references,
        })
    return records


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": {
            label: function_record(address)
            for label, address in TARGETS.items()
        },
        "string_references": matching_string_references(),
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_HELD_WEAPON targets=%d strings=%d" % (
        len(report["targets"]),
        len(report["string_references"]),
    ))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
