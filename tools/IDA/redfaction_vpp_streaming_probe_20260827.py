"""Hash-locked RF.i64 probe for VPP mount, collision, and lookup semantics."""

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
    0x004F0650: "dynamic user-map/mod VPP mount driver",
    0x0057C4D0: "request-path basename helper",
    0x0057C880: "case-insensitive sorted file enumerator",
    0x0059E770: "user-map VPP admission flag setter",
    0x0059E780: "fixed retail VPP mount driver",
    0x0059E910: "VPP lookup-table insert-or-replace",
    0x0059E9D0: "VPP header decoder",
    0x0059EA30: "VPP table-entry decoder",
    0x0059EBC0: "VPP filename checksum",
    0x0059EC20: "VPP aligned payload-offset assignment",
    0x0059EC90: "VPP global entry-pool admission",
    0x0059ED10: "VPP archive parser",
    0x0059EE90: "VPP archive mount",
    0x0059F170: "VPP basename lookup",
}

ANCHORS = {
    0x004F06C8: "mount user_maps\\single member",
    0x004F0787: "mount user_maps\\multi member",
    0x004F09C6: "mount active-mod member",
    0x0057C4DC: "find final backslash before lookup",
    0x0057CA77: "case-insensitive enumerated-name ordering",
    0x0059E989: "case-insensitive collision comparison",
    0x0059E995: "replace equal-name lookup slot",
    0x0059EA05: "compare VPP signature 0x51890ACE",
    0x0059EA0E: "compare VPP revision against one",
    0x0059EA12: "unsigned revision >= 1 acceptance branch",
    0x0059EB26: "gate user-map table neutralization",
    0x0059EB6C: "replace user-map table comparison name",
    0x0059ECA2: "13,500-entry global pool bound",
    0x0059EFA4: "256-pack mount bound",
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
    for ea, purpose in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
        functions.append({
            "address": hex_ea(ea),
            "end": hex_ea(function.end_ea),
            "name": ida_funcs.get_func_name(ea),
            "purpose": purpose,
            "pseudocode": decompile(ea),
            "calls": collect_calls(function),
        })

    anchors = []
    for ea, purpose in sorted(ANCHORS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing expected instruction at %s" % hex_ea(ea))
        function = ida_funcs.get_func(ea)
        anchors.append({
            "address": hex_ea(ea),
            "function": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "purpose": purpose,
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "bytes": ida_bytes.get_bytes(ea, idc.get_item_size(ea)).hex(),
        })

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "verification_scope": "RF1 retail/dynamic VPP mount order, duplicate replacement, revision admission, basename lookup, and native capacity bounds",
        "functions": functions,
        "anchors": anchors,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_VPP_STREAMING_PROBE functions=%d anchors=%d sha256=%s"
        % (len(functions), len(anchors), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
