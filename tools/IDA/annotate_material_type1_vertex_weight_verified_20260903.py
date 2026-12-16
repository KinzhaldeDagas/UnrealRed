"""Persist the verified retail type-1 per-slot vertex RGB8 weighting into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type1-vertex-weight-20260903]"
FUNCTION_EA = 0x005D78B0
FUNCTION_END = 0x005D8CAB
FUNCTION_NAME = "rf_d3d8_submit_mesh_faces"
FUNCTION_BODY_SHA256 = "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba"
FUNCTION_COMMENT = (
    MARKER
    + ": Type 1 evaluates one clamped crossfade w, then constructs two separate "
      "textured passes. For every vertex it multiplies each already-lit unsigned "
      "RGB8 channel by 1-w for slot 0 and by w for slot 1, forces x87 truncation "
      "toward zero, and stores the low byte before each slot is submitted."
)

INSTRUCTIONS = {
    0x005D8449: ("e83211ffff", "Evaluates the clamped type-1 texture crossfade w."),
    0x005D8454: ("d9853cffffff", "Loads w for construction of the slot-0 complement."),
    0x005D845C: ("dee1", "Computes the slot-0 weight 1-w; slot 1 retains w."),
    0x005D851D: ("0fb64819", "Loads one vertex's unsigned lit red byte for slot 0."),
    0x005D852D: ("d88d38ffffff", "Multiplies slot-0 red by 1-w."),
    0x005D8540: ("0d000c0000", "Forces truncation toward zero for slot-0 red."),
    0x005D8551: ("db9d50feffff", "Converts the weighted slot-0 red to an integer."),
    0x005D856D: ("88512c", "Stores truncated slot-0 red in the submitted vertex."),
    0x005D8583: ("0fb6511a", "Loads one vertex's unsigned lit green byte for slot 0."),
    0x005D8593: ("d88d38ffffff", "Multiplies slot-0 green by 1-w."),
    0x005D85A6: ("0d000c0000", "Forces truncation toward zero for slot-0 green."),
    0x005D85B7: ("db9d40feffff", "Converts the weighted slot-0 green to an integer."),
    0x005D85D3: ("88422d", "Stores truncated slot-0 green in the submitted vertex."),
    0x005D85E9: ("0fb6421b", "Loads one vertex's unsigned lit blue byte for slot 0."),
    0x005D85F9: ("d88d38ffffff", "Multiplies slot-0 blue by 1-w."),
    0x005D860C: ("0d000c0000", "Forces truncation toward zero for slot-0 blue."),
    0x005D861D: ("db9d30feffff", "Converts the weighted slot-0 blue to an integer."),
    0x005D8639: ("88482e", "Stores truncated slot-0 blue in the submitted vertex."),
    0x005D87B8: ("0fb65119", "Loads one vertex's unsigned lit red byte for slot 1."),
    0x005D87C8: ("d88d3cffffff", "Multiplies slot-1 red by w."),
    0x005D87DB: ("0d000c0000", "Forces truncation toward zero for slot-1 red."),
    0x005D87EC: ("db9d1cfeffff", "Converts the weighted slot-1 red to an integer."),
    0x005D8808: ("88422c", "Stores truncated slot-1 red in the submitted vertex."),
    0x005D881E: ("0fb6421a", "Loads one vertex's unsigned lit green byte for slot 1."),
    0x005D882E: ("d88d3cffffff", "Multiplies slot-1 green by w."),
    0x005D8841: ("0d000c0000", "Forces truncation toward zero for slot-1 green."),
    0x005D8852: ("db9d0cfeffff", "Converts the weighted slot-1 green to an integer."),
    0x005D886E: ("88482d", "Stores truncated slot-1 green in the submitted vertex."),
    0x005D8884: ("0fb6481b", "Loads one vertex's unsigned lit blue byte for slot 1."),
    0x005D8894: ("d88d3cffffff", "Multiplies slot-1 blue by w."),
    0x005D88A7: ("0d000c0000", "Forces truncation toward zero for slot-1 blue."),
    0x005D88B8: ("db9dfcfdffff", "Converts the weighted slot-1 blue to an integer."),
    0x005D88D4: ("88512e", "Stores truncated slot-1 blue in the submitted vertex."),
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


def merge_comment(existing, required):
    if required in (existing or ""):
        return existing or ""
    return (existing + "\n" if existing else "") + required


def main():
    report_path = os.path.abspath(idc.ARGV[1])
    ida_auto.auto_wait()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch")
    if patched_addresses():
        raise RuntimeError("RF.i64 contains patched bytes")
    function = ida_funcs.get_func(FUNCTION_EA)
    if not function or function.start_ea != FUNCTION_EA or function.end_ea != FUNCTION_END:
        raise RuntimeError("Mesh submission boundary mismatch")
    if ida_funcs.get_func_name(FUNCTION_EA) != FUNCTION_NAME:
        raise RuntimeError("Mesh submission name mismatch")
    if body_hash(FUNCTION_EA, FUNCTION_END) != FUNCTION_BODY_SHA256:
        raise RuntimeError("Mesh submission body mismatch")

    before_function_comment = ida_funcs.get_func_cmt(function, True) or ""
    merged = merge_comment(before_function_comment, FUNCTION_COMMENT)
    if merged != before_function_comment and not ida_funcs.set_func_cmt(function, merged, True):
        raise RuntimeError("Failed to update mesh submission comment")

    instruction_report = []
    for ea, (expected_bytes, summary) in sorted(INSTRUCTIONS.items()):
        actual = ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b""
        if actual.hex() != expected_bytes:
            raise RuntimeError("Instruction mismatch at 0x%08X" % ea)
        required = MARKER + ": " + summary
        before = ida_bytes.get_cmt(ea, True) or ""
        merged = merge_comment(before, required)
        if merged != before and not ida_bytes.set_cmt(ea, merged, True):
            raise RuntimeError("Failed to update instruction at 0x%08X" % ea)
        instruction_report.append({
            "address": "0x%08X" % ea,
            "bytes": expected_bytes,
            "before_comment": before,
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

    if FUNCTION_COMMENT not in (ida_funcs.get_func_cmt(function, True) or ""):
        raise RuntimeError("Function comment readback failed")
    for ea, (_, summary) in INSTRUCTIONS.items():
        if (MARKER + ": " + summary) not in (ida_bytes.get_cmt(ea, True) or ""):
            raise RuntimeError("Instruction readback failed at 0x%08X" % ea)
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
    print("UNREALRED_MATERIAL_TYPE1_VERTEX_WEIGHT_ANNOTATED instructions=%d failures=0" % len(INSTRUCTIONS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
