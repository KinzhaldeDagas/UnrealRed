"""Locate and capture RF.exe's RFL 0x00000F00 Target section loader."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TARGET_SECTION_TYPE = 0x00000F00
DIRECT_TARGETS = {
    "rfl_target_section_load": 0x0047C2B0,
    "target_runtime_create": 0x00504350,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {"function_start": "", "function_name": ""}
    callers = []
    seen_callers = set()
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller and caller.start_ea not in seen_callers:
            seen_callers.add(caller.start_ea)
            callers.append({
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea),
                "function_name": ida_funcs.get_func_name(caller.start_ea),
                "pseudocode": decompile(caller.start_ea),
            })
    callees = []
    seen_callees = set()
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target = ida_funcs.get_func(target_ea)
            if target and target.start_ea not in seen_callees:
                seen_callees.add(target.start_ea)
                callees.append({
                    "reference": hex_ea(item_ea),
                    "function_start": hex_ea(target.start_ea),
                    "function_name": ida_funcs.get_func_name(target.start_ea),
                })
    return {
        "function_start": hex_ea(function.start_ea),
        "function_name": ida_funcs.get_func_name(function.start_ea),
        "function_comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            }
            for item_ea in idautils.FuncItems(function.start_ea)
            if ida_bytes.is_code(ida_bytes.get_flags(item_ea))
        ],
        "callers": callers,
        "callees": callees,
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    matches = {}
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        sites = []
        for item_ea in idautils.FuncItems(function.start_ea):
            if any(
                idc.get_operand_type(item_ea, operand_index) != 0 and
                idc.get_operand_value(item_ea, operand_index) == TARGET_SECTION_TYPE
                for operand_index in range(8)
            ):
                sites.append(item_ea)
        if sites:
            record = function_record(function.start_ea)
            record["match_sites"] = [hex_ea(site) for site in sites]
            matches[function.start_ea] = record

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "section_type": hex_ea(TARGET_SECTION_TYPE),
        "section_functions": [matches[ea] for ea in sorted(matches)],
        "direct_targets": {
            label: function_record(ea)
            for label, ea in DIRECT_TARGETS.items()
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print("UNREALRED_RFL_TARGET_PROBE functions=%d sha256=%s" % (
        len(matches),
        input_sha256,
    ))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
