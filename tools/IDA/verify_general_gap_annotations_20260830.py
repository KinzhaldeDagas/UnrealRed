"""Clean-reopen verification for the 2026-08-30 general RF.i64 gap pass."""

import ast
import hashlib
import json
import os
import traceback
from pathlib import Path

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_idp
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_hash(start, end):
    return hashlib.sha256(ida_bytes.get_bytes(start, end - start) or b"").hexdigest()


def load_literal_assignments(path, names):
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    result = {}
    for node in tree.body:
        if not isinstance(node, ast.Assign) or len(node.targets) != 1:
            continue
        target = node.targets[0]
        if isinstance(target, ast.Name) and target.id in names:
            result[target.id] = ast.literal_eval(node.value)
    missing = set(names) - set(result)
    if missing:
        raise RuntimeError("Missing literal tables: %s" % sorted(missing))
    return result


def patched_addresses():
    result = []

    def visitor(ea, file_position, original_value, patched_value):
        result.append(hex_ea(ea))
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return result


def abandon_database():
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    root_text = os.environ.get("UNREALRED_ROOT", "")
    if not root_text:
        raise RuntimeError("UNREALRED_ROOT is required")
    root = Path(root_text).resolve()
    tables = load_literal_assignments(
        root / "tools/IDA/annotate_general_gap_verified_20260830.py",
        {"FUNCTIONS", "GLOBALS", "FUNCTION_BODIES", "MARKER"},
    )
    functions = tables["FUNCTIONS"]
    globals_table = tables["GLOBALS"]
    bodies = tables["FUNCTION_BODIES"]
    marker = tables["MARKER"]

    ida_auto.auto_wait()
    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    report = {
        "database": idc.get_idb_path(),
        "clean_reopen_verified": False,
        "input_path": input_path,
        "input_sha256": input_sha256,
        "marker": marker,
        "functions": [],
        "globals": [],
        "patched_bytes": patched_addresses(),
    }

    for ea, (expected_name, summary) in sorted(functions.items()):
        expected_end, expected_hash = bodies[ea]
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        expected_comment = "%s: %s" % (marker, summary)
        entry = {
            "address": hex_ea(ea),
            "end": hex_ea(function.end_ea) if function else None,
            "name": actual_name,
            "function_start_ok": bool(function and function.start_ea == ea),
            "function_end_ok": bool(function and function.end_ea == expected_end),
            "name_ok": actual_name == expected_name,
            "comment_ok": expected_comment in (comment or ""),
            "body_hash_ok": body_hash(ea, expected_end) == expected_hash,
        }
        entry["verified"] = all(
            entry[key]
            for key in (
                "function_start_ok",
                "function_end_ok",
                "name_ok",
                "comment_ok",
                "body_hash_ok",
            )
        )
        report["functions"].append(entry)

    for ea, (expected_name, summary) in sorted(globals_table.items()):
        expected_comment = "%s: %s" % (marker, summary)
        actual_name = idc.get_name(ea) or ""
        comment = ida_bytes.get_cmt(ea, True) or ""
        report["globals"].append({
            "address": hex_ea(ea),
            "name": actual_name,
            "name_ok": actual_name == expected_name,
            "comment_ok": expected_comment in comment,
            "verified": actual_name == expected_name and expected_comment in comment,
        })

    failures = [
        entry
        for section in ("functions", "globals")
        for entry in report[section]
        if not entry["verified"]
    ]
    if report["patched_bytes"]:
        failures.append({"patched_bytes": report["patched_bytes"]})
    report["failure_count"] = len(failures)
    report["clean_reopen_verified"] = not failures
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_GENERAL_GAP_VERIFY functions=%d globals=%d failures=%d"
        % (len(report["functions"]), len(report["globals"]), len(failures))
    )
    if failures:
        raise RuntimeError("General-gap clean-reopen verification failed")


try:
    main()
    abandon_database()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    abandon_database()
    idc.qexit(1)
