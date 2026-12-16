import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_ua
import idautils
import idc


TARGETS = {
    "weapon_table_parser": 0x00508990,
    "fpgun_asset_initialize": 0x004E6880,
    "vmesh_wrapper_loader": 0x005641A0,
    "vmesh_wrapper_factory": 0x00561DE0,
    "type3_payload_factory": 0x005CA330,
}

DISPLACEMENTS = {
    "spark_vfx_name_0x4f8": 0x4F8,
    "spark_vfx_wrapper_0x500": 0x500,
    "spark_fp_tag_0x504": 0x504,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:200000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(target_ea):
    function = ida_funcs.get_func(target_ea)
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

    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "callers": callers,
    }


def scan_direct_displacement(displacement):
    functions = {}
    for segment_start in idautils.Segments():
        for ea in idautils.Heads(segment_start, idc.get_segm_end(segment_start)):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            for operand_index in range(8):
                operand_type = idc.get_operand_type(ea, operand_index)
                if operand_type == 0:
                    break
                if operand_type not in (ida_ua.o_mem, ida_ua.o_displ):
                    continue
                if idc.get_operand_value(ea, operand_index) != displacement:
                    continue
                function = ida_funcs.get_func(ea)
                if not function:
                    continue
                record = functions.setdefault(function.start_ea, {
                    "start": hex_ea(function.start_ea),
                    "end": hex_ea(function.end_ea),
                    "name": ida_funcs.get_func_name(function.start_ea),
                    "hits": [],
                })
                record["hits"].append({
                    "address": hex_ea(ea),
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                    "operand": operand_index,
                })
    for function_ea, record in functions.items():
        record["pseudocode"] = decompile(function_ea)
    return [functions[ea] for ea in sorted(functions)]


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
        "direct_displacements": {
            label: scan_direct_displacement(value)
            for label, value in DISPLACEMENTS.items()
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_SPARK_VFX targets=%d displacements=%d" % (
        len(TARGETS), len(DISPLACEMENTS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
