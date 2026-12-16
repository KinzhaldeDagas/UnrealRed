"""Hash-locked RF.i64 probe for loose-file versus VPP open/read precedence."""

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

CANDIDATES = {
    0x005921B0: "VPP lookup adapter",
    0x005921E0: "direct-file open adapter",
    0x00592270: "alternate-root open adapter",
    0x005922D0: "absolute/special-path classifier",
    0x00592550: "loose-file resolver/open path",
    0x005929A0: "unified VFile open dispatcher",
    0x00592DF0: "loose stdio open",
    0x00593210: "loose stdio close",
    0x00593330: "loose stdio reopen/open",
    0x005933F0: "loose stdio seek",
    0x0059F2B0: "VPP member open",
    0x0059F320: "VPP member close",
    0x0059F360: "VPP member seek",
    0x0059F3C0: "VPP member read",
}

ANCHORS = {
    0x00592AEB: "candidate loose-file open call",
    0x00592B37: "candidate VPP fallback call",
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


def function_record(candidate_ea, purpose):
    function = ida_funcs.get_func(candidate_ea)
    if not function:
        return {
            "candidate": hex_ea(candidate_ea),
            "purpose": purpose,
            "missing": True,
        }
    return {
        "candidate": hex_ea(candidate_ea),
        "address": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "purpose": purpose,
        "pseudocode": decompile(function.start_ea),
        "calls": collect_calls(function),
        "code_xrefs_to": [hex_ea(ea) for ea in sorted(set(idautils.CodeRefsTo(function.start_ea, False)))],
        "data_xrefs_to": [hex_ea(ea) for ea in sorted(set(idautils.DataRefsTo(function.start_ea)))],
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

    functions = [function_record(ea, purpose) for ea, purpose in sorted(CANDIDATES.items())]
    anchors = []
    for ea, purpose in sorted(ANCHORS.items()):
        function = ida_funcs.get_func(ea)
        anchors.append({
            "address": hex_ea(ea),
            "function": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "purpose": purpose,
            "is_code": bool(ida_bytes.is_code(ida_bytes.get_flags(ea))),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "bytes": (ida_bytes.get_bytes(ea, idc.get_item_size(ea)) or b"").hex(),
        })

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "scope": "RF loose-file-first VFile dispatch and VPP-backed open/seek/read",
        "functions": functions,
        "anchors": anchors,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_VFILE_LOOSE_PRECEDENCE functions=%d anchors=%d sha256=%s"
        % (len(functions), len(anchors), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
