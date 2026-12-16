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
    "weapon_spread_select": 0x0043C3F0,
    "direction_perturb": 0x005597C0,
    "weapon_damage_type_resolve": 0x004BCFF0,
    "projectile_character_contact": 0x004905B0,
    "weapon_spread_value": 0x005102E0,
    "matrix_identity": 0x0055A710,
    "direction_to_matrix": 0x0055C050,
    "matrix_rotate": 0x00559730,
    "matrix_apply": 0x00559540,
    "random_unit": 0x00567730,
    "random_range": 0x005677D0,
    "spread_radial_math": 0x0040CFF0,
    "spread_azimuth_x_math": 0x004108A0,
    "spread_azimuth_y_math": 0x004108E0,
    "spread_radial_math_body": 0x0040D010,
    "spread_azimuth_x_math_body": 0x004108C0,
    "spread_azimuth_y_math_body": 0x00410900,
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
    lines = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        instruction = {"address": hex_ea(ea), "text": idc.generate_disasm_line(ea, 0) or ""}
        if idc.print_insn_mnem(ea).lower() == "call":
            instruction["call_target"] = hex_ea(idc.get_operand_value(ea, 0))
        lines.append(instruction)
    return lines[:5000]


def references(target_ea, code_only):
    result = []
    seen = set()
    refs = idautils.CodeRefsTo(target_ea, False) if code_only else idautils.DataRefsTo(target_ea)
    for ref_ea in refs:
        function = ida_funcs.get_func(ref_ea)
        function_start = function.start_ea if function else idc.BADADDR
        key = (ref_ea, function_start)
        if key in seen:
            continue
        seen.add(key)
        result.append(
            {
                "reference": hex_ea(ref_ea),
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
            "code_references": references(address, True),
            "data_references": references(address, False),
        }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump({"idb_path": idc.get_idb_path(), "targets": targets}, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_COMBAT_SPREAD=%s address=%s callers=%d"
            % (label, target["address"], len(target["code_references"]))
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
