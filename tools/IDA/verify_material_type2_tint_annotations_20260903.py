"""Clean-reopen verifier for retail material type-2 RGB8 tint annotations."""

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
    names = {
        "EXPECTED_EXE_SHA256",
        "MARKER",
        "FUNCTION_EA",
        "FUNCTION_END",
        "FUNCTION_NAME",
        "FUNCTION_BODY_SHA256",
        "FUNCTION_COMMENT",
        "INSTRUCTIONS",
    }
    for node in tree.body:
        if not isinstance(node, ast.Assign) or len(node.targets) != 1:
            continue
        target = node.targets[0]
        if not isinstance(target, ast.Name) or target.id not in names:
            continue
        if target.id == "FUNCTION_COMMENT":
            result[target.id] = eval(
                compile(ast.Expression(node.value), str(path), "eval"),
                {"__builtins__": {}},
                result,
            )
        else:
            result[target.id] = ast.literal_eval(node.value)
    missing = names - set(result)
    if missing:
        raise RuntimeError("Missing annotation tables: %s" % sorted(missing))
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
    tables = load_tables(
        root / "tools/IDA/annotate_material_type2_tint_verified_20260903.py")
    report_path = os.path.abspath(idc.ARGV[1])
    ida_auto.auto_wait()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    function = ida_funcs.get_func(tables["FUNCTION_EA"])
    function_entry = {
        "address": "0x%08X" % tables["FUNCTION_EA"],
        "function_start_ok": bool(
            function and function.start_ea == tables["FUNCTION_EA"]),
        "function_end_ok": bool(
            function and function.end_ea == tables["FUNCTION_END"]),
        "body_hash_ok": body_hash(
            tables["FUNCTION_EA"], tables["FUNCTION_END"])
            == tables["FUNCTION_BODY_SHA256"],
        "name_ok": bool(
            function
            and ida_funcs.get_func_name(tables["FUNCTION_EA"])
            == tables["FUNCTION_NAME"]),
        "comment_ok": bool(
            function
            and tables["FUNCTION_COMMENT"]
            in (ida_funcs.get_func_cmt(function, True) or "")),
    }
    function_entry["verified"] = all(
        value for key, value in function_entry.items() if key.endswith("_ok"))

    instruction_entries = []
    for ea, (expected_bytes, summary) in sorted(tables["INSTRUCTIONS"].items()):
        required_comment = tables["MARKER"] + ": " + summary
        entry = {
            "address": "0x%08X" % ea,
            "bytes_ok": (
                ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex()
            == expected_bytes,
            "comment_ok": required_comment in (ida_bytes.get_cmt(ea, True) or ""),
        }
        entry["verified"] = entry["bytes_ok"] and entry["comment_ok"]
        instruction_entries.append(entry)

    failures = []
    if input_sha != tables["EXPECTED_EXE_SHA256"]:
        failures.append({"input_sha256": input_sha})
    if not function_entry["verified"]:
        failures.append(function_entry)
    failures.extend(
        entry for entry in instruction_entries if not entry["verified"])
    patched = patched_addresses()
    if patched:
        failures.append({"patched_bytes": patched})
    report = {
        "database": idc.get_idb_path(),
        "input_sha256": input_sha,
        "clean_reopen_verified": not failures,
        "failure_count": len(failures),
        "patched_bytes": patched,
        "functions": [function_entry],
        "instructions": instruction_entries,
    }
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_MATERIAL_TYPE2_TINT_VERIFY functions=1 instructions=%d failures=%d"
        % (len(instruction_entries), len(failures))
    )
    if failures:
        raise RuntimeError("Material type-2 tint verification failed")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
