"""Hash-locked RF.i64 probe for native loose-file search-path resolution."""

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
    0x0057B560: "construct loose path for a registered root",
    0x0057B6B0: "construct alternate-root loose path",
    0x00592250: "stat direct loose path",
    0x005925C0: "find registered loose search root",
    0x005926B0: "canonicalize loose-file lookup path",
    0x005927B0: "adjacent loose-path helper",
    0x00592850: "adjacent loose-path helper",
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        return str(ida_hexrays.decompile(ea))
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_calls(function):
    calls = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        if idc.print_insn_mnem(ea).lower() != "call":
            continue
        target = idc.get_operand_value(ea, 0)
        calls.append({
            "address": hex_ea(ea),
            "target": hex_ea(target),
            "target_name": idc.get_name(target, idc.GN_VISIBLE) or "",
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
        })
    return calls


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

    functions = []
    seen = set()
    for candidate_ea, purpose in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(candidate_ea)
        if not function:
            functions.append({"candidate": hex_ea(candidate_ea), "purpose": purpose, "missing": True})
            continue
        if function.start_ea in seen:
            continue
        seen.add(function.start_ea)
        functions.append({
            "candidate": hex_ea(candidate_ea),
            "address": hex_ea(function.start_ea),
            "end": hex_ea(function.end_ea),
            "name": ida_funcs.get_func_name(function.start_ea),
            "purpose": purpose,
            "pseudocode": decompile(function.start_ea),
            "calls": collect_calls(function),
            "code_xrefs_to": [hex_ea(ea) for ea in sorted(set(idautils.CodeRefsTo(function.start_ea, False)))],
        })

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "scope": "Native loose-file search path canonicalization and root selection before VPP fallback",
        "functions": functions,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print("UNREALRED_VFILE_LOOSE_PATH functions=%d sha256=%s" % (len(functions), input_sha256))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
