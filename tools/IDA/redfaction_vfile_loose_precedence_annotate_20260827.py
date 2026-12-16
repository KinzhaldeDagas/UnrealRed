"""Persist RF.i64 loose-file-first VFile streaming semantics."""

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
MARKER = "UNREALRED VERIFIED [vfile-loose-precedence]"

FUNCTIONS = {
    0x0057B560: (
        "rf_vfile_build_loose_path",
        "Builds a physical loose-file path from the RF data root, an optional registered search root, and the requested relative filename.",
    ),
    0x00592550: (
        "rf_vfile_find_registered_loose_file",
        "Lowercases the requested name, searches the registered direct loose-file table, and returns its search-root identifier when found.",
    ),
    0x005926B0: (
        "rf_vfile_lowercase_lookup_name",
        "Canonicalizes a loose-file lookup key by ASCII-lowercasing the complete request.",
    ),
    0x005929A0: (
        "rf_vfile_resolve_open_source",
        "Unified VFile source resolver. Relative requests try a registered loose file first, then a VPP member, then alternate media roots.",
    ),
    0x00592DF0: (
        "rf_vfile_open_stdio_or_vpp",
        "Opens the resolved source. A VPP member opens its containing archive at the member's block offset; otherwise the resolved loose path is opened directly.",
    ),
    0x00593210: (
        "rf_vfile_close_stdio_or_vpp",
        "Closes either the VPP member archive handle or the loose stdio handle selected by the unified VFile resolver.",
    ),
    0x00593330: (
        "rf_vfile_get_size",
        "Returns the VPP member's declared byte size or the physical loose file length.",
    ),
    0x005933F0: (
        "rf_vfile_seek",
        "Maintains a member-relative logical offset and delegates VPP seeks through the member base-block adapter.",
    ),
    0x0059F2B0: (
        "rf_vpackfile_entry_open",
        "Opens the containing VPP and seeks to the selected entry's 0x800-byte block offset.",
    ),
    0x0059F320: (
        "rf_vpackfile_entry_close",
        "Closes the per-entry VPP stream handle.",
    ),
    0x0059F360: (
        "rf_vpackfile_entry_seek",
        "Translates a member-relative seek to the physical VPP payload offset.",
    ),
    0x0059F3C0: (
        "rf_vpackfile_entry_read",
        "Reads payload bytes from the opened VPP entry stream.",
    ),
}

INSTRUCTIONS = {
    0x00592B7B: "Try the registered loose-file table before consulting any mounted VPP member.",
    0x00592BC5: "Fall back to the case-insensitive basename VPP lookup only when no loose file was found.",
    0x00592F75: "Open the selected VPP entry when the unified VFile object carries a pack-entry record.",
    0x0059334A: "Resolve the source before reporting its logical size; this preserves loose-first precedence for size queries too.",
    0x005934D2: "Translate the VFile logical offset through the VPP member seek adapter.",
    0x0059F310: "Seek the containing archive to entry_block_offset << 11 (0x800-byte blocks).",
    0x0059F3F6: "Read the selected VPP member payload from its already-positioned archive stream.",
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
            "relative_open_tries_registered_loose_file_first": True,
            "vpp_lookup_is_fallback": True,
            "loose_lookup_ascii_lowercases_complete_request": True,
            "vpp_entry_offset_alignment_bytes": 2048,
            "vpp_entry_size_is_logical_stream_size": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_VFILE_LOOSE_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
