"""Audit decoded UnrealRed evidence against the canonical RF.exe IDA database.

Run under IDAPython with UNREALRED_ROOT and UNREALRED_IDA_AUDIT_REPORT set.
This script is deliberately read-only: it never creates functions, names, types, or
comments and never saves the database.
"""

import hashlib
import json
import os
import re
import traceback
from pathlib import Path

import ida_auto
import ida_bytes
import ida_funcs
import ida_idp
import ida_name
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
ADDRESS_PATTERN = re.compile(r"(?i)(?:0x|sub_)([0-9a-f]{6,8})")
DOCUMENTED_NAME_PATTERN = re.compile(r"`(rf_[A-Za-z0-9_]+)`")
AUTO_NAME_PATTERN = re.compile(
    r"^(?:sub|loc|locret|nullsub|unknown_libname|byte|word|dword|qword|flt|dbl|"
    r"tbyte|oword|xmmword|ymmword|zmmword|unk|off|seg|asc|stru|algn)_[0-9A-Fa-f]+$"
)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def is_auto_name(name):
    return not name or bool(AUTO_NAME_PATTERN.match(name))


def source_files(root):
    patterns = (
        "reversed/reports/*.md",
        "reversed/ida/*.md",
        "Source/UnrealRed/**/*.cpp",
        "Source/UnrealRed/**/*.h",
    )
    result = []
    for pattern in patterns:
        result.extend(root.glob(pattern))
    return sorted(set(result), key=lambda path: str(path).lower())


def nearest_documented_name(line, match_start):
    prefix = line[max(0, match_start - 180):match_start]
    names = DOCUMENTED_NAME_PATTERN.findall(prefix)
    return names[-1] if names else ""


def main():
    ida_auto.auto_wait()
    root_text = os.environ.get("UNREALRED_ROOT", "")
    report_path = os.environ.get("UNREALRED_IDA_AUDIT_REPORT", "")
    if not root_text or not report_path:
        raise RuntimeError("UNREALRED_ROOT and UNREALRED_IDA_AUDIT_REPORT are required")

    root = Path(root_text).resolve()
    executable_path = Path(ida_nalt.get_input_file_path()).resolve()
    executable_sha256 = sha256_file(executable_path)
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "Unexpected RF.exe SHA-256 %s for %s" % (executable_sha256, executable_path)
        )

    references = {}
    for path in source_files(root):
        try:
            lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        except OSError:
            continue
        relative_path = str(path.relative_to(root))
        for line_number, line in enumerate(lines, 1):
            for match in ADDRESS_PATTERN.finditer(line):
                ea = int(match.group(1), 16)
                if ea < 0x00400000 or ea >= 0x02000000:
                    continue
                entry = references.setdefault(ea, [])
                if len(entry) >= 12:
                    continue
                entry.append(
                    {
                        "file": relative_path,
                        "line": line_number,
                        "spelling": match.group(0),
                        "documented_name": nearest_documented_name(line, match.start()),
                        "context": line.strip()[:600],
                    }
                )

    function_groups = {}
    nonfunction_references = []
    for ea, evidence in sorted(references.items()):
        function = ida_funcs.get_func(ea)
        if not function:
            nonfunction_references.append(
                {
                    "address": "0x%08X" % ea,
                    "current_name": idc.get_name(ea),
                    "is_code": bool(ida_bytes.is_code(ida_bytes.get_flags(ea))),
                    "is_data": bool(ida_bytes.is_data(ida_bytes.get_flags(ea))),
                    "comment": ida_bytes.get_cmt(ea, True) or "",
                    "evidence": evidence,
                }
            )
            continue
        group = function_groups.setdefault(function.start_ea, [])
        group.extend(evidence)

    functions = []
    missing_documented_names = []
    for function_ea, evidence in sorted(function_groups.items()):
        function = ida_funcs.get_func(function_ea)
        current_name = ida_funcs.get_func_name(function_ea)
        documented_names = sorted(
            {
                item["documented_name"]
                for item in evidence
                if item.get("documented_name")
            }
        )
        entry = {
            "address": "0x%08X" % function_ea,
            "end_address": "0x%08X" % function.end_ea,
            "current_name": current_name,
            "auto_name": is_auto_name(current_name),
            "prototype": idc.get_type(function_ea) or "",
            "repeatable_comment": ida_funcs.get_func_cmt(function, True) or "",
            "documented_names": documented_names,
            "references": evidence[:24],
            "code_reference_count": sum(1 for _ in idautils.CodeRefsTo(function_ea, False)),
        }
        functions.append(entry)
        if entry["auto_name"] and documented_names:
            missing_documented_names.append(entry)

    report = {
        "database": idc.get_idb_path(),
        "input_path": str(executable_path),
        "input_sha256": executable_sha256,
        "source_file_count": len(source_files(root)),
        "unique_address_count": len(references),
        "referenced_function_count": len(functions),
        "auto_named_referenced_function_count": sum(
            1 for entry in functions if entry["auto_name"]
        ),
        "missing_documented_name_count": len(missing_documented_names),
        "missing_documented_names": missing_documented_names,
        "functions": functions,
        "nonfunction_references": nonfunction_references,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_DECODED_ANNOTATION_AUDIT files=%d addresses=%d functions=%d "
        "auto=%d documented_name_gaps=%d nonfunctions=%d"
        % (
            report["source_file_count"],
            report["unique_address_count"],
            report["referenced_function_count"],
            report["auto_named_referenced_function_count"],
            report["missing_documented_name_count"],
            len(nonfunction_references),
        )
    )


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
