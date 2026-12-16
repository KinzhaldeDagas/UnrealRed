"""Persist verified material type-1 additive depth semantics into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type1-additive-depth-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "Depth/alpha selector 1 disables alpha testing, maps renderer depth mode 0/1/2 to D3DZB_TRUE/D3DZB_USEW/D3DZB_FALSE, and always disables depth writes. This state is independent of a submitted mesh section's no-depth presentation request.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "Material type 1 with flag +8 loads the same fixed packed state at 0x0187CC60 for slot 0 and slot 1. There is no alternate per-section depth-state selection inside either additive branch.",
    },
}

INSTRUCTIONS = {
    0x005D2704: ("837dd405", "Dispatches the six-entry packed depth/alpha selector."),
    0x005D276C: ("6a00", "Selector 1 writes D3DRS_ALPHATESTENABLE false."),
    0x005D2786: ("833d1ccd870100", "Selector 1 begins mapping renderer depth mode 0/1/2."),
    0x005D278F: ("c745d001000000", "Renderer depth mode 0 maps to D3DZB_TRUE."),
    0x005D2798: ("8b0d1ccd8701", "Loads a nonzero renderer depth mode for selector-1 mapping."),
    0x005D27A8: ("83c102", "Completes the mapping: mode 1 to D3DZB_USEW and mode 2 to D3DZB_FALSE."),
    0x005D27B2: ("6a07", "Selector 1 writes the mapped value to D3DRS_ZENABLE."),
    0x005D27CA: ("6a00", "Selector 1 supplies false for the depth-write state."),
    0x005D27CC: ("6a0e", "Selector 1 writes D3DRS_ZWRITEENABLE false."),
    0x0062DFC5: ("6a01", "The type-1 additive packed state selects depth/alpha mode 1."),
    0x0062DFD4: ("e8078fdeff", "Packs the fixed type-1 additive state into 0x0187CC60."),
    0x005D8691: ("8b1560cc8701", "The slot-0 +8 branch loads the fixed additive state."),
    0x005D86A0: ("e8db60faff", "Slot 0 submits through that fixed state."),
    0x005D88F2: ("8b0d60cc8701", "The slot-1 +8 branch loads the same fixed additive state."),
    0x005D8901: ("e87a5efaff", "Slot 1 submits through that fixed state."),
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_hash(function):
    body = ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b""
    return hashlib.sha256(body).hexdigest()


def patched_addresses():
    result = []
    ida_bytes.visit_patched_bytes(
        0,
        ida_idaapi.BADADDR,
        lambda ea, _fp, _ov, _pv: result.append("0x%08X" % ea) or 0,
    )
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

    function_report = []
    for ea, expected in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea or function.end_ea != expected["end"]:
            raise RuntimeError("Function boundary mismatch at 0x%08X" % ea)
        if ida_funcs.get_func_name(ea) != expected["name"]:
            raise RuntimeError("Function name mismatch at 0x%08X" % ea)
        if body_hash(function) != expected["body_sha256"]:
            raise RuntimeError("Function body mismatch at 0x%08X" % ea)
        required = MARKER + ": " + expected["summary"]
        before = ida_funcs.get_func_cmt(function, True) or ""
        merged = merge_comment(before, required)
        if merged != before and not ida_funcs.set_func_cmt(function, merged, True):
            raise RuntimeError("Function comment write failed at 0x%08X" % ea)
        function_report.append({
            "address": "0x%08X" % ea,
            "name": expected["name"],
            "body_sha256": body_hash(function),
            "before_comment": before,
            "comment": ida_funcs.get_func_cmt(function, True) or "",
        })

    instruction_report = []
    for ea, (expected_bytes, summary) in sorted(INSTRUCTIONS.items()):
        actual = ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b""
        if actual.hex() != expected_bytes:
            raise RuntimeError("Instruction mismatch at 0x%08X: %s" % (ea, actual.hex()))
        required = MARKER + ": " + summary
        before = ida_bytes.get_cmt(ea, True) or ""
        merged = merge_comment(before, required)
        if merged != before and not ida_bytes.set_cmt(ea, merged, True):
            raise RuntimeError("Instruction comment write failed at 0x%08X" % ea)
        instruction_report.append({
            "address": "0x%08X" % ea,
            "bytes": expected_bytes,
            "before_comment": before,
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

    if patched_addresses():
        raise RuntimeError("Database gained patched bytes")
    if not ida_loader.save_database(None, 0):
        raise RuntimeError("IDA save failed")
    report = {
        "database": idc.get_idb_path(),
        "database_saved": True,
        "input_sha256": input_sha,
        "failure_count": 0,
        "patched_bytes": patched_addresses(),
        "functions": function_report,
        "instructions": instruction_report,
    }
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_MATERIAL_TYPE1_ADDITIVE_DEPTH_ANNOTATED functions=%d instructions=%d failures=0" % (
        len(function_report), len(instruction_report)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
