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
    "inventory_add_weapon": 0x00403AB0,
    "ai_exhausted_weapon_switch": 0x004014F0,
    "standalone_ai_default_weapon_switch": 0x00431DF0,
    "weapon_reload_entry": 0x00431790,
    "weapon_reload_update": 0x00421180,
    "weapon_clip_eject_presentation": 0x00421480,
    "fpgun_clip_eject_prop_index": 0x00510B50,
    "weapon_clip_decrement": 0x00431EF0,
    "entity_weapon_update": 0x004275B0,
    "continuous_start_or_sustain": 0x004222C0,
    "continuous_stop": 0x00422A40,
    "player_weapon_frame_update": 0x004E1850,
    "player_first_person_weapon_update": 0x004E7A10,
    "player_first_person_fire": 0x004E6E30,
    "player_first_person_reload": 0x004E6FE0,
    "weapon_is_riot_stick": 0x00511020,
    "weapon_is_flame": 0x00511040,
}

DISPLACEMENTS = {
    "weapon_clip_drain_time": 0x90,
    "weapon_reload_zero_drain": 0x4DC,
    "weapon_clip_eject_pause": 0x4D4,
    "player_clip_drain_timer": 0xF90,
    "entity_reload_zero_timer": 0x13A4,
    "entity_reload_commit_timer": 0x139C,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:100000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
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


def callers(target_ea):
    result = []
    seen = set()
    for reference_ea in idautils.CodeRefsTo(target_ea, False):
        function = ida_funcs.get_func(reference_ea)
        if not function or function.start_ea in seen:
            continue
        seen.add(function.start_ea)
        result.append(
            {
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(function.start_ea),
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": decompile(function.start_ea),
            }
        )
    return result


def displacement_hits():
    result = {label: [] for label in DISPLACEMENTS}
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        for ea in idautils.FuncItems(function.start_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            for operand_index in range(2):
                operand_type = idc.get_operand_type(ea, operand_index)
                if operand_type not in (idc.o_displ, idc.o_mem):
                    continue
                operand_value = idc.get_operand_value(ea, operand_index)
                for label, displacement in DISPLACEMENTS.items():
                    if operand_value != displacement:
                        continue
                    result[label].append(
                        {
                            "address": hex_ea(ea),
                            "function_start": hex_ea(function.start_ea),
                            "function_name": ida_funcs.get_func_name(function.start_ea),
                            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                        }
                    )
    return result


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    targets = {}
    for label, address in TARGETS.items():
        function = ida_funcs.get_func(address)
        start = function.start_ea if function else address
        targets[label] = {
            "address": hex_ea(address),
            "function_start": hex_ea(start) if function else "",
            "function_name": ida_funcs.get_func_name(start) if function else "",
            "pseudocode": decompile(start) if function else "",
            "disassembly": disassembly(function),
            "callers": callers(address),
        }

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": targets,
        "displacement_hits": displacement_hits(),
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_AMMO_SPECIAL=%s address=%s callers=%d"
            % (label, target["address"], len(target["callers"]))
        )
    for label, hits in report["displacement_hits"].items():
        print("UNREALRED_IDA_AMMO_DISPLACEMENT=%s hits=%d" % (label, len(hits)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
