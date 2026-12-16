"""Clean-reopen verifier for material type-1 additive composition annotations."""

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
    names = {"EXPECTED_EXE_SHA256", "MARKER", "FUNCTIONS", "INSTRUCTIONS"}
    result = {}
    for node in tree.body:
        if not isinstance(node, ast.Assign) or len(node.targets) != 1:
            continue
        target = node.targets[0]
        if isinstance(target, ast.Name) and target.id in names:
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


def patched_addresses():
    result = []
    ida_bytes.visit_patched_bytes(
        0,
        ida_idaapi.BADADDR,
        lambda ea, _fp, _ov, _pv: result.append("0x%08X" % ea) or 0,
    )
    return result


def main():
    root = Path(os.environ["UNREALRED_ROOT"]).resolve()
    tables = load_tables(root / "tools/IDA/annotate_material_type1_additive_composition_verified_20260903.py")
    report_path = os.path.abspath(idc.ARGV[1])
    ida_auto.auto_wait()
    failures = []
    functions = []
    for ea, expected in sorted(tables["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        body = b"" if not function else (
            ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b"")
        required = tables["MARKER"] + ": " + expected["summary"]
        entry = {
            "address": "0x%08X" % ea,
            "boundary_ok": bool(function and function.start_ea == ea and function.end_ea == expected["end"]),
            "name_ok": bool(function and ida_funcs.get_func_name(ea) == expected["name"]),
            "body_hash_ok": hashlib.sha256(body).hexdigest() == expected["body_sha256"],
            "comment_ok": bool(function and required in (ida_funcs.get_func_cmt(function, True) or "")),
        }
        entry["verified"] = all(value for key, value in entry.items() if key.endswith("_ok"))
        functions.append(entry)
        if not entry["verified"]:
            failures.append(entry)

    instructions = []
    for ea, (expected_bytes, summary) in sorted(tables["INSTRUCTIONS"].items()):
        required = tables["MARKER"] + ": " + summary
        entry = {
            "address": "0x%08X" % ea,
            "bytes_ok": (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex() == expected_bytes,
            "comment_ok": required in (ida_bytes.get_cmt(ea, True) or ""),
        }
        entry["verified"] = entry["bytes_ok"] and entry["comment_ok"]
        instructions.append(entry)
        if not entry["verified"]:
            failures.append(entry)

    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != tables["EXPECTED_EXE_SHA256"]:
        failures.append({"input_sha256": input_sha})
    patched = patched_addresses()
    if patched:
        failures.append({"patched_bytes": patched})
    report = {
        "database": idc.get_idb_path(),
        "input_sha256": input_sha,
        "clean_reopen_verified": not failures,
        "failure_count": len(failures),
        "patched_bytes": patched,
        "functions": functions,
        "instructions": instructions,
        "failures": failures,
    }
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_MATERIAL_TYPE1_ADDITIVE_VERIFY functions=%d instructions=%d failures=%d" % (
        len(functions), len(instructions), len(failures)))
    if failures:
        raise RuntimeError("Material type-1 additive composition verification failed")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
