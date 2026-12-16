"""Clean-reopen verification for RF.i64 streaming-contract annotations."""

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
MARKER = "UNREALRED VERIFIED [streaming-contract-20260829]"

FUNCTIONS = {
    0x005921E0: "rf_vfile_try_direct_path",
    0x005922D0: "rf_vfile_is_special_path",
    0x005929A0: "rf_vfile_resolve_open_source",
    0x0059EA30: "rf_vpackfile_add_entries",
    0x0059EBC0: "rf_vpackfile_calc_file_name_checksum",
    0x005E6F50: "rf_string_pool_copy_c_string",
}

INSTRUCTIONS = (
    0x005922DE, 0x005922ED, 0x005922F8, 0x005929F0,
    0x00592A84, 0x00592AEB, 0x00592B7B, 0x00592BC5,
    0x0059EA75, 0x0059EA9E, 0x0059EAC3, 0x0059EBDE,
    0x005E6F75, 0x005E6FB6,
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
        "UNREALRED_STREAMING_CONTRACT_VERIFY functions=%d instructions=%d sha256=%s"
        % (len(functions), len(instructions), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
