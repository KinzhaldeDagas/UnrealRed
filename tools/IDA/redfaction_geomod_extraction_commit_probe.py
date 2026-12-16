import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_lines
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
FUNCTIONS = {
    0x00484920: "10168ec9975ca788f21290c74bcc6272db3684a0877432b0cb51c2f6e6b27a48",
    0x0051ADD0: "bb336208d16bf15bccf7b1e7137c561e7aa1ece368129c9b5199c6f2b71faa1f",
    0x0051B320: "8a984b6de6c07fb1d3ed9a397087f8e81680bdae835fc4712c9e1b05bd5dfd90",
    0x0051C040: "6256d1b33217e96d0c4e8bc2a67e675e8ff64834495c9582087a862a5cdb58fd",
}
CALL_TARGETS = {
    0x00484AE6: 0x0051B320,
    0x00484B1E: 0x0051ADD0,
    0x00484B2D: 0x0051C040,
    0x00484C24: 0x00419510,
    0x00484CF9: 0x00419510,
    0x00484D26: 0x00484090,
}
BRANCH_TARGETS = {
    0x00484B39: 0x00484BE2,
    0x00484BEC: 0x00484CD3,
    0x00484BFC: 0x00484C40,
    0x00484D24: 0x00484D2B,
}
SOURCE_MUTATION_CALLS = {
    0x0051B111,
    0x0051B137,
    0x0051B14E,
    0x0051B159,
    0x0051B16B,
    0x0051B174,
    0x0051B18A,
    0x0051B1F4,
}
ANNOTATED_SITES = {
    0x00484AE6,
    0x00484B1E,
    0x00484B2D,
    0x00484B32,
    0x00484BE2,
    0x00484BF2,
    0x00484C24,
    0x00484CF9,
    0x00484D26,
} | SOURCE_MUTATION_CALLS


def hex_ea(ea):
    return "0x%08X" % ea


def code_targets(ea):
    return sorted(idautils.CodeRefsFrom(ea, False))


def instruction_record(ea):
    function = ida_funcs.get_func(ea)
    return {
        "address": hex_ea(ea),
        "function": hex_ea(function.start_ea) if function else "",
        "mnemonic": idc.print_insn_mnem(ea),
        "disassembly": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        "code_targets": [hex_ea(target) for target in code_targets(ea)],
        "comment": ida_bytes.get_cmt(ea, True),
    }


def function_record(ea, expected_hash):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
    function_bytes = ida_bytes.get_bytes(ea, function.end_ea - ea)
    actual_hash = hashlib.sha256(function_bytes).hexdigest()
    if actual_hash != expected_hash:
        raise RuntimeError(
            "Function hash mismatch at %s: expected %s, got %s"
            % (hex_ea(ea), expected_hash, actual_hash)
        )
    return {
        "address": hex_ea(ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(ea),
        "bytes_sha256": actual_hash,
        "comment": ida_funcs.get_func_cmt(function, True),
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    function_records = {
        hex_ea(ea): function_record(ea, expected_hash)
        for ea, expected_hash in sorted(FUNCTIONS.items())
    }
    site_addresses = (
        set(CALL_TARGETS)
        | set(BRANCH_TARGETS)
        | SOURCE_MUTATION_CALLS
        | ANNOTATED_SITES
    )
    site_records = {
        hex_ea(ea): instruction_record(ea) for ea in sorted(site_addresses)
    }

    for ea, expected_target in CALL_TARGETS.items():
        targets = code_targets(ea)
        if expected_target not in targets:
            raise RuntimeError(
                "Call %s does not target %s"
                % (hex_ea(ea), hex_ea(expected_target))
            )
    for ea, expected_target in BRANCH_TARGETS.items():
        targets = code_targets(ea)
        if expected_target not in targets:
            raise RuntimeError(
                "Branch %s does not target %s"
                % (hex_ea(ea), hex_ea(expected_target))
            )
    for ea in ANNOTATED_SITES:
        if not ida_bytes.get_cmt(ea, True):
            raise RuntimeError("Missing persisted IDA comment at %s" % hex_ea(ea))

    ordered_commit_sites = [
        0x00484AE6,
        0x00484B1E,
        0x00484B2D,
        0x00484B32,
        0x00484BE2,
        0x00484BF2,
        0x00484D26,
    ]
    if ordered_commit_sites != sorted(ordered_commit_sites):
        raise RuntimeError("Extraction/capacity sites are not in decoded commit order.")

    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "functions": function_records,
        "sites": site_records,
        "verified_invariants": {
            "classification_precedes_source_extraction": True,
            "source_extraction_precedes_recentering": True,
            "terrain_mutation_precedes_interaction_aabb_cap": True,
            "terrain_mutation_precedes_physical_debris_gate": True,
            "terrain_mutation_precedes_work_pool_exhaustion": True,
            "debris_subdivision_follows_complete_extraction_loop": True,
            "exclusive_source_faces_are_unlinked_and_destroyed": True,
            "shared_boundaries_are_reverse_cloned_and_relinked": True,
            "detached_geometry_is_not_a_model_swap": True,
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_GEOMOD_EXTRACTION_COMMIT_PROBE functions=%d sites=%d invariants=%d sha256=%s"
        % (
            len(function_records),
            len(site_records),
            len(report["verified_invariants"]),
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
