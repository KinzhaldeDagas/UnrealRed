"""Persist the verified RF material type-2 fixed render-state contract into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type2-fixed-state-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "Packed blend selector 3 always selects source-over alpha blending, while depth selector 4 disables alpha test, selects the renderer's active depth buffer mode, and enables depth writes. These choices do not depend on mesh-section additive or no-depth presentation flags.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "The material-type dispatch routes type 2 directly to an immediate base submission using flags 4 and the immutable packed state at 0x0187CD30. The type-2 base pass therefore cannot inherit generic additive or no-depth section presentation flags.",
    },
}

INSTRUCTIONS = {
    # Material-type dispatch and fixed type-2 submission.
    0x005D8193: ("83bd6cfeffff00", "Compares the material type with 0 before selecting a base-pass implementation."),
    0x005D819C: ("83bd6cfeffff01", "Compares the material type with 1 before selecting the two-texture implementation."),
    0x005D81A9: ("83bd6cfeffff02", "Compares the material type with 2."),
    0x005D81B0: ("0f84b0070000", "Routes material type 2 directly to its untextured base-pass implementation."),
    0x005D8A4B: ("a130cd8701", "Loads the immutable packed type-2 base state from 0x0187CD30."),
    0x005D8A51: ("6a04", "Submits the type-2 base polygon with vertex-RGB-only packet flags 4."),
    0x005D8A59: ("e8225dfaff", "Submits the type-2 polygon with the fixed packed state; no section additive or no-depth selector participates."),
    # Static state tuple (texture=0,rgb=0,alpha=0,blend=3,depth=4,fog=0).
    0x0062DF03: ("6a00", "Sets type-2 fog selector 0."),
    0x0062DF05: ("6a04", "Sets type-2 depth/alpha selector 4."),
    0x0062DF07: ("6a03", "Sets type-2 source-over blend selector 3."),
    0x0062DF09: ("6a00", "Sets type-2 alpha selector 0."),
    0x0062DF0B: ("6a00", "Sets type-2 RGB selector 0."),
    0x0062DF0D: ("6a00", "Sets type-2 texture mode 0."),
    0x0062DF14: ("e8c78fdeff", "Packs the immutable type-2 state tuple (0,0,0,3,4,0) into 0x0187CD30."),
    # Blend selector 3: source-over on both supported device paths.
    0x005D2569: ("a13ce8da01", "Blend selector 3 branches only on the renderer device capability bit, not material presentation flags."),
    0x005D2573: ("6a01", "The explicit selector-3 path enables alpha blending."),
    0x005D258D: ("6a05", "The explicit selector-3 path sets D3DBLEND_SRCALPHA."),
    0x005D25A8: ("6a06", "The explicit selector-3 path sets D3DBLEND_INVSRCALPHA."),
    0x005D25C4: ("6a01", "The compatibility selector-3 path enables alpha blending."),
    0x005D25DE: ("6a0c", "The compatibility selector-3 path sets D3DBLEND_BOTHSRCALPHA, encoding the paired source-over factors."),
    # Depth selector 4: depth mode selected globally, alpha test off, depth writes on.
    0x005D28FE: ("6a00", "Depth selector 4 disables D3DRS_ALPHATESTENABLE."),
    0x005D2918: ("833d1ccd870100", "Depth selector 4 reads the active global depth-buffer mode."),
    0x005D2921: ("c745c801000000", "Depth mode 0 maps to D3DZB_TRUE."),
    0x005D292A: ("8b151ccd8701", "Nonzero depth modes are loaded for the selector-4 mapping."),
    0x005D293A: ("83c202", "Completes the mapping: depth mode 1 selects USEW and mode 2 selects FALSE."),
    0x005D2944: ("6a07", "Writes the mapped value to D3DRS_ZENABLE."),
    0x005D295C: ("6a01", "Depth selector 4 supplies TRUE for depth writes."),
    0x005D295E: ("6a0e", "Writes TRUE to D3DRS_ZWRITEENABLE."),
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_hash(function):
    return hashlib.sha256(
        ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b"").hexdigest()


def patched_addresses():
    result = []
    ida_bytes.visit_patched_bytes(
        0, ida_idaapi.BADADDR,
        lambda ea, _fp, _ov, _pv: result.append("0x%08X" % ea) or 0)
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
        if ida_funcs.get_func_name(ea) != expected["name"] or body_hash(function) != expected["body_sha256"]:
            raise RuntimeError("Function identity mismatch at 0x%08X" % ea)
        required = MARKER + ": " + expected["summary"]
        before = ida_funcs.get_func_cmt(function, True) or ""
        merged = merge_comment(before, required)
        if merged != before and not ida_funcs.set_func_cmt(function, merged, True):
            raise RuntimeError("Function comment write failed at 0x%08X" % ea)
        function_report.append({
            "address": "0x%08X" % ea, "name": expected["name"],
            "body_sha256": body_hash(function), "before_comment": before,
            "comment": ida_funcs.get_func_cmt(function, True) or ""})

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
            "address": "0x%08X" % ea, "bytes": expected_bytes,
            "before_comment": before, "comment": ida_bytes.get_cmt(ea, True) or ""})

    if patched_addresses():
        raise RuntimeError("Database gained patched bytes")
    if not ida_loader.save_database(None, 0):
        raise RuntimeError("IDA save failed")
    report = {
        "database": idc.get_idb_path(), "database_saved": True,
        "input_sha256": input_sha, "failure_count": 0,
        "patched_bytes": patched_addresses(), "functions": function_report,
        "instructions": instruction_report}
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
