import json
import os
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


TARGETS = {
    "inventory_add_weapon": 0x00403AB0,
    "inventory_has_weapon": 0x00403D00,
    "weapon_loaded_ammo": 0x00436310,
    "weapon_clip_is_full": 0x004363F0,
    "weapon_add_reserve": 0x004365F0,
    "weapon_action_blocks_reload": 0x00436A80,
    "weapon_reload_entry": 0x00431790,
    "weapon_reload_active": 0x00431740,
    "weapon_fire_ammo_decrement": 0x00431EF0,
    "weapon_empty_clip": 0x00431DF0,
    "weapon_reload_can_start": 0x004387E0,
    "weapon_reload_start_a": 0x00438820,
    "weapon_reload_start_b": 0x00438940,
    "weapon_reserve_ammo": 0x004391D0,
    "weapon_reload_update": 0x00421180,
    "weapon_reload_event_setup": 0x00421480,
    "weapon_fire_consume": 0x0043B2D0,
    "weapon_fire_gate": 0x00422270,
    "player_fire_input": 0x004DF6C0,
    "event_delay_accumulate": 0x0055EF80,
    "event_handle_clear": 0x0055F020,
    "event_handle_ready": 0x0055F040,
    "event_elapsed_milliseconds": 0x0055F140,
    "entity_has_local_player_state": 0x00438AC0,
    "entity_uses_inventory_ammo": 0x004BB430,
    "model_animation_duration": 0x00564FE0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:50000] if result else ""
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
        if not function:
            continue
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
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_WEAPON_INVENTORY=%s address=%s callers=%d"
            % (label, target["address"], len(target["callers"]))
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
