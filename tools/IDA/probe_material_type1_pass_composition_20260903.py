"""Read-only RF.i64 probe for material type-1 pass alpha and blend-state ownership."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_idaapi
import ida_idp
import ida_nalt
import ida_xref
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MESH_SUBMIT_START = 0x005D78B0
STATE_GLOBALS = (0x0187CC50, 0x0187CC60, 0x0187CC8C)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def instruction(ea):
    return {
        "address": "0x%08X" % ea,
        "bytes": (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex(),
        "text": idc.generate_disasm_line(ea, 0) or "",
    }


def instruction_window(ea, before_count=18, after_count=4):
    start = ea
    for _ in range(before_count):
        previous = idc.prev_head(start)
        if previous == ida_idaapi.BADADDR:
            break
        start = previous
    result = []
    cursor = start
    for _ in range(before_count + after_count + 1):
        if cursor == ida_idaapi.BADADDR:
            break
        result.append(instruction(cursor))
        cursor = idc.next_head(cursor)
    return result


def function_record(start):
    function = ida_funcs.get_func(start)
    if not function:
        return {"start": "0x%08X" % start, "missing": True}
    try:
        pseudocode = str(ida_hexrays.decompile(start))
        decompile_error = ""
    except Exception as error:
        pseudocode = ""
        decompile_error = str(error)
    return {
        "start": "0x%08X" % function.start_ea,
        "end": "0x%08X" % function.end_ea,
        "name": ida_funcs.get_func_name(function.start_ea),
        "body_sha256": hashlib.sha256(
            ida_bytes.get_bytes(
                function.start_ea, function.end_ea - function.start_ea) or b"").hexdigest(),
        "pseudocode": pseudocode,
        "decompile_error": decompile_error,
    }


def xrefs_to(ea):
    refs = []
    ref = ida_xref.get_first_dref_to(ea)
    while ref != ida_idaapi.BADADDR:
        function = ida_funcs.get_func(ref)
        refs.append({
            "site": "0x%08X" % ref,
            "function_start": "0x%08X" % function.start_ea if function else None,
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "instruction": instruction(ref),
            "instruction_window": instruction_window(ref),
        })
        ref = ida_xref.get_next_dref_to(ea, ref)
    return refs


def main():
    ida_auto.auto_wait()
    output_path = os.path.abspath(idc.ARGV[1])
    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe SHA-256 mismatch: %s" % input_sha256)

    global_records = []
    owner_starts = set()
    for ea in STATE_GLOBALS:
        refs = xrefs_to(ea)
        for ref in refs:
            if ref["function_start"]:
                owner_starts.add(int(ref["function_start"], 16))
        global_records.append({
            "address": "0x%08X" % ea,
            "name": idc.get_name(ea) or "",
            "xrefs": refs,
        })

    report = {
        "database": idc.get_idb_path(),
        "input_sha256": input_sha256,
        "mesh_submit": function_record(MESH_SUBMIT_START),
        "state_globals": global_records,
        "state_owner_functions": [function_record(ea) for ea in sorted(owner_starts)],
        "patched_bytes": [],
    }

    def patched_visitor(ea, _file_position, _original_value, _patched_value):
        report["patched_bytes"].append("0x%08X" % ea)
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, patched_visitor)
    with open(output_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_TYPE1_PASS_PROBE globals=%d owners=%d patched=%d"
        % (len(global_records), len(owner_starts), len(report["patched_bytes"])))


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
