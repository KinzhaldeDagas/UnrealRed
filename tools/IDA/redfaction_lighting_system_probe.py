import json
import os
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import ida_lines
import ida_ua
import idautils
import idc


TARGETS = {
    "scalar_trig_helper_variant": 0x0040CFF0,
    "scalar_trig_core_variant": 0x0040D010,
    "scalar_trig_helper": 0x004108A0,
    "scalar_trig_core": 0x004108C0,
    "scalar_maximum": 0x0040D600,
    "current_plane_distance": 0x0041CB40,
    "rfl_light_runtime_initialize": 0x0047B080,
    "rfl_light_changing_update": 0x0047B540,
    "rfl_light_runtime_enable": 0x0047B7A0,
    "rfl_light_allocate_record": 0x0047B440,
    "level_light_update_manager": 0x00444D30,
    "point_receiver_intersection": 0x00526100,
    "spot_receiver_intersection": 0x005261B0,
    "tube_receiver_intersection": 0x00526250,
    "renderer_light_spatial_remove": 0x00526630,
    "renderer_light_spatial_system_reset": 0x005265A0,
    "renderer_light_spatial_update": 0x00526820,
    "renderer_light_spatial_insert": 0x005268F0,
    "renderer_light_handle_resolve": 0x00527320,
    "renderer_light_allocate": 0x00527340,
    "renderer_point_light_create": 0x00527470,
    "renderer_spot_light_create": 0x00527560,
    "renderer_tube_light_create": 0x00527670,
    "renderer_light_release": 0x005277A0,
    "renderer_light_enable": 0x005279D0,
    "renderer_light_color_update": 0x00527AF0,
    "renderer_spot_cone_update": 0x00527C70,
    "renderer_disable_world_lighting": 0x0052A9B0,
    "renderer_enable_world_lighting": 0x0052A9C0,
    "renderer_set_category_one_allowed": 0x0052A9D0,
    "renderer_world_lighting_enabled": 0x0052A9E0,
    "renderer_light_query_cache": 0x00527EB0,
    "renderer_light_spatial_query": 0x00528140,
    "renderer_active_lights_variant_a": 0x00528360,
    "renderer_active_lights_variant_b": 0x00528680,
    "renderer_active_lights_world": 0x00528930,
    "renderer_active_lights_unbounded": 0x00528C40,
    "renderer_nonworld_point_spot_contribution": 0x005297F0,
    "renderer_nonworld_tube_contribution": 0x0052A1E0,
    "nonworld_attenuation_linear": 0x00528D80,
    "nonworld_attenuation_square": 0x00528DA0,
    "nonworld_attenuation_cosine": 0x00528DD0,
    "nonworld_attenuation_square_root": 0x00528E10,
    "polygon_plane_activate": 0x0055C050,
    "sphere_frustum_intersection": 0x0056AF30,
    "segment_frustum_intersection": 0x0056C450,
    "world_dynamic_light_pass": 0x005E7890,
}

GLOBALS = {
    "renderer_light_change_serial": 0x00D035E0,
    "renderer_light_object_count": 0x00D035E4,
    "world_active_light_count": 0x00D035E8,
    "world_light_selection_suppressed": 0x00663B0C,
    "world_light_category_one_allowed": 0x00663B10,
    "world_light_rendering_enabled": 0x00663B14,
}

