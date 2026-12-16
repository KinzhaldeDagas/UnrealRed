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
    "foley_table_load": 0x00446A10,
    "foley_sound_set_parser": 0x00446AF0,
    "sound_definition_parser": 0x00446960,
    "direct_foley_sound_parser": 0x00446750,
    "foley_sound_set_lookup": 0x00446EE0,
    "foley_variant_select": 0x00447010,
    "vclip_definition_parser": 0x00506AF0,
    "vclip_dispatch": 0x00506E20,
    "weapon_impact_vclip_dispatch": 0x00510670,
    "positioned_sound_parameters": 0x00568300,
    "positioned_sound_play": 0x00568250,
}

STRING_LITERALS = (
    "$Foley Sound:",
    "$Sounds:",
    "$Sound:",
    "foley.tbl",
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
            callers.append(
                {
                    "call_site": hex_ea(reference_ea),
                    "function_start": hex_ea(caller.start_ea),
                    "function_name": ida_funcs.get_func_name(caller.start_ea),
                }
            )
    callees = []
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                callees.append(
                    {
                        "call_site": hex_ea(ea),
                        "function_start": hex_ea(callee.start_ea),
                        "function_name": ida_funcs.get_func_name(callee.start_ea),
                    }
                )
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
            references.append(
                {
                    "address": hex_ea(reference_ea),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
                }
            )
        records.append(
            {
                "value": value,
                "address": hex_ea(string.ea),
                "references": references,
            }
        )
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
        "decoded_contract": {
            "vclip_stride_bytes": 224,
            "vclip_foley_set_index_offset": 44,
            "missing_foley_set_index": -1,
            "impact_dispatch_enables_foley": True,
            "impact_playback_gain": 1.0,
            "impact_playback_rolloff": 1.0,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_IMPACT_FOLEY targets=%d strings=%d" % (
        len(report["targets"]),
        len(report["string_references"]),
    ))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
