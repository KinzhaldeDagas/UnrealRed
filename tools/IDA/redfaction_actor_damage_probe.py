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
    "entity_event_apply": 0x004780B0,
    "entity_damage_apply": 0x004BB070,
    "character_damage_apply": 0x00421BA0,
    "character_damage_reaction": 0x00420B40,
    "character_damage_over_five": 0x00435D80,
    "radial_damage_entity": 0x004BAD10,
    "projectile_direct_damage": 0x00484E60,
    "radial_damage": 0x004BAA30,
    "weapon_projectile_contact": 0x0050B590,
    "weapon_projectile_lifetime": 0x0050D850,
    "weapon_single_player_values": 0x005085B0,
    "weapon_multiplayer_values": 0x005086D0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:80000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def callers(target_ea):
    result = []
    seen = set()
    for call_ea in idautils.CodeRefsTo(target_ea, False):
        function = ida_funcs.get_func(call_ea)
        if not function or function.start_ea in seen:
            continue
        seen.add(function.start_ea)
        result.append(
            {
                "address": hex_ea(function.start_ea),
                "name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": decompile(function.start_ea),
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
        targets[label] = {
            "address": hex_ea(address),
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "pseudocode": decompile(function.start_ea) if function else "",
            "callers": callers(address),
        }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump({"idb_path": idc.get_idb_path(), "targets": targets}, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print("UNREALRED_IDA_ACTOR_DAMAGE=%s address=%s callers=%d" % (label, target["address"], len(target["callers"])))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
