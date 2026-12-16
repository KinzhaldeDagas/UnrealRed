"""Persist verified mode-3 region/classifier semantics into RF.i64."""

import hashlib
import json
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
AUTO_NAME_PATTERN = re.compile(
    r"^(?:dword|unk|off)_[0-9A-Fa-f]+$"
)
ACTION_TABLE_EA = 0x00663B40
ACTION_TABLE_NAME = "rf_geomod_boolean_action_table"
FUNCTION_COMMENTS = {
    0x00531CD0: (
        "Builds the deterministic fragment-classification retry direction from "
        "the face seed and the caller's descending threshold. Both linear and "
        "spatial mode-3 classifiers use it for the same at-most-16-attempt schedule."
    ),
}
INSTRUCTION_COMMENTS = {
    0x0052D6E7: "Scale operand identity by 0xA0: eight Boolean modes times five classes times four-byte actions.",
    0x0052D6F0: "Scale Boolean mode by 0x14: one five-class action row.",
    0x0052D6F3: "Resolve the action row in rf_geomod_boolean_action_table before room-owner selection.",
    0x0052D700: "Read class 0..4 from face flag bits 28..30 for action-table indexing.",
    0x0052D705: "Action 1 marks this classified fragment for deletion policy.",
    0x0052D8A8: "Select world operand row 0 or inward-cutter operand row 1.",
    0x0052D8B3: "Select the active Boolean mode's five-class row.",
    0x0052D8B9: "Resolve the complete source/mode row; policy never derives an action from one preferred axis.",
    0x0052D8C6: "Read the split fragment's stored class after complete opposite-operand classification.",
    0x0052D8CB: "Load the source/mode/class action used by the stage-5 retain/delete/reverse switch.",
    0x00531B9C: "Linear classifier permits at most 16 total seeds: the initial ray plus 15 deterministic retries.",
    0x00531BB9: "Reduce the linear retry-direction threshold by the decoded 0.1357900053 step.",
    0x00531C3E: "Rebuild the next deterministic linear retry direction from the face seed and reduced threshold.",
    0x005321C8: "Spatial classifier uses the same at-most-16-seed limit as the linear path.",
    0x005321EE: "Reduce the spatial retry threshold by the same decoded 0.1357900053 step.",
}


def hex_ea(ea):
    return "0x%08X" % ea


def input_sha256():
    with open(ida_nalt.get_input_file_path(), "rb") as executable_file:
        return hashlib.sha256(executable_file.read()).hexdigest()


def append_comment(existing, desired):
    existing = existing or ""
    if desired in existing:
        return existing, False
    return ((existing.rstrip() + "\n" + desired).lstrip(), True)


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path as argv[1].")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    executable_sha256 = input_sha256()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % executable_sha256)

    before_name = idc.get_name(ACTION_TABLE_EA)
    if before_name != ACTION_TABLE_NAME:
        if before_name and not AUTO_NAME_PATTERN.match(before_name):
            raise RuntimeError(
                "Refusing to replace non-auto action-table name %s" % before_name
            )
        if not ida_name.set_name(
            ACTION_TABLE_EA,
            ACTION_TABLE_NAME,
            ida_name.SN_NOWARN | ida_name.SN_PUBLIC,
        ):
            raise RuntimeError("Failed to name the RF Boolean action table.")
    if idc.get_name(ACTION_TABLE_EA) != ACTION_TABLE_NAME:
        raise RuntimeError("RF Boolean action-table name did not persist.")

    function_results = []
    for ea, desired_comment in sorted(FUNCTION_COMMENTS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing function at %s" % hex_ea(ea))
        new_comment, changed = append_comment(
            ida_funcs.get_func_cmt(function, True), desired_comment
        )
        if changed and not ida_funcs.set_func_cmt(function, new_comment, True):
            raise RuntimeError("Failed to comment function %s" % hex_ea(ea))
        function_results.append(
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "comment": ida_funcs.get_func_cmt(function, True) or "",
            }
        )

    instruction_results = []
    for ea, desired_comment in sorted(INSTRUCTION_COMMENTS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing instruction at %s" % hex_ea(ea))
        new_comment, changed = append_comment(
            ida_bytes.get_cmt(ea, True), desired_comment
        )
        if changed and not ida_bytes.set_cmt(ea, new_comment, True):
            raise RuntimeError("Failed to comment instruction %s" % hex_ea(ea))
        instruction_results.append(
            {
                "address": hex_ea(ea),
                "comment": ida_bytes.get_cmt(ea, True) or "",
            }
        )

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")
    report = {
        "input_path": ida_nalt.get_input_file_path(),
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "database_saved": True,
        "action_table": {
            "address": hex_ea(ACTION_TABLE_EA),
            "name": idc.get_name(ACTION_TABLE_EA),
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GEOMOD_MODE3_REGION_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
