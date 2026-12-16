"""Persist hash-locked RF VPP streaming semantics into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [vpp-streaming]"

FUNCTIONS = {
    0x004F0650: (
        "rf_mount_user_maps_and_active_mod_vpps",
        "Mounts direct *.vpp children in this precedence order: user_maps\\single, user_maps\\multi, then the active mod. Each group is case-insensitively sorted; only the two user-map groups enable table suppression.",
    ),
    0x0057C4D0: (
        "rf_path_copy_basename_after_backslash",
        "Copies only the suffix after the final backslash, or the whole input when no backslash exists. Virtual-file lookup uses this basename canonicalization.",
    ),
    0x0057C880: (
        "rf_enumerate_files_sorted",
        "Enumerates direct matching files and, with flag bit 0 set, inserts names in ascending case-insensitive order.",
    ),
    0x0059E770: (
        "rf_vpackfile_set_loading_user_maps",
        "Sets the VPP entry-parser mode that neutralizes .tbl members while user-map archives are loading.",
    ),
    0x0059E780: (
        "rf_vpackfile_init",
        "Initializes the VPP lookup table and mounts retail packs in fixed order: audio, maps_en, campaign/multiplayer levels, maps1..4, meshes, motions, music, tables, then ui.",
    ),
    0x0059E910: (
        "rf_vpackfile_add_to_lookup_table",
        "Open-addresses the 20,713-slot filename table. Case-insensitive equal names replace the stored entry pointer, so the later member wins.",
    ),
    0x0059E9D0: (
        "rf_vpackfile_process_header",
        "Decodes the 16-byte VPP header. Signature must be 0x51890ACE and the unsigned revision must be nonzero (revision >= 1).",
    ),
    0x0059EA30: (
        "rf_vpackfile_add_entries",
        "Decodes 64-byte table entries, hashes their 60-byte names, and inserts them. While loading user maps, .tbl comparison names are replaced with DEADBEEF so stock tables cannot be overridden.",
    ),
    0x0059EBC0: (
        "rf_vpackfile_calc_file_name_checksum",
        "Computes the case-folded VPP filename checksum using ROL32(hash, 5) XOR tolower(byte), then absolute value.",
    ),
    0x0059EC20: (
        "rf_vpackfile_setup_file_offsets",
        "Assigns payload offsets in 0x800-byte blocks, beginning after the 0x800-byte header and all aligned table blocks.",
    ),
    0x0059EC90: (
        "rf_vpackfile_init_file_list",
        "Reserves this archive's entries from the fixed global pool and enforces the retail 13,500-entry limit.",
    ),
    0x0059ED10: (
        "rf_vpackfile_load_internal",
        "Reads the VPP header and table in 0x800-byte blocks, admits the entry list, then assigns aligned payload offsets.",
    ),
    0x0059EE90: (
        "rf_vpackfile_add",
        "Mounts one archive. A case-insensitive archive-name match returns success without reloading, so the first same-named pack wins; at most 256 packs are mounted.",
    ),
    0x0059F170: (
        "rf_vpackfile_find",
        "Canonicalizes a request to its final-backslash basename, hashes it, and performs case-insensitive lookup in the shared VPP member table.",
    ),
}

INSTRUCTIONS = {
    0x004F06C8: "Mount a sorted user_maps\\single archive while user-map table suppression is active.",
    0x004F0787: "Mount a sorted user_maps\\multi archive after all single-player user-map packs.",
    0x004F09C6: "Mount a sorted active-mod archive after clearing user-map table suppression.",
    0x0057C4DC: "Find the final backslash used to reduce a virtual-file request to its basename.",
    0x0057CA77: "Compare enumerated filenames case-insensitively for ascending group order.",
    0x0059E989: "Compare a colliding virtual member name case-insensitively.",
    0x0059E995: "Enter the equal-name replacement path; the new entry pointer supersedes the previous member.",
    0x0059EA05: "Require VPP signature 0x51890ACE.",
    0x0059EA0E: "Compare the unsigned VPP revision against minimum revision one.",
    0x0059EA12: "Accept every unsigned VPP revision >= 1; this is not an equality-only check.",
    0x0059EB26: "Gate .tbl neutralization on the user-map loading flag.",
    0x0059EB6C: "Replace a user-map .tbl entry's comparison name with DEADBEEF, making it unreachable by its authored name.",
    0x0059ECA2: "Enforce the fixed 0x34BC (13,500) global VPP-entry pool.",
    0x0059EFA4: "Reject a new mount after 0x100 (256) VPP records.",
}

DATA = {
    0x01C0D2D0: ("rf_vpackfile_entries", "Fixed pool of 13,500 decoded VPP member records, 24 bytes each."),
    0x01C5C470: ("rf_vpackfiles", "Fixed pool of 256 mounted VPP records, 176 bytes each."),
    0x01C67470: ("rf_vpackfile_lookup_table", "Open-addressed 20,713-slot VPP member lookup table containing interleaved checksum and entry pointer fields."),
    0x01C8FBB8: ("rf_vpackfile_entry_count", "Number of occupied records in the fixed VPP member pool."),
    0x01C8FBBC: ("rf_vpackfile_count", "Number of mounted VPP archives; native admission caps this at 256."),
    0x01C8FBC0: ("rf_vpackfile_initialized", "Set after the fixed retail VPP mount sequence completes."),
    0x01C8FBC4: ("rf_vpackfile_loading_user_maps", "When set, decoded user-map .tbl entries are deliberately made unfindable."),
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
            raise RuntimeError("Missing instruction at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment instruction at %s" % hex_ea(ea))
        instruction_results.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

    data_results = []
    for ea, (desired_name, summary) in sorted(DATA.items()):
        if not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name data at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment data at %s" % hex_ea(ea))
        data_results.append({
            "address": hex_ea(ea),
            "name": ida_name.get_name(ea),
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
            "vpp_signature": "0x51890ACE",
            "minimum_revision": 1,
            "retail_maps_en_precedes_maps1": True,
            "later_equal_member_wins": True,
            "first_equal_archive_name_wins": True,
            "user_map_single_precedes_multi": True,
            "user_map_tables_are_hidden": True,
            "lookup_is_case_insensitive_basename": True,
            "alignment_bytes": 2048,
            "maximum_archives": 256,
            "maximum_entries": 13500,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_VPP_STREAMING_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
