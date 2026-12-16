"""Clean-reopen verification for RF.i64 loose-file-first annotations."""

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
MARKER = "UNREALRED VERIFIED [vfile-loose-precedence]"

FUNCTIONS = {
    0x0057B560: "rf_vfile_build_loose_path",
    0x00592550: "rf_vfile_find_registered_loose_file",
    0x005926B0: "rf_vfile_lowercase_lookup_name",
    0x005929A0: "rf_vfile_resolve_open_source",
    0x00592DF0: "rf_vfile_open_stdio_or_vpp",
    0x00593210: "rf_vfile_close_stdio_or_vpp",
    0x00593330: "rf_vfile_get_size",
    0x005933F0: "rf_vfile_seek",
    0x0059F2B0: "rf_vpackfile_entry_open",
    0x0059F320: "rf_vpackfile_entry_close",
    0x0059F360: "rf_vpackfile_entry_seek",
    0x0059F3C0: "rf_vpackfile_entry_read",
}

INSTRUCTIONS = (0x00592B7B, 0x00592BC5, 0x00592F75, 0x0059334A, 0x005934D2, 0x0059F310, 0x0059F3F6)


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
        "UNREALRED_VFILE_LOOSE_VERIFY functions=%d instructions=%d sha256=%s"
        % (len(functions), len(instructions), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
