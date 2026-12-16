"""Clean-reopen verifier for retail reflection-UV annotations."""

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


def load_tables(path):
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    result = {}
    for node in tree.body:
        if not isinstance(node, ast.Assign) or len(node.targets) != 1 or not isinstance(node.targets[0], ast.Name):
            continue
        name = node.targets[0].id
        if name in {"EXPECTED_EXE_SHA256", "MARKER"}:
            result[name] = ast.literal_eval(node.value)
        elif name in {"FUNCTIONS", "INSTRUCTIONS", "GLOBALS"}:
            result[name] = eval(compile(ast.Expression(node.value), str(path), "eval"),
                                {"__builtins__": {}}, {"MARKER": result["MARKER"]})
    return result


def load_current_owners(path):
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    for node in tree.body:
        if (isinstance(node, ast.Assign) and len(node.targets) == 1 and
                isinstance(node.targets[0], ast.Name) and
                node.targets[0].id == "CURRENT_ANNOTATION_OWNERS"):
            return ast.literal_eval(node.value)
    raise RuntimeError("CURRENT_ANNOTATION_OWNERS is missing from %s" % path)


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
    tables = load_tables(root / "tools/IDA/annotate_reflection_uv_verified_20260903.py")
    current_owners = load_current_owners(
        root / "tools/IDA/unrealred_current_annotation_owners.py")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != tables["EXPECTED_EXE_SHA256"]:
        raise RuntimeError("RF.exe hash mismatch")
    report = {"database": idc.get_idb_path(), "input_sha256": input_sha,
              "clean_reopen_verified": False, "patched_bytes": patched_addresses(),
              "functions": [], "instructions": [], "globals": []}
    for ea, update in sorted(tables["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        expected_name = update["name"]
        expected_comment = update["comment"]
        comment_is_substring = False
        if ea in current_owners:
            expected_name, expected_comment = current_owners[ea]
            comment_is_substring = True
        actual_comment = ida_funcs.get_func_cmt(function, True) if function else ""
        entry = {"address": "0x%08X" % ea,
                 "function_start_ok": bool(function and function.start_ea == ea),
                 "function_end_ok": bool(function and function.end_ea == update["end"]),
                 "body_hash_ok": body_hash(ea, update["end"]) == update["body_sha256"],
                 "name_ok": bool(function and ida_funcs.get_func_name(ea) == expected_name),
                 "comment_ok": bool(function and (
                     expected_comment in (actual_comment or "")
                     if comment_is_substring
                     else (actual_comment or "") == expected_comment))}
        entry["verified"] = all(value for key, value in entry.items() if key.endswith("_ok"))
        report["functions"].append(entry)
    for ea, (expected, comment) in sorted(tables["INSTRUCTIONS"].items()):
        entry = {"address": "0x%08X" % ea,
                 "bytes_ok": (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex() == expected,
                 "comment_ok": (ida_bytes.get_cmt(ea, True) or "") == comment}
        entry["verified"] = entry["bytes_ok"] and entry["comment_ok"]
        report["instructions"].append(entry)
    for ea, update in sorted(tables["GLOBALS"].items()):
        entry = {"address": "0x%08X" % ea,
                 "bytes_ok": (ida_bytes.get_bytes(ea, len(bytes.fromhex(update["bytes"]))) or b"").hex() == update["bytes"],
                 "comment_ok": (ida_bytes.get_cmt(ea, True) or "") == update["comment"]}
        entry["verified"] = entry["bytes_ok"] and entry["comment_ok"]
        report["globals"].append(entry)
    failures = [entry for section in ("functions", "instructions", "globals") for entry in report[section] if not entry["verified"]]
    if report["patched_bytes"]:
        failures.append({"patched_bytes": report["patched_bytes"]})
    report["failure_count"] = len(failures)
    report["clean_reopen_verified"] = not failures
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_REFLECTION_UV_VERIFY functions=%d instructions=%d globals=%d failures=%d" % (len(report["functions"]), len(report["instructions"]), len(report["globals"]), len(failures)))
    if failures:
        raise RuntimeError("Reflection-UV verification failed")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
