"""Persist the verified retail material type-2 RGB8 tint path into RF.i64."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_idp
import ida_loader
import ida_nalt
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [material-type2-tint-20260903]"
FUNCTION_EA = 0x005D78B0
FUNCTION_END = 0x005D8CAB
FUNCTION_NAME = "rf_d3d8_submit_mesh_faces"
FUNCTION_BODY_SHA256 = "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba"
FUNCTION_COMMENT = (
    MARKER
    + ": Material type 2 is untextured and submits the computed vertex RGB8. "
      "After diffuse lighting and the self-illumination byte floor, it multiplies "
      "R/G/B independently by unsigned material bytes +0x09/+0x0A/+0x0B, divides "
      "each product by 255, truncates toward zero, and stores the low byte."
)

INSTRUCTIONS = {
    0x005D7F62: ("833902", "Admits the type-2-only RGB tint path."),
    0x005D7F7B: ("0fb65109", "Loads the unsigned material red byte at +0x09."),
    0x005D7F7F: ("0fafc2", "Multiplies lit red RGB8 by the material red byte."),
    0x005D7F8E: ("dc3558176300", "Divides the red-byte product by 255."),
    0x005D7FA1: ("0d000c0000", "Selects x87 truncation toward zero for the red quotient."),
    0x005D7FCA: ("884119", "Stores truncated type-2 red into vertex RGB8."),
    0x005D7FDD: ("0fb6510a", "Loads the unsigned material green byte at +0x0A."),
    0x005D7FE1: ("0fafc2", "Multiplies lit green RGB8 by the material green byte."),
    0x005D7FF0: ("dc3558176300", "Divides the green-byte product by 255."),
    0x005D8003: ("0d000c0000", "Selects x87 truncation toward zero for the green quotient."),
    0x005D802C: ("88411a", "Stores truncated type-2 green into vertex RGB8."),
    0x005D803F: ("0fb6510b", "Loads the unsigned material blue byte at +0x0B."),
    0x005D8043: ("0fafc2", "Multiplies lit blue RGB8 by the material blue byte."),
    0x005D8052: ("dc3558176300", "Divides the blue-byte product by 255."),
    0x005D8065: ("0d000c0000", "Selects x87 truncation toward zero for the blue quotient."),
    0x005D808E: ("88411b", "Stores truncated type-2 blue into vertex RGB8."),
}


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


def merge_verified_comment(existing, required):
    if required in (existing or ""):
        return existing or ""
    return (existing + "\n" if existing else "") + required


def main():
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch")
    if patched_addresses():
        raise RuntimeError("RF.i64 contains patched bytes")

    function = ida_funcs.get_func(FUNCTION_EA)
    if not function or function.start_ea != FUNCTION_EA or function.end_ea != FUNCTION_END:
        raise RuntimeError("Mesh submission function boundary mismatch")
    if ida_funcs.get_func_name(FUNCTION_EA) != FUNCTION_NAME:
        raise RuntimeError("Mesh submission function name mismatch")
    if body_hash(FUNCTION_EA, FUNCTION_END) != FUNCTION_BODY_SHA256:
        raise RuntimeError("Mesh submission body hash mismatch")
    for ea, (expected_bytes, _) in sorted(INSTRUCTIONS.items()):
        actual = ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b""
        if actual.hex() != expected_bytes:
            raise RuntimeError("Instruction bytes mismatch at 0x%08X" % ea)

    before_function_comment = ida_funcs.get_func_cmt(function, True) or ""
    merged_function_comment = merge_verified_comment(
        before_function_comment, FUNCTION_COMMENT)
    if merged_function_comment != before_function_comment:
        if not ida_funcs.set_func_cmt(function, merged_function_comment, True):
            raise RuntimeError("Failed to update mesh submission comment")

    instruction_report = []
    for ea, (expected_bytes, summary) in sorted(INSTRUCTIONS.items()):
        required_comment = MARKER + ": " + summary
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        merged_comment = merge_verified_comment(before_comment, required_comment)
        if merged_comment != before_comment and not ida_bytes.set_cmt(ea, merged_comment, True):
            raise RuntimeError("Failed to update instruction comment at 0x%08X" % ea)
        instruction_report.append(
            {
                "address": "0x%08X" % ea,
                "bytes": expected_bytes,
                "before_comment": before_comment,
                "comment": ida_bytes.get_cmt(ea, True) or "",
            }
        )

    if FUNCTION_COMMENT not in (ida_funcs.get_func_cmt(function, True) or ""):
        raise RuntimeError("Function comment readback failed")
    for ea, (_, summary) in INSTRUCTIONS.items():
        if (MARKER + ": " + summary) not in (ida_bytes.get_cmt(ea, True) or ""):
            raise RuntimeError("Instruction comment readback failed at 0x%08X" % ea)
    if patched_addresses():
        raise RuntimeError("Database gained patched bytes")
    if not ida_loader.save_database(None, 0):
        raise RuntimeError("IDA save failed")

    report = {
        "database": idc.get_idb_path(),
        "database_saved": True,
        "input_sha256": input_sha,
        "failure_count": 0,
        "patched_bytes_before": [],
        "patched_bytes_after": patched_addresses(),
        "function": {
            "address": "0x%08X" % FUNCTION_EA,
            "name": ida_funcs.get_func_name(FUNCTION_EA),
            "body_sha256": body_hash(FUNCTION_EA, FUNCTION_END),
            "before_comment": before_function_comment,
            "comment": ida_funcs.get_func_cmt(function, True) or "",
        },
        "instructions": instruction_report,
    }
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_MATERIAL_TYPE2_TINT_ANNOTATED functions=1 instructions=%d failures=0"
        % len(INSTRUCTIONS)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
