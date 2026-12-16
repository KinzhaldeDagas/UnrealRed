"""Conservatively reconcile the consolidated verified GeoMod tables into RF.i64.

Unlike the historical annotator, this pass never force-renames or replaces comments.
It fills only absent/auto names and appends only missing verified comment text.
"""

import ast
import hashlib
import json
import os
import re
import traceback
from pathlib import Path

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import ida_segment
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
AUTO_NAME_PATTERN = re.compile(
    r"^(?:sub|loc|locret|nullsub|unknown_libname|byte|word|dword|qword|flt|dbl|"
    r"tbyte|oword|xmmword|ymmword|zmmword|unk|off|seg|asc|stru|algn)_[0-9A-Fa-f]+$"
)


def hex_ea(ea):
    return "0x%08X" % ea


def is_auto_name(name):
    return not name or bool(AUTO_NAME_PATTERN.match(name))


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def load_tables(path):
    wanted = {"FUNCTIONS", "GLOBALS", "INSTRUCTION_COMMENTS"}
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    tables = {}
    for node in tree.body:
        if not isinstance(node, ast.Assign) or len(node.targets) != 1:
            continue
        target = node.targets[0]
        if isinstance(target, ast.Name) and target.id in wanted:
            tables[target.id] = ast.literal_eval(node.value)
    if set(tables) != wanted:
        raise RuntimeError("Consolidated GeoMod annotation tables are incomplete.")
    return tables


def name_conflict(ea, desired_name):
    existing_ea = idc.get_name_ea_simple(desired_name)
    return existing_ea if existing_ea != idc.BADADDR and existing_ea != ea else None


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

    executable_path = Path(ida_nalt.get_input_file_path()).resolve()
    executable_sha256 = sha256_file(executable_path)
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % executable_sha256)

    source_path = Path(__file__).resolve().with_name("redfaction_geomod_ida_annotations.py")
    tables = load_tables(source_path)

    preflight_failures = []
    for ea, (desired_name, _) in sorted(tables["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            preflight_failures.append("missing function start %s" % hex_ea(ea))
        elif is_auto_name(ida_funcs.get_func_name(ea)) and name_conflict(ea, desired_name):
            preflight_failures.append("function name conflict %s" % desired_name)
    for ea, desired_name in sorted(tables["GLOBALS"].items()):
        if ida_segment.getseg(ea) is None:
            preflight_failures.append("unmapped global %s" % hex_ea(ea))
        elif is_auto_name(idc.get_name(ea)) and name_conflict(ea, desired_name):
            preflight_failures.append("global name conflict %s" % desired_name)
    for ea in sorted(tables["INSTRUCTION_COMMENTS"]):
        if not ida_bytes.is_loaded(ea):
            preflight_failures.append("unloaded instruction %s" % hex_ea(ea))
    if preflight_failures:
        raise RuntimeError("GeoMod annotation preflight failed: " + "; ".join(preflight_failures))

    report = {
        "database": idc.get_idb_path(),
        "database_saved": False,
        "input_path": str(executable_path),
        "input_sha256": executable_sha256,
        "functions": [],
        "globals": [],
        "instructions": [],
    }

    for ea, (desired_name, desired_comment) in sorted(tables["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        before_name = ida_funcs.get_func_name(ea)
        if before_name == desired_name:
            name_status = "existing"
        elif is_auto_name(before_name):
            ok = ida_name.set_name(ea, desired_name, ida_name.SN_NOWARN | ida_name.SN_PUBLIC)
            name_status = "applied" if ok and idc.get_name(ea) == desired_name else "failed"
        else:
            name_status = "conflicting_existing"
        before_comment = ida_funcs.get_func_cmt(function, True) or ""
        new_comment, changed = append_comment(before_comment, desired_comment)
        comment_ok = True if not changed else bool(ida_funcs.set_func_cmt(function, new_comment, True))
        report["functions"].append(
            {
                "address": hex_ea(ea),
                "name_status": name_status,
                "comment_status": "applied" if changed and comment_ok else "existing" if not changed else "failed",
                "name_ok": idc.get_name(ea) == desired_name,
                "comment_ok": desired_comment in (ida_funcs.get_func_cmt(function, True) or ""),
            }
        )

    for ea, desired_name in sorted(tables["GLOBALS"].items()):
        before_name = idc.get_name(ea)
        data_status = "not_requested"
        if before_name == desired_name:
            name_status = "existing"
        elif is_auto_name(before_name):
            # The historical verified pass explicitly establishes only the queue
            # count at 0x6EDE48 as a dword when absent. Other BSS globals are
            # named at their mapped addresses without inventing a wider item.
            created = True
            if ea == 0x006EDE48:
                if ida_bytes.is_data(ida_bytes.get_flags(ea)):
                    data_status = "existing"
                else:
                    created = bool(idc.create_dword(ea))
                    data_status = "applied" if created else "failed"
            ok = created and ida_name.set_name(
                ea, desired_name, ida_name.SN_NOWARN | ida_name.SN_PUBLIC
            )
            name_status = "applied" if ok and idc.get_name(ea) == desired_name else "failed"
        else:
            name_status = "conflicting_existing"
            data_status = "preserved"
        report["globals"].append(
            {
                "address": hex_ea(ea),
                "name_status": name_status,
                "data_status": data_status,
                "name_ok": idc.get_name(ea) == desired_name,
            }
        )

    for ea, desired_comment in sorted(tables["INSTRUCTION_COMMENTS"].items()):
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        new_comment, changed = append_comment(before_comment, desired_comment)
        comment_ok = True if not changed else bool(ida_bytes.set_cmt(ea, new_comment, True))
        report["instructions"].append(
            {
                "address": hex_ea(ea),
                "comment_status": "applied" if changed and comment_ok else "existing" if not changed else "failed",
                "comment_ok": desired_comment in (ida_bytes.get_cmt(ea, True) or ""),
            }
        )

    failures = []
    failures.extend(entry for entry in report["functions"] if not entry["name_ok"] or not entry["comment_ok"])
    failures.extend(entry for entry in report["globals"] if not entry["name_ok"])
    failures.extend(entry for entry in report["instructions"] if not entry["comment_ok"])
    report["failure_count"] = len(failures)
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    if failures:
        raise RuntimeError("GeoMod reconciliation failed; inspect the JSON report.")

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save the reconciled database.")
    report["database_saved"] = True
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GEOMOD_RECONCILE functions=%d globals=%d instructions=%d failures=0"
        % (len(report["functions"]), len(report["globals"]), len(report["instructions"]))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
