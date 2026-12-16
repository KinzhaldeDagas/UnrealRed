"""Read-only verification of the curated UnrealRed annotation merge."""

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
import ida_typeinf
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TYPE_NAMES = (
    "RFFpgunSemanticAction",
    "RFRflSectionId",
    "RFMissionEventType",
    "RFCharacterActiveAnimRecord",
    "RFMaterialPhysicsRecord",
)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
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
        raise RuntimeError("Missing literal tables %s in %s" % (sorted(missing), path))
    return result


def main():
    ida_auto.auto_wait()
    root_text = os.environ.get("UNREALRED_ROOT", "")
    report_path = os.environ.get("UNREALRED_IDA_VERIFY_REPORT", "")
    if not root_text or not report_path:
        raise RuntimeError("UNREALRED_ROOT and UNREALRED_IDA_VERIFY_REPORT are required")

    root = Path(root_text).resolve()
    executable_path = Path(ida_nalt.get_input_file_path()).resolve()
    executable_sha256 = sha256_file(executable_path)
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % executable_sha256)

    main_menu = load_literal_assignments(
        root / "tools/IDA/annotate_main_menu_verified.py", {"FUNCTIONS", "GLOBALS"}
    )
    runtime = load_literal_assignments(
        root / "tools/IDA/annotate_unrealred_runtime_decodes_verified.py",
        {"FUNCTIONS", "GLOBALS", "INSTRUCTIONS"},
    )
    geomod = load_literal_assignments(
        root / "tools/IDA/redfaction_geomod_ida_annotations.py",
        {"FUNCTIONS", "GLOBALS", "INSTRUCTION_COMMENTS"},
    )
    current_owners = load_literal_assignments(
        root / "tools/IDA/unrealred_current_annotation_owners.py",
        {"CURRENT_ANNOTATION_OWNERS"},
    )["CURRENT_ANNOTATION_OWNERS"]
    general_gap = load_literal_assignments(
        root / "tools/IDA/annotate_general_gap_verified_20260830.py",
        {"FUNCTIONS", "GLOBALS", "MARKER"},
    )

    checks = []
    observed_current_owner_addresses = set()

    def check(kind, ea, expected_name, expected_comment, actual_comment):
        current_owner = current_owners.get(ea)
        if current_owner:
            expected_name, expected_comment = current_owner
            observed_current_owner_addresses.add(ea)
        actual_name = idc.get_name(ea) or ""
        checks.append(
            {
                "kind": kind,
                "address": "0x%08X" % ea,
                "expected_name": expected_name or "",
                "actual_name": actual_name,
                "name_ok": not expected_name or actual_name == expected_name,
                "expected_comment": expected_comment,
                "comment_ok": expected_comment in (actual_comment or ""),
            }
        )

    for ea, (name, comment, _) in sorted(main_menu["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        actual_comment = ida_funcs.get_func_cmt(function, True) if function else ""
        check("main_menu_function", ea, name, comment, actual_comment)
    for ea, (name, comment, _) in sorted(main_menu["GLOBALS"].items()):
        check("main_menu_global", ea, name, comment, ida_bytes.get_cmt(ea, True) or "")

    for ea, (name, tag, summary) in sorted(runtime["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        actual_comment = ida_funcs.get_func_cmt(function, True) if function else ""
        expected_comment = "UNREALRED VERIFIED [%s]: %s" % (tag, summary)
        check("runtime_function", ea, name, expected_comment, actual_comment)
    for ea, (name, _, tag, summary) in sorted(runtime["GLOBALS"].items()):
        expected_comment = "UNREALRED VERIFIED [%s]: %s" % (tag, summary)
        check("runtime_global", ea, name, expected_comment, ida_bytes.get_cmt(ea, True) or "")
    for ea, (name, tag, summary) in sorted(runtime["INSTRUCTIONS"].items()):
        expected_comment = "UNREALRED VERIFIED [%s]: %s" % (tag, summary)
        check("runtime_instruction", ea, name, expected_comment, ida_bytes.get_cmt(ea, True) or "")

    for ea, (name, comment) in sorted(geomod["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        actual_comment = ida_funcs.get_func_cmt(function, True) if function else ""
        check("geomod_function", ea, name, comment, actual_comment)
    for ea, name in sorted(geomod["GLOBALS"].items()):
        # Consolidated GeoMod globals are name evidence; not all carry a data comment.
        actual_name = idc.get_name(ea) or ""
        checks.append(
            {
                "kind": "geomod_global",
                "address": "0x%08X" % ea,
                "expected_name": name,
                "actual_name": actual_name,
                "name_ok": actual_name == name,
                "expected_comment": "",
                "comment_ok": True,
            }
        )
    for ea, comment in sorted(geomod["INSTRUCTION_COMMENTS"].items()):
        check("geomod_instruction", ea, None, comment, ida_bytes.get_cmt(ea, True) or "")

    general_marker = general_gap["MARKER"]
    for ea, (name, summary) in sorted(general_gap["FUNCTIONS"].items()):
        function = ida_funcs.get_func(ea)
        actual_comment = ida_funcs.get_func_cmt(function, True) if function else ""
        expected_comment = "%s: %s" % (general_marker, summary)
        check("general_gap_function", ea, name, expected_comment, actual_comment)
    for ea, (name, summary) in sorted(general_gap["GLOBALS"].items()):
        expected_comment = "%s: %s" % (general_marker, summary)
        check(
            "general_gap_global",
            ea,
            name,
            expected_comment,
            ida_bytes.get_cmt(ea, True) or "",
        )

    # A current owner may supersede an old merge entry or introduce an address
    # that the original three tables never covered. Verify both cases strictly.
    for ea, (expected_name, expected_comment) in sorted(current_owners.items()):
        if ea in observed_current_owner_addresses:
            continue
        function = ida_funcs.get_func(ea)
        actual_comment = ida_funcs.get_func_cmt(function, True) if function else ""
        check(
            "current_annotation_owner",
            ea,
            expected_name,
            expected_comment,
            actual_comment,
        )

    type_checks = []
    type_library = ida_typeinf.get_idati()
    for type_name in TYPE_NAMES:
        ordinal = ida_typeinf.get_type_ordinal(type_library, type_name)
        type_checks.append(
            {"name": type_name, "ordinal": int(ordinal), "present": bool(ordinal)}
        )

    patched_bytes = []

    def patched_visitor(ea, file_position, original_value, patched_value):
        patched_bytes.append("0x%08X" % ea)
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, patched_visitor)

    failures = [entry for entry in checks if not entry["name_ok"] or not entry["comment_ok"]]
    failures.extend(entry for entry in type_checks if not entry["present"])
    if patched_bytes:
        failures.append({"patched_bytes": patched_bytes})
    report = {
        "database": idc.get_idb_path(),
        "input_path": str(executable_path),
        "input_sha256": executable_sha256,
        "checks": checks,
        "type_checks": type_checks,
        "patched_bytes": patched_bytes,
        "summary": {
            "check_count": len(checks),
            "current_owner_count": len(current_owners),
            "patched_byte_count": len(patched_bytes),
            "type_count": len(type_checks),
            "failure_count": len(failures),
        },
        "failures": failures,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_ANNOTATION_VERIFY checks=%d types=%d failures=%d"
        % (len(checks), len(type_checks), len(failures))
    )
    if failures:
        raise RuntimeError("Annotation verification failed; inspect the JSON report.")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
