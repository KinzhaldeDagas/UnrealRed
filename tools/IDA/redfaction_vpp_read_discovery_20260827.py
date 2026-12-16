"""Discover RF.i64 callers that turn VPP lookup records into streamed reads."""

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
VPP_FIND = 0x0059F170


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        return str(ida_hexrays.decompile(ea))
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return None
    calls = []
    for item_ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
            continue
        if idc.print_insn_mnem(item_ea).lower() != "call":
            continue
        target = idc.get_operand_value(item_ea, 0)
        calls.append({
            "address": hex_ea(item_ea),
            "target": hex_ea(target),
            "target_name": idc.get_name(target, idc.GN_VISIBLE) or "",
            "disassembly": idc.generate_disasm_line(item_ea, 0) or "",
        })
    return {
        "address": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "calls": calls,
    }


def unique_function_starts(xrefs):
    starts = set()
    for xref in xrefs:
        function = ida_funcs.get_func(xref)
        if function:
            starts.add(function.start_ea)
    return sorted(starts)


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    find_xrefs = sorted(set(idautils.CodeRefsTo(VPP_FIND, False)))
    direct_callers = unique_function_starts(find_xrefs)

    second_level = set()
    for caller in direct_callers:
        for xref in idautils.CodeRefsTo(caller, False):
            parent = ida_funcs.get_func(xref)
            if parent:
                second_level.add(parent.start_ea)

    stdio_targets = {}
    for ea, name in idautils.Names():
        lowered = name.lower()
        if any(token in lowered for token in ("fread", "fseek", "ftell", "fopen", "fclose")):
            stdio_targets[ea] = name

    stdio_callers = {}
    for target, name in sorted(stdio_targets.items()):
        caller_starts = unique_function_starts(idautils.CodeRefsTo(target, False))
        stdio_callers[name] = [hex_ea(ea) for ea in caller_starts]

    nearby_functions = []
    for function_ea in idautils.Functions(0x0059F000, 0x0059F800):
        nearby_functions.append(function_record(function_ea))

    selected = sorted(set(direct_callers) | second_level)
    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "scope": "VPP lookup callers and native stdio-backed payload read discovery",
        "vpp_find": hex_ea(VPP_FIND),
        "vpp_find_xrefs": [hex_ea(ea) for ea in find_xrefs],
        "direct_callers": [hex_ea(ea) for ea in direct_callers],
        "second_level_callers": [hex_ea(ea) for ea in sorted(second_level)],
        "selected_functions": [function_record(ea) for ea in selected],
        "nearby_functions": nearby_functions,
        "stdio_targets": {hex_ea(ea): name for ea, name in sorted(stdio_targets.items())},
        "stdio_callers": stdio_callers,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_VPP_READ_DISCOVERY direct=%d second=%d nearby=%d sha256=%s"
        % (len(direct_callers), len(second_level), len(nearby_functions), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
