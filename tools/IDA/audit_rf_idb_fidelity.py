"""Read-only structural and annotation-fidelity audit for the canonical RF.exe IDB."""

import collections
import hashlib
import json
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_entry
import ida_funcs
import ida_ida
import ida_idaapi
import ida_idp
import ida_name
import ida_nalt
import ida_segment
import ida_typeinf
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
AUTO_NAME_PATTERN = re.compile(
    r"^(?:sub|loc|locret|nullsub|unknown_libname|byte|word|dword|qword|flt|dbl|"
    r"tbyte|oword|xmmword|ymmword|zmmword|unk|off|seg|asc|stru|algn)_[0-9A-Fa-f]+$"
)
VERIFIED_PATTERN = re.compile(r"^UNREALRED VERIFIED \[([^\]]+)\]: (.+)$")


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def hex_ea(ea):
    return "0x%08X" % ea


def is_auto_name(name):
    return not name or bool(AUTO_NAME_PATTERN.match(name))


def comment_analysis(comment):
    lines = [line.strip() for line in (comment or "").splitlines() if line.strip()]
    counts = collections.Counter(lines)
    duplicate_lines = sorted(line for line, count in counts.items() if count > 1)
    verified_by_tag = collections.defaultdict(set)
    for line in lines:
        match = VERIFIED_PATTERN.match(line)
        if match:
            verified_by_tag[match.group(1)].add(match.group(2))
    conflicting_tags = {
        tag: sorted(summaries)
        for tag, summaries in verified_by_tag.items()
        if len(summaries) > 1
    }
    return {
        "line_count": len(lines),
        "duplicate_lines": duplicate_lines,
        "conflicting_verified_tags": conflicting_tags,
        "verified_line_count": sum(len(values) for values in verified_by_tag.values()),
    }


