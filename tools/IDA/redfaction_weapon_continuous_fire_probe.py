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
    "continuous_is_active": 0x00422270,
    "continuous_start_or_sustain": 0x004222C0,
    "continuous_auxiliary_update": 0x004227E0,
    "continuous_stop": 0x00422A40,
    "weapon_fire": 0x00431FD0,
    "player_weapon_input": 0x004DF6C0,
    "entity_mode_40D0F0": 0x0040D0F0,
    "entity_mode_40D2C0": 0x0040D2C0,
    "timer_reset_55F020": 0x0055F020,
    "wait_exact_55EF80": 0x0055EF80,
    "wait_random_55EFF0": 0x0055EFF0,
    "sound_is_playing": 0x00568970,
    "sound_stop": 0x00568700,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:150000] if result else ""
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
            "callees": callees(function),
        }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "targets": targets,
                "weapon_record": {
                    "stride": 1360,
                    "launch_sound": 352,
                    "alt_launch_sound": 356,
                    "start_sound": 508,
                    "start_delay_seconds": 512,
                    "stop_sound": 516,
                },
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_WEAPON_CONTINUOUS=%s address=%s callers=%d"
            % (label, target["address"], len(target["callers"]))
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
