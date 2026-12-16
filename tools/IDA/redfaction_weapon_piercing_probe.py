import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_ua
import idautils
import idc


DISPLACEMENTS = {0x27C: "piercing_power", 0x280: "ricochet_angle_log"}
TARGETS = {
    "weapon_parser": 0x00508990,
    "impact_decal": 0x0050BD40,
    "impact_dispatch": 0x0050C0C0,
    "liquid_projectile_contact": 0x0050B4D0,
    "projectile_world_response": 0x0050B590,
    "weapon_fire": 0x00431FD0,
    "vector_contact_metric": 0x0040D110,
    "solid_traversal": 0x004CFA50,
    "ricochet_direction_perturbation": 0x005597C0,
    "random_unit_vector": 0x0055A710,
    "perturb_add_scaled": 0x0055C050,
    "perturb_scale": 0x00559730,
    "normalize_vector": 0x00559540,
    "random_range": 0x005677D0,
    "random_unit": 0x00567730,
    "basis_cross": 0x00410810,
    "ricochet_radial_transform_inner": 0x0040D010,
    "ricochet_azimuth_x_transform_inner": 0x004108C0,
    "ricochet_azimuth_y_transform_inner": 0x00410900,
    "ricochet_angle_transform_inner": 0x004108C0,
    "projectile_spawn": 0x0050EBB0,
    "projectile_penetration": 0x00511D90,
    "projectile_world_contact": 0x00511E80,
    "projectile_ricochet": 0x00511FF0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:120000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_export(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {"address": hex_ea(ea), "function_start": "", "pseudocode": ""}
    callers = []
    for reference in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference)
        if caller:
            callers.append({
                "reference": hex_ea(reference),
                "function_start": hex_ea(caller.start_ea),
                "function_name": ida_funcs.get_func_name(caller.start_ea),
                "pseudocode": decompile(caller.start_ea),
            })
    disassembly = []
    for item_ea in idautils.FuncItems(function.start_ea):
        if ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
            disassembly.append({
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            })
    return {
        "address": hex_ea(ea),
        "function_start": hex_ea(function.start_ea),
        "function_name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "callers": callers,
        "disassembly": disassembly,
    }


def displacement_references():
    grouped = {}
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        hits = []
        for ea in idautils.FuncItems(function.start_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            instruction = ida_ua.insn_t()
            if ida_ua.decode_insn(instruction, ea) <= 0:
                continue
            for index in range(8):
                operand = instruction.ops[index]
                if operand.type == ida_ua.o_void:
                    break
                displacement = operand.addr & 0xFFFFFFFF
                if operand.type == ida_ua.o_displ and displacement in DISPLACEMENTS:
                    hits.append({
                        "address": hex_ea(ea),
                        "field": DISPLACEMENTS[displacement],
                        "operand": index,
                        "instruction": idc.generate_disasm_line(ea, 0) or "",
                    })
        if hits:
            grouped[hex_ea(function.start_ea)] = {
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "hits": hits,
                "pseudocode": decompile(function.start_ea),
            }
    return grouped


def data_references(ea):
    references = []
    seen_functions = set()
    for reference in idautils.DataRefsTo(ea):
        function = ida_funcs.get_func(reference)
        item = {
            "reference": hex_ea(reference),
            "instruction": idc.generate_disasm_line(reference, 0) or "",
        }
        if function:
            item["function_start"] = hex_ea(function.start_ea)
            item["function_name"] = ida_funcs.get_func_name(function.start_ea)
            if function.start_ea not in seen_functions:
                item["pseudocode"] = decompile(function.start_ea)
                seen_functions.add(function.start_ea)
        references.append(item)
    return references


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    report = {
        "idb_path": idc.get_idb_path(),
        "targets": {name: function_export(ea) for name, ea in TARGETS.items()},
        "ricochet_angle_transform": function_export(idc.get_operand_value(0x0050A9CE, 0)),
        "ricochet_radial_transform": function_export(idc.get_operand_value(0x0055977C, 0)),
        "ricochet_azimuth_x_transform": function_export(idc.get_operand_value(0x0055978E, 0)),
        "ricochet_azimuth_y_transform": function_export(idc.get_operand_value(0x005597A5, 0)),
        "bullet_splash_references": data_references(0x0090B82C),
        "field_displacement_references": displacement_references(),
    }
    with open(report_path, "w", encoding="utf-8") as output:
        json.dump(report, output, indent=2, sort_keys=True)
    print("UNREALRED_IDA_PIERCING_REFERENCE_FUNCTIONS=%d" % len(report["field_displacement_references"]))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
