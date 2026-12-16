"""Clean-reopen verifier for the 2026-09-03 RF.i64 correction pass."""

import ast
import hashlib
import json
import os
import traceback
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from unrealred_annotation_contracts import (
    current_function_name, function_contract_present, required_contract_lines_present,
)

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_idp
import ida_nalt
import idc


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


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


def body_hash(start, end):
    return hashlib.sha256(ida_bytes.get_bytes(start, end - start) or b"").hexdigest()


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
        raise RuntimeError("Expected JSON report path as argv[1]")
    root_text = os.environ.get("UNREALRED_ROOT", "")
    if not root_text:
        raise RuntimeError("UNREALRED_ROOT is required")
    root = Path(root_text).resolve()
    tables = load_literal_assignments(
        root / "tools/IDA/annotate_correction_pass_verified_20260903.py",
        {"EXPECTED_SHA256", "FUNCTIONS", "INSTRUCTIONS"},
    )
    expected_sha256 = tables["EXPECTED_SHA256"]
    functions = tables["FUNCTIONS"]
    instructions = tables["INSTRUCTIONS"]
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)

    ida_auto.auto_wait()
    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != expected_sha256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    report = {
        "database": idc.get_idb_path(),
        "clean_reopen_verified": False,
        "input_path": input_path,
        "input_sha256": input_sha256,
        "functions": [],
        "instructions": [],
        "patched_bytes": patched_addresses(),
    }

    for ea, update in sorted(functions.items()):
        function = ida_funcs.get_func(ea)
        entry = {
            "address": hex_ea(ea),
            "function_start_ok": bool(function and function.start_ea == ea),
            "function_end_ok": bool(function and function.end_ea == update["end"]),
            "body_hash_ok": body_hash(ea, update["end"]) == update["body_sha256"],
            "name": ida_funcs.get_func_name(ea) if function else "",
            "name_ok": bool(function and ida_funcs.get_func_name(ea) == current_function_name(ea, update["name"])),
            "comment_ok": bool(
                function and function_contract_present(ea, ida_funcs.get_func_cmt(function, True), update["comment"])
            ),
        }
        entry["verified"] = all(
            entry[key]
            for key in (
                "function_start_ok",
                "function_end_ok",
                "body_hash_ok",
                "name_ok",
                "comment_ok",
            )
        )
        report["functions"].append(entry)

    for ea, update in sorted(instructions.items()):
        actual_bytes = (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex()
        entry = {
            "address": hex_ea(ea),
            "bytes_ok": actual_bytes == update["bytes"],
            "comment_ok": required_contract_lines_present(ida_bytes.get_cmt(ea, True), update["comment"]),
        }
        entry["verified"] = entry["bytes_ok"] and entry["comment_ok"]
        report["instructions"].append(entry)

    failures = [
        entry
        for section in ("functions", "instructions")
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
        "UNREALRED_CORRECTION_PASS_VERIFY functions=%d instructions=%d failures=%d"
        % (len(report["functions"]), len(report["instructions"]), len(failures))
    )
    if failures:
        raise RuntimeError("Correction-pass clean-reopen verification failed")


try:
    main()
    abandon_database()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    abandon_database()
    idc.qexit(1)