FIELD_SCAN_RANGES = {
    "rfl_runtime_object": {
        "start": 0x0047A000,
        "end": 0x0047C000,
        "offsets": [0x60, 0x64, 0x84, 0x85, 0x86, 0x87, 0x90, 0x91, 0x94],
    },
    "renderer_light_object": {
        "start": 0x00526000,
        "end": 0x0052B000,
        "offsets": [0x38, 0x4C, 0x4D, 0x4E, 0x50, 0x54],
    },
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:80000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    if not function:
        return []
    return [
        {
            "address": hex_ea(item_ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
        }
        for item_ea in idautils.FuncItems(function.start_ea)
    ]


def calls_from(function):
    calls = []
    if not function:
        return calls
    seen = set()
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target_function = ida_funcs.get_func(target_ea)
            if not target_function:
                continue
            key = (item_ea, target_function.start_ea)
            if key in seen:
                continue
            seen.add(key)
            calls.append(
                {
                    "call_site": hex_ea(item_ea),
                    "target": hex_ea(target_function.start_ea),
                    "target_name": ida_funcs.get_func_name(target_function.start_ea),
                }
            )
    return calls


def callers_of(function_ea):
    records = []
    for call_ea in idautils.CodeRefsTo(function_ea, False):
        caller = ida_funcs.get_func(call_ea)
        if caller:
            records.append(
                {
                    "call_site": hex_ea(call_ea),
                    "function_start": hex_ea(caller.start_ea),
                    "function_name": ida_funcs.get_func_name(caller.start_ea),
                }
            )
    return records


def function_record(function_ea, include_body=True):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {"address": hex_ea(function_ea), "missing": True}
    return {
        "address": hex_ea(function_ea),
        "function_start": hex_ea(function.start_ea),
        "function_name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea) if include_body else "",
        "disassembly": disassembly(function) if include_body else [],
        "calls": calls_from(function),
        "callers": callers_of(function.start_ea),
    }


def global_references(global_ea):
    records = []
    for reference_ea in idautils.DataRefsTo(global_ea):
        function = ida_funcs.get_func(reference_ea)
        records.append(
            {
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(function.start_ea) if function else "",
                "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
            }
        )
    return records


def displacement_value(operand):
    value = int(operand.addr) & 0xFFFFFFFF
    return value - 0x100000000 if value & 0x80000000 else value


def scan_structure_fields(specification):
    wanted_offsets = set(specification["offsets"])
    records = []
    seen = set()
    for function_ea in idautils.Functions(specification["start"], specification["end"]):
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        for item_ea in idautils.FuncItems(function.start_ea):
            instruction = ida_ua.insn_t()
            if not ida_ua.decode_insn(instruction, item_ea):
                continue
            matched_offsets = []
            for operand_index in range(8):
                operand = instruction.ops[operand_index]
                if operand.type == ida_ua.o_void:
                    break
                if operand.type != ida_ua.o_displ:
                    continue
                displacement = displacement_value(operand)
                if displacement in wanted_offsets:
                    matched_offsets.append(displacement)
            if not matched_offsets:
                continue
            key = (function.start_ea, item_ea, tuple(sorted(set(matched_offsets))))
            if key in seen:
                continue
            seen.add(key)
            records.append(
                {
                    "address": hex_ea(item_ea),
                    "function_start": hex_ea(function.start_ea),
                    "function_name": ida_funcs.get_func_name(function.start_ea),
                    "offsets": [hex(offset_value) for offset_value in sorted(set(matched_offsets))],
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
                }
            )

    function_addresses = sorted({int(record["function_start"], 16) for record in records})
    return {
        "range": [hex_ea(specification["start"]), hex_ea(specification["end"])],
        "offsets": [hex(offset_value) for offset_value in specification["offsets"]],
        "references": records,
        "functions": {
            hex_ea(function_ea): function_record(function_ea)
            for function_ea in function_addresses
        },
    }


def named_pointer_table(name, count, fallback_ea=None):
    table_ea = idc.get_name_ea_simple(name)
    entries = []
    if table_ea == idc.BADADDR:
        table_ea = fallback_ea if fallback_ea is not None else idc.BADADDR
    if table_ea == idc.BADADDR:
        return {"name": name, "missing": True, "entries": entries}
    for index in range(count):
        pointer_ea = idc.get_wide_dword(table_ea + index * 4)
        function = ida_funcs.get_func(pointer_ea)
        entries.append(
            {
                "index": index,
                "entry_address": hex_ea(table_ea + index * 4),
                "pointer": hex_ea(pointer_ea),
                "function": function_record(function.start_ea) if function else {},
            }
        )
    return {"name": name, "address": hex_ea(table_ea), "entries": entries}


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    hexrays_available = ida_hexrays.init_hexrays_plugin()

    target_records = {
        label: function_record(address)
        for label, address in TARGETS.items()
    }

    related_addresses = set()
    for record in target_records.values():
        for call in record.get("calls", []):
            address = int(call["target"], 16)
            if 0x00520000 <= address < 0x005F0000:
                related_addresses.add(address)

    report = {
        "idb_path": idc.get_idb_path(),
        "hexrays_available": bool(hexrays_available),
        "targets": target_records,
        "related_callees": {
            hex_ea(address): function_record(address)
            for address in sorted(related_addresses)
            if address not in TARGETS.values()
        },
        "globals": {
            label: {
                "address": hex_ea(address),
                "references": global_references(address),
            }
            for label, address in GLOBALS.items()
        },
        "field_scans": {
            label: scan_structure_fields(specification)
            for label, specification in FIELD_SCAN_RANGES.items()
        },
        "attenuation_dispatch": named_pointer_table(
            "rf_nonworld_light_attenuation_functions",
            8,
            0x00663B2C),
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_IDA_LIGHTING_SYSTEM targets=%d related=%d"
        % (len(target_records), len(report["related_callees"]))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
