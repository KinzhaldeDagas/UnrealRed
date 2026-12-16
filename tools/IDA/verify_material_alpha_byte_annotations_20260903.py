"""Clean-reopen verifier for retail material/pass-alpha byte annotations."""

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
    names = {"EXPECTED_EXE_SHA256", "MARKER", "FUNCTIONS", "INSTRUCTIONS"}
    for node in tree.body:
        if not isinstance(node, ast.Assign) or len(node.targets) != 1:
            continue
        target = node.targets[0]
        if not isinstance(target, ast.Name) or target.id not in names:
            continue
        if target.id in {"FUNCTIONS", "INSTRUCTIONS"}:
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
        root / "tools/IDA/annotate_material_alpha_byte_verified_20260903.py")
    report_path = os.path.abspath(idc.ARGV[1])
    ida_auto.auto_wait()
    input_sha = sha256_file(ida_nalt.get_input_file_path())

    function_entries = []
    for ea, update in sorted(tables["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        entry = {
            "address": "0x%08X" % ea,
            "function_start_ok": bool(function and function.start_ea == ea),
            "function_end_ok": bool(function and function.end_ea == update["end"]),
            "body_hash_ok": body_hash(ea, update["end"]) == update["body_sha256"],
            "name_ok": bool(function and ida_funcs.get_func_name(ea) == update["name"]),
            "comment_ok": bool(
                function
                and update["comment"] in (ida_funcs.get_func_cmt(function, True) or "")),
        }
        entry["verified"] = all(
            value for key, value in entry.items() if key.endswith("_ok"))
        function_entries.append(entry)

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
    failures.extend(entry for entry in function_entries if not entry["verified"])
    failures.extend(entry for entry in instruction_entries if not entry["verified"])
    patched = patched_addresses()
    if patched:
        failures.append({"patched_bytes": patched})
    report = {
        "database": idc.get_idb_path(),
        "input_sha256": input_sha,
        "clean_reopen_verified": not failures,
        "failure_count": len(failures),
        "patched_bytes": patched,
        "functions": function_entries,
        "instructions": instruction_entries,
    }
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_MATERIAL_ALPHA_BYTE_VERIFY functions=%d instructions=%d failures=%d"
        % (len(function_entries), len(instruction_entries), len(failures))
    )
    if failures:
        raise RuntimeError("Material-alpha byte verification failed")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
