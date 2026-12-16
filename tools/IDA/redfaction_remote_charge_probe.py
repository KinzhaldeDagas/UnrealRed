import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import idautils
import idc


TARGETS = {
    "weapon_fire": 0x00431FD0,
    "remote_charge_detonate": 0x00437A50,
    "player_weapon_select": 0x004DF180,
    "player_weapon_input": 0x004DF6C0,
    "network_weapon_fire": 0x004A7580,
    "weapon_parser": 0x00508990,
    "projectile_world_contact": 0x0050B590,
    "projectile_collision": 0x0050C340,
    "projectile_lifetime_update": 0x0050D850,
    "weapon_special_id_initializer": 0x0050D2E0,
    "projectile_create": 0x0050EBB0,
    "weapon_is_detonator": 0x00510FA0,
}


DATA_ADDRESSES = {
    "remote_charge_weapon_id": 0x00911C78,
    "remote_charge_detonator_weapon_id": 0x00911C88,
    "projectile_list_head": 0x00911F74,
    "projectile_list_tail": 0x00911F78,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:200000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    if not function:
        return []
    return [
        {
            "address": hex_ea(ea),
            "text": idc.generate_disasm_line(ea, 0) or "",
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


def callees(function):
    if not function:
        return []
    result = []
    seen = set()
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            target_function = ida_funcs.get_func(target_ea)
            if not target_function or target_function.start_ea in seen:
                continue
            seen.add(target_function.start_ea)
            result.append(
                {
                    "reference": hex_ea(ea),
                    "function_start": hex_ea(target_function.start_ea),
                    "function_name": ida_funcs.get_func_name(target_function.start_ea),
                    "pseudocode": decompile(target_function.start_ea),
                }
            )
    return result


def data_references(address):
    result = []
    seen = set()
    for reference_ea in idautils.DataRefsTo(address):
        function = ida_funcs.get_func(reference_ea)
        function_start = function.start_ea if function else idc.BADADDR
        key = (reference_ea, function_start)
        if key in seen:
            continue
        seen.add(key)
        result.append(
            {
                "reference": hex_ea(reference_ea),
                "instruction": idc.generate_disasm_line(reference_ea, 0) or "",
                "function_start": hex_ea(function_start) if function else "",
                "function_name": ida_funcs.get_func_name(function_start) if function else "",
                "pseudocode": decompile(function_start) if function else "",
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
            "callers": callers(start),
            "callees": callees(function),
        }

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": targets,
        "data_xrefs": {
            label: {
                "address": hex_ea(address),
                "references": data_references(address),
            }
            for label, address in DATA_ADDRESSES.items()
        },
        "decoded_constants": {
            "weapon_record_stride": 1360,
            "weapon_flags_offset": 612,
            "remote_charge_flag": "0x00000040",
            "detonator_flag": "0x00040000",
            "sticky_flag": "0x01000000",
            "projectile_weapon_definition_offset": 660,
            "projectile_weapon_id_offset": 664,
            "projectile_remaining_lifetime_offset": 668,
            "projectile_owner_handle_offset": 48,
            "projectile_runtime_flags_offset": 680,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_REMOTE_CHARGE=%s address=%s callers=%d callees=%d"
            % (label, target["address"], len(target["callers"]), len(target["callees"]))
        )
    for label, entry in report["data_xrefs"].items():
        print("%s %s xrefs=%d" % (label, entry["address"], len(entry["references"])))


try:
    main()
except Exception:
    traceback.print_exc()
    raise
finally:
    idc.qexit(0)
