"""Clean-reopen verification for the persisted RF sound-backend annotations."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [sound-backend]"


def main():
    if len(idc.ARGV) < 3:
        raise RuntimeError("Expected annotation JSON and verification JSON paths.")
    annotation_path = os.path.abspath(idc.ARGV[1])
    report_path = os.path.abspath(idc.ARGV[2])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)
    with open(annotation_path, "r", encoding="utf-8") as annotation_file:
        annotations = json.load(annotation_file)
    if annotations.get("input_sha256") != EXPECTED_SHA256:
        raise RuntimeError("Annotation report was not produced from the pinned RF.exe.")

    failures = []
    function_results = []
    for expected in annotations["functions"]:
        ea = int(expected["address"], 16)
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        actual_comment = ida_funcs.get_func_cmt(function, True) if function else ""
        valid = (
            function is not None
            and function.start_ea == ea
            and actual_name == expected["name"]
            and MARKER in (actual_comment or "")
        )
        if not valid:
            failures.append("function %s" % expected["address"])
        function_results.append({
            "address": expected["address"],
            "name": actual_name,
            "verified": valid,
        })

    instruction_results = []
    for expected in annotations["instructions"]:
        ea = int(expected["address"], 16)
        actual_comment = ida_bytes.get_cmt(ea, True) or ""
        valid = ida_bytes.is_code(ida_bytes.get_flags(ea)) and MARKER in actual_comment
        if not valid:
            failures.append("instruction %s" % expected["address"])
        instruction_results.append({
            "address": expected["address"],
            "verified": valid,
        })

    data_results = []
    for expected in annotations["data"]:
        ea = int(expected["address"], 16)
        actual_name = ida_name.get_name(ea) or ""
        actual_comment = ida_bytes.get_cmt(ea, True) or ""
        valid = actual_name == expected["name"] and MARKER in actual_comment
        if not valid:
            failures.append("data %s" % expected["address"])
        data_results.append({
            "address": expected["address"],
            "name": actual_name,
            "verified": valid,
        })

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "database_reopened": True,
        "failure_count": len(failures),
        "failures": failures,
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    if failures:
        raise RuntimeError("Clean-reopen verification failed: %s" % ", ".join(failures))
    print(
        "UNREALRED_SOUND_BACKEND_REOPEN_VERIFY functions=%d instructions=%d data=%d sha256=%s"
        % (
            len(function_results),
            len(instruction_results),
            len(data_results),
            input_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
