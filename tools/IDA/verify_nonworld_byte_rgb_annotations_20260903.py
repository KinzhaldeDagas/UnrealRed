"""Clean-reopen verifier for the RF non-world byte-RGB annotations."""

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


def load_tables(path):
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    result = {}
    for node in tree.body:
        if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
            name = node.targets[0].id
            if name in {"EXPECTED_EXE_SHA256", "MARKER"}:
                result[name] = ast.literal_eval(node.value)
            elif name in {"FUNCTIONS", "INSTRUCTIONS"}:
                expression = ast.Expression(node.value)
                result[name] = eval(
                    compile(expression, str(path), "eval"),
                    {"__builtins__": {}},
                    {"MARKER": result["MARKER"]},
                )
    return result


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_hash(start, end):
    return hashlib.sha256(ida_bytes.get_bytes(start, end - start) or b"").hexdigest()


def patched_addresses():
    result = []
    def visitor(ea, _file_position, _original_value, _patched_value):
        result.append("0x%08X" % ea)
        return 0
    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return result


def main():
    root = Path(os.environ["UNREALRED_ROOT"]).resolve()
    tables = load_tables(root / "tools/IDA/annotate_nonworld_byte_rgb_verified_20260903.py")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != tables["EXPECTED_EXE_SHA256"]:
        raise RuntimeError("RF.exe hash mismatch")
    report = {"database": idc.get_idb_path(), "input_sha256": input_sha,
              "clean_reopen_verified": False, "patched_bytes": patched_addresses(),
              "functions": [], "instructions": []}
    for ea, update in sorted(tables["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        entry = {"address": "0x%08X" % ea,
                 "function_start_ok": bool(function and function.start_ea == ea),
                 "function_end_ok": bool(function and function.end_ea == update["end"]),
                 "body_hash_ok": body_hash(ea, update["end"]) == update["body_sha256"],
                 "name_ok": bool(function and ida_funcs.get_func_name(ea) == current_function_name(ea, update["name"])),
                 "comment_ok": bool(function and function_contract_present(ea, ida_funcs.get_func_cmt(function, True), update["comment"]))}
        entry["verified"] = all(value for key, value in entry.items() if key.endswith("_ok"))
        report["functions"].append(entry)
    for ea, (expected_bytes, comment) in sorted(tables["INSTRUCTIONS"].items()):
        entry = {"address": "0x%08X" % ea,
                 "bytes_ok": (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex() == expected_bytes,
                 "comment_ok": required_contract_lines_present(ida_bytes.get_cmt(ea, True), comment)}
        entry["verified"] = entry["bytes_ok"] and entry["comment_ok"]
        report["instructions"].append(entry)
    failures = [entry for section in ("functions", "instructions") for entry in report[section] if not entry["verified"]]
    if report["patched_bytes"]:
        failures.append({"patched_bytes": report["patched_bytes"]})
    report["failure_count"] = len(failures)
    report["clean_reopen_verified"] = not failures
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_NONWORLD_BYTE_RGB_VERIFY functions=%d instructions=%d failures=%d" % (len(report["functions"]), len(report["instructions"]), len(failures)))
    if failures:
        raise RuntimeError("Non-world byte-RGB verification failed")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
