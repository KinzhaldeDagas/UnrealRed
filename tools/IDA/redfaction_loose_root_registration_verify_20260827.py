"""Clean-reopen verification for RF.i64 loose search-root annotations."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [loose-root-registration]"

FUNCTIONS = {
    0x004EFE10: "rf_register_loose_search_roots_recursive",
    0x004F0310: "rf_register_runtime_loose_search_root",
    0x004F0A60: "rf_register_retail_loose_search_roots",
    0x0057BED0: "rf_vfile_register_loose_search_root",
    0x00592700: "rf_vfile_enumerate_registered_loose_files",
}

INSTRUCTIONS = (
    0x004EFEED, 0x004F031E, 0x004F0A6F, 0x004F0A88,
    0x004F0AA1, 0x004F0ABA, 0x004F0AD3, 0x004F0AEC,
    0x0057C0EF, 0x0057C324, 0x005927C0, 0x005927D7,
)


def hex_ea(ea):
    return "0x%08X" % ea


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
    for ea, expected_name in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        if not function or function.start_ea != ea or actual_name != expected_name or MARKER not in (comment or ""):
            raise RuntimeError("Function annotation verification failed at %s" % hex_ea(ea))
        functions.append({"address": hex_ea(ea), "name": actual_name})

    instructions = []
    for ea in INSTRUCTIONS:
        comment = ida_bytes.get_cmt(ea, True) or ""
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)) or MARKER not in comment:
            raise RuntimeError("Instruction annotation verification failed at %s" % hex_ea(ea))
        instructions.append({"address": hex_ea(ea)})

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "clean_reopen_verified": True,
        "functions": functions,
        "instructions": instructions,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_LOOSE_ROOT_VERIFY functions=%d instructions=%d sha256=%s"
        % (len(functions), len(instructions), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
