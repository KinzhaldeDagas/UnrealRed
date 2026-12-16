"""Hash-locked RF.i64 probe for special-path routing and VPP name termination."""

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

FUNCTIONS = {
    0x005921E0: "direct physical-path existence/stat adapter",
    0x005922D0: "absolute/special-path classifier",
    0x005929A0: "unified VFile source resolver",
    0x0059EA30: "VPP fixed-width entry decoder",
    0x0059EBC0: "VPP member-name checksum",
    0x005E6F50: "pooled C-string copy used by VPP member names",
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        return str(ida_hexrays.decompile(ea))
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_function(ea, purpose):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))

    instructions = []
    calls = []
    for item_ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
            continue
        text = idc.generate_disasm_line(item_ea, 0) or ""
        instructions.append({"address": hex_ea(item_ea), "text": text})
        if idc.print_insn_mnem(item_ea).lower() == "call":
            target = idc.get_operand_value(item_ea, 0)
            calls.append({
                "address": hex_ea(item_ea),
                "target": hex_ea(target),
                "target_name": idc.get_name(target, idc.GN_VISIBLE) or "",
                "text": text,
            })

    return {
        "address": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "purpose": purpose,
        "pseudocode": decompile(function.start_ea),
        "instructions": instructions,
        "calls": calls,
        "code_xrefs_to": [hex_ea(ref) for ref in sorted(set(idautils.CodeRefsTo(function.start_ea, False)))],
    }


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

    functions = [collect_function(ea, purpose) for ea, purpose in sorted(FUNCTIONS.items())]
    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "scope": "special-path routing and fixed-width VPP member-name termination contract",
        "functions": functions,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_STREAMING_CONTRACT functions=%d sha256=%s"
        % (len(functions), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
