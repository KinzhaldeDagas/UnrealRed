"""Persist verified RF loose search-root registrations in RF.i64."""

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
MARKER = "UNREALRED VERIFIED [loose-root-registration]"

FUNCTIONS = {
    0x004EFE10: (
        "rf_register_loose_search_roots_recursive",
        "Recursively walks child directories (excluding ps2), registering each directory with the supplied extension mask and alternate-media flag zero.",
    ),
    0x004F0310: (
        "rf_register_runtime_loose_search_root",
        "Registers a runtime-supplied loose search root and extension mask with alternate-media flag zero.",
    ),
    0x004F0A60: (
        "rf_register_retail_loose_search_roots",
        "Registers RF retail direct roots in order: base, data/movies, data, savegame, user_maps/multi, then user_maps/single, each with its own decoded extension mask.",
    ),
    0x0057BED0: (
        "rf_vfile_register_loose_search_root",
        "Normalizes one root and extension mask, stores its metadata, and immediately enumerates matching direct files into the loose lookup table.",
    ),
    0x00592700: (
        "rf_vfile_enumerate_registered_loose_files",
        "Enumerates *.* directly in one registered root, filters each non-directory file against that root's extension mask, and registers accepted basenames.",
    ),
}

INSTRUCTIONS = {
    0x004EFEED: "Register the current recursively visited directory with the caller-supplied extension mask and flag zero.",
    0x004F031E: "Register a runtime-supplied direct search root and mask with flag zero.",
    0x004F0A6F: "Register base root mask: .vpp .plr .txt .map .bty .btz .ver (flag one).",
    0x004F0A88: "Register data\\movies mask: *.bik (flag one).",
    0x004F0AA1: "Register data mask: *.cfg (flag one).",
    0x004F0ABA: "Register savegame mask: *.svl (flag zero).",
    0x004F0AD3: "Register user_maps\\multi mask: *.vpp (flag zero).",
    0x004F0AEC: "Register user_maps\\single mask: *.vpp (flag zero).",
    0x0057C0EF: "Immediately enumerate the empty/base search root after storing its mask.",
    0x0057C324: "Immediately enumerate a newly allocated nonempty search root after storing its metadata.",
    0x005927C0: "Accept a direct file only when its extension occurs in this registered root's mask.",
    0x005927D7: "Add the accepted loose basename and owning search-root identifier to the lookup table.",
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
            "retail_registration_count": 6,
            "retail_registration_order": [
                "base", "data/movies", "data", "savegame",
                "user_maps/multi", "user_maps/single",
            ],
            "enumeration_is_direct": True,
            "extension_filter_is_per_root": True,
            "third_registration_argument_is_not_recursion": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_LOOSE_ROOT_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