def main():
    ida_auto.auto_wait()
    report_path = os.environ.get("UNREALRED_IDB_FIDELITY_REPORT", "")
    if not report_path:
        raise RuntimeError("UNREALRED_IDB_FIDELITY_REPORT is required")

    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)

    patched_bytes = []

    def patched_visitor(ea, file_position, original_value, patched_value):
        patched_bytes.append(
            {
                "address": hex_ea(ea),
                "file_position": int(file_position),
                "original_value": int(original_value),
                "patched_value": int(patched_value),
            }
        )
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, patched_visitor)

    segments = []
    for segment_ea in idautils.Segments():
        segment = ida_segment.getseg(segment_ea)
        segments.append(
            {
                "start": hex_ea(segment.start_ea),
                "end": hex_ea(segment.end_ea),
                "size": int(segment.end_ea - segment.start_ea),
                "name": ida_segment.get_segm_name(segment),
                "class": ida_segment.get_segm_class(segment),
                "permissions": int(segment.perm),
                "bitness": int(segment.bitness),
            }
        )

    functions = []
    malformed_functions = []
    user_typed_functions = []
    rf_named_functions = []
    duplicate_comment_functions = []
    conflicting_comment_functions = []
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        name = ida_funcs.get_func_name(function_ea)
        flags = ida_bytes.get_flags(function_ea)
        comment = ida_funcs.get_func_cmt(function, True) or ""
        analysis = comment_analysis(comment)
        entry = {
            "address": hex_ea(function_ea),
            "end": hex_ea(function.end_ea),
            "size": int(function.end_ea - function_ea),
            "name": name,
            "auto_name": is_auto_name(name),
            "user_name": bool(ida_bytes.has_user_name(flags)),
            "prototype": idc.get_type(function_ea) or "",
            "user_type": bool(ida_nalt.is_userti(function_ea)),
            "repeatable_comment": comment,
            "comment_analysis": analysis,
        }
        functions.append(entry)
        if function.end_ea <= function_ea or not ida_bytes.is_code(flags):
            malformed_functions.append(entry)
        if entry["user_type"]:
            user_typed_functions.append(entry)
        if name.startswith("rf_"):
            rf_named_functions.append(entry)
        if analysis["duplicate_lines"]:
            duplicate_comment_functions.append(entry)
        if analysis["conflicting_verified_tags"]:
            conflicting_comment_functions.append(entry)

    names = []
    rf_names_not_at_function_start = []
    user_names_not_at_item_head = []
    for ea, name in idautils.Names():
        flags = ida_bytes.get_flags(ea)
        function = ida_funcs.get_func(ea)
        at_function_start = bool(function and function.start_ea == ea)
        item_head = ida_bytes.get_item_head(ea)
        entry = {
            "address": hex_ea(ea),
            "name": name,
            "user_name": bool(ida_bytes.has_user_name(flags)),
            "at_function_start": at_function_start,
            "function_start": hex_ea(function.start_ea) if function else "",
            "item_head": hex_ea(item_head),
            "item_size": int(ida_bytes.get_item_size(ea)),
            "is_code": bool(ida_bytes.is_code(flags)),
            "is_data": bool(ida_bytes.is_data(flags)),
            "prototype": idc.get_type(ea) or "",
            "user_type": bool(ida_nalt.is_userti(ea)),
            "repeatable_comment": ida_bytes.get_cmt(ea, True) or "",
        }
        names.append(entry)
        if name.startswith("rf_") and not at_function_start:
            rf_names_not_at_function_start.append(entry)
        if entry["user_name"] and item_head != ea:
            user_names_not_at_item_head.append(entry)

    entry_points = []
    for index in range(ida_entry.get_entry_qty()):
        ordinal = ida_entry.get_entry_ordinal(index)
        ea = ida_entry.get_entry(ordinal)
        entry_points.append(
            {
                "ordinal": int(ordinal),
                "address": hex_ea(ea),
                "name": ida_entry.get_entry_name(ordinal) or "",
            }
        )

    local_types = []
    type_library = ida_typeinf.get_idati()
    ordinal_limit = ida_typeinf.get_ordinal_limit(type_library)
    for ordinal in range(1, ordinal_limit):
        name = ida_typeinf.get_numbered_type_name(type_library, ordinal)
        if name:
            local_types.append({"ordinal": ordinal, "name": name})

    summary = {
        "input_hash_ok": input_sha256 == EXPECTED_SHA256,
        "patched_byte_count": len(patched_bytes),
        "segment_count": len(segments),
        "function_count": len(functions),
        "malformed_function_count": len(malformed_functions),
        "named_symbol_count": len(names),
        "user_named_symbol_count": sum(1 for entry in names if entry["user_name"]),
        "rf_named_function_count": len(rf_named_functions),
        "rf_name_not_at_function_start_count": len(rf_names_not_at_function_start),
        "user_name_not_at_item_head_count": len(user_names_not_at_item_head),
        "user_typed_function_count": len(user_typed_functions),
        "duplicate_comment_function_count": len(duplicate_comment_functions),
        "conflicting_verified_comment_function_count": len(conflicting_comment_functions),
        "local_type_count": len(local_types),
    }
    report = {
        "database": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "expected_sha256": EXPECTED_SHA256,
        "image_base": hex_ea(ida_nalt.get_imagebase()),
        "start_ea": hex_ea(ida_ida.inf_get_start_ea()),
        "entry_points": entry_points,
        "summary": summary,
        "patched_bytes": patched_bytes,
        "segments": segments,
        "malformed_functions": malformed_functions,
        "rf_names_not_at_function_start": rf_names_not_at_function_start,
        "user_names_not_at_item_head": user_names_not_at_item_head,
        "duplicate_comment_functions": duplicate_comment_functions,
        "conflicting_verified_comment_functions": conflicting_comment_functions,
        "user_typed_functions": user_typed_functions,
        "rf_named_functions": rf_named_functions,
        "local_types": local_types,
        "functions": functions,
        "names": names,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "RF_IDB_FIDELITY functions=%d rf_names=%d patches=%d malformed=%d "
        "duplicate_comments=%d conflicting_tags=%d user_types=%d"
        % (
            summary["function_count"],
            summary["rf_named_function_count"],
            summary["patched_byte_count"],
            summary["malformed_function_count"],
            summary["duplicate_comment_function_count"],
            summary["conflicting_verified_comment_function_count"],
            summary["user_typed_function_count"],
        )
    )
    if not summary["input_hash_ok"]:
        raise RuntimeError("RF.exe input hash mismatch")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
