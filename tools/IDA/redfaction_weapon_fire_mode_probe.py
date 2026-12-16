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
    "player_weapon_input": 0x004DF6C0,
    "weapon_fire_wait": 0x00510280,
    "weapon_mode_510240": 0x00510240,
    "weapon_mode_5103A0": 0x005103A0,
    "weapon_mode_510630": 0x00510630,
    "weapon_mode_510960": 0x00510960,
    "weapon_mode_510FA0": 0x00510FA0,
    "weapon_mode_511020": 0x00511020,
    "weapon_mode_511040": 0x00511040,
    "weapon_mode_511260": 0x00511260,
    "weapon_mode_5112A0": 0x005112A0,
    "weapon_mode_5119F0": 0x005119F0,
    "weapon_mode_511A50": 0x00511A50,
    "weapon_mode_511A90": 0x00511A90,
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

    helper_functions = []
    for function_ea in idautils.Functions(0x0050F000, 0x00512000):
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        pseudocode = decompile(function.start_ea)
        if not any(
            token in pseudocode
            for token in (
                "dword_912264",
                "dword_912268",
                "+ 153)",
                "+ 154)",
                "+ 612",
                "+ 616",
            )
        ):
            continue
        helper_functions.append(
            {
                "function_start": hex_ea(function.start_ea),
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": pseudocode,
                "disassembly": disassembly(function),
            }
        )

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "targets": targets,
                "weapon_flag_helpers": helper_functions,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_WEAPON_MODE=%s address=%s callers=%d"
            % (label, target["address"], len(target["callers"]))
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
