"""Persist RF special-path and fixed-width VPP name contracts in RF.i64."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [streaming-contract-20260829]"

FUNCTIONS = {
    0x005921E0: (
        "rf_vfile_try_direct_path",
        "Stats an already selected physical path (or one built from a registered root) and marks the VFile source valid only when that direct path exists.",
    ),
    0x005922D0: (
        "rf_vfile_is_special_path",
        "Classifies drive-colon, leading-forward-slash, and leading-backslash requests as special paths before any loose-table or VPP lookup.",
    ),
    0x005929A0: (
        "rf_vfile_resolve_open_source",
        "Special paths take the direct physical-path branch and return there; only relative requests reach registered-loose and VPP resolution.",
    ),
    0x0059EA30: (
        "rf_vpackfile_add_entries",
        "Copies exactly 60 filename bytes from each VPP table entry without appending a terminator, then passes that buffer to C-string checksum and pool-copy consumers.",
    ),
    0x0059EBC0: (
        "rf_vpackfile_calc_file_name_checksum",
        "Consumes a NUL-terminated member name byte-by-byte; a valid fixed-width VPP filename must therefore contain NUL within its 60-byte field.",
    ),
    0x005E6F50: (
        "rf_string_pool_copy_c_string",
        "Measures and copies through a terminating NUL into the shared string pool; callers must supply a valid C string.",
    ),
}

INSTRUCTIONS = {
    0x005922DE: "Classify any request whose second byte is ':' as a special/direct path.",
    0x005922ED: "Classify any request beginning with '/' as a special/direct path.",
    0x005922F8: "Classify any request beginning with backslash as a special/direct path.",
    0x005929F0: "Route through the special-path classifier before relative loose/VPP resolution.",
    0x00592A84: "Special requests try only the unchanged direct physical path and return from this branch.",
    0x00592AEB: "Relative-request processing begins here after the special/direct branch has returned.",
    0x00592B7B: "Relative requests try the registered loose-file table.",
    0x00592BC5: "Relative loose misses fall back to VPP member lookup.",
    0x0059EA75: "Copy exactly fifteen dwords (60 bytes) of member name with no appended NUL.",
    0x0059EA9E: "Immediately hash the 60-byte stack buffer as a NUL-terminated C string.",
    0x0059EAC3: "Immediately copy the same buffer into the string pool as a NUL-terminated C string.",
    0x0059EBDE: "Checksum iteration terminates only on a NUL byte.",
    0x005E6F75: "String-pool length scan continues until a NUL byte.",
    0x005E6FB6: "String-pool copy also continues through the terminating NUL byte.",
}


def append_comment(existing, addition):
    tagged = "%s %s" % (MARKER, addition)
    existing = existing or ""
    if tagged in existing:
        return existing, False
    return existing + ("\n" if existing else "") + tagged, True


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

    function_results = []
    for ea, (desired_name, summary) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
        if not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name function at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_funcs.get_func_cmt(function, True), summary)
        if changed and not ida_funcs.set_func_cmt(function, comment, True):
            raise RuntimeError("Failed to comment function at %s" % hex_ea(ea))
        function_results.append({
            "address": hex_ea(ea),
            "name": ida_funcs.get_func_name(ea),
            "comment": ida_funcs.get_func_cmt(function, True) or "",
        })

    instruction_results = []
    for ea, summary in sorted(INSTRUCTIONS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing expected instruction at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment instruction at %s" % hex_ea(ea))
        instruction_results.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "database_saved": True,
        "verified_invariants": {
            "drive_colon_is_special": True,
            "leading_forward_slash_is_special": True,
            "leading_backslash_is_special": True,
            "special_paths_bypass_loose_lookup": True,
            "special_paths_bypass_vpp_lookup": True,
            "vpp_name_field_bytes": 60,
            "vpp_decoder_appends_terminator": False,
            "vpp_name_consumers_require_in_field_nul": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_STREAMING_CONTRACT_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
