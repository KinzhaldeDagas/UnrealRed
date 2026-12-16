"""Hash-locked RF.i64 probe for the loose-file search-root registrations."""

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
    0x004EFE10: "dynamic loose search-root registration helper",
    0x004F0310: "dynamic loose search-root registration caller",
    0x004F0A60: "retail startup loose search-root registrations",
    0x0057BED0: "loose search-root registration implementation",
    0x00592700: "registered loose-file enumeration and extension filtering",
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        return str(ida_hexrays.decompile(ea))
    except Exception as error:
        return "<decompile failed: %s>" % error


def read_c_string(ea):
    value = idc.get_strlit_contents(ea, -1, idc.STRTYPE_C)
    if value is None:
        return None
    return value.decode("latin-1", errors="replace")


def collect_function(ea, purpose):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))

    instructions = []
    calls = []
    data_strings = []
    seen_strings = set()
    for item_ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
            continue
        disassembly = idc.generate_disasm_line(item_ea, 0) or ""
        instructions.append({"address": hex_ea(item_ea), "text": disassembly})
        if idc.print_insn_mnem(item_ea).lower() == "call":
            target = idc.get_operand_value(item_ea, 0)
            calls.append({
                "address": hex_ea(item_ea),
                "target": hex_ea(target),
                "target_name": idc.get_name(target, idc.GN_VISIBLE) or "",
                "text": disassembly,
            })
        for data_ea in idautils.DataRefsFrom(item_ea):
            value = read_c_string(data_ea)
            if value is not None and data_ea not in seen_strings:
                seen_strings.add(data_ea)
                data_strings.append({
                    "address": hex_ea(data_ea),
                    "value": value,
                    "reference": hex_ea(item_ea),
                })

    return {
        "address": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "purpose": purpose,
        "pseudocode": decompile(function.start_ea),
        "instructions": instructions,
        "calls": calls,
        "data_strings": data_strings,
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
    register_xrefs = []
    for ref in sorted(set(idautils.CodeRefsTo(0x0057BED0, False))):
        owner = ida_funcs.get_func(ref)
        register_xrefs.append({
            "address": hex_ea(ref),
            "function": hex_ea(owner.start_ea) if owner else "",
            "function_name": ida_funcs.get_func_name(owner.start_ea) if owner else "",
            "text": idc.generate_disasm_line(ref, 0) or "",
        })

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "scope": "retail and dynamic loose-file search-root registration masks",
        "functions": functions,
        "registration_xrefs": register_xrefs,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_LOOSE_ROOT_REGISTRATION functions=%d xrefs=%d sha256=%s"
        % (len(functions), len(register_xrefs), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
