"""Persist the verified RF type-1 source-over depth contract into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type1-source-over-depth-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "Depth/alpha selector 4 disables alpha testing, maps renderer depth modes 0/1/2 to D3DZB_TRUE/D3DZB_USEW/D3DZB_FALSE, and always enables depth writes. Both non-additive type-1 base states use this selector.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "For each non-additive type-1 slot, texture alpha selects state 0x0187CC50 and opaque texture selects 0x0187CC8C. Both fixed states use source-over blend selector 3 and depth selector 4; no section-level no-depth selector participates.",
    },
}

INSTRUCTIONS = {
    # Slot 0: material +8 chooses additive; otherwise texture alpha chooses one
    # of two source-over states, both with depth selector 4.
    0x005D8681: ("0fb64808", "Loads the material +8 flag before slot-0 state selection."),
    0x005D8687: ("7421", "Absent +8 enters the non-additive slot-0 source-over state selection."),
    0x005D86B1: ("e8cadef9ff", "The non-additive slot-0 path tests whether its selected texture has alpha."),
    0x005D86BE: ("7420", "Texture alpha is the only branch between the two slot-0 source-over packed states."),
    0x005D86C8: ("a150cc8701", "An alpha-bearing slot-0 texture loads fixed state 0x0187CC50."),
    0x005D86D6: ("e8a560faff", "Submits alpha-bearing slot 0 through its fixed source-over/depth-4 state."),
    0x005D86E8: ("8b158ccc8701", "An opaque slot-0 texture loads fixed state 0x0187CC8C."),
    0x005D86F7: ("e88460faff", "Submits opaque slot 0 through its fixed source-over/depth-4 state."),
    # Slot 1 repeats the same fixed-state choice.
    0x005D88E2: ("0fb64208", "Loads the material +8 flag before slot-1 state selection."),
    0x005D88E8: ("7421", "Absent +8 enters the non-additive slot-1 source-over state selection."),
    0x005D8912: ("e869dcf9ff", "The non-additive slot-1 path tests whether its selected texture has alpha."),
    0x005D891F: ("7421", "Texture alpha is the only branch between the two slot-1 source-over packed states."),
    0x005D8929: ("8b1550cc8701", "An alpha-bearing slot-1 texture loads fixed state 0x0187CC50."),
    0x005D8938: ("e8435efaff", "Submits alpha-bearing slot 1 through its fixed source-over/depth-4 state."),
    0x005D894A: ("8b0d8ccc8701", "An opaque slot-1 texture loads fixed state 0x0187CC8C."),
    0x005D8959: ("e8225efaff", "Submits opaque slot 1 through its fixed source-over/depth-4 state."),
    # Opaque-texture state (texture=1,rgb=2,alpha=0,blend=3,depth=4,fog=0).
    0x0062E023: ("6a00", "Sets the opaque-texture type-1 fog selector to 0."),
    0x0062E025: ("6a04", "Sets the opaque-texture type-1 depth selector to 4."),
    0x0062E027: ("6a03", "Sets the opaque-texture type-1 source-over blend selector to 3."),
    0x0062E029: ("6a00", "Sets the opaque-texture type-1 alpha selector to 0."),
    0x0062E02B: ("6a02", "Sets the opaque-texture type-1 RGB selector to 2."),
    0x0062E02D: ("6a01", "Sets the opaque-texture type-1 texture mode to 1."),
    0x0062E034: ("e8a78edeff", "Packs fixed state (1,2,0,3,4,0) into 0x0187CC8C."),
    # Alpha-texture state (texture=1,rgb=2,alpha=3,blend=3,depth=4,fog=0).
    0x0062E063: ("6a00", "Sets the alpha-texture type-1 fog selector to 0."),
    0x0062E065: ("6a04", "Sets the alpha-texture type-1 depth selector to 4."),
    0x0062E067: ("6a03", "Sets the alpha-texture type-1 source-over blend selector to 3."),
    0x0062E069: ("6a03", "Sets the alpha-texture type-1 alpha selector to 3."),
    0x0062E06B: ("6a02", "Sets the alpha-texture type-1 RGB selector to 2."),
    0x0062E06D: ("6a01", "Sets the alpha-texture type-1 texture mode to 1."),
    0x0062E074: ("e8678edeff", "Packs fixed state (1,2,3,3,4,0) into 0x0187CC50."),
    # Depth selector 4 implementation.
    0x005D28FE: ("6a00", "Depth selector 4 disables D3DRS_ALPHATESTENABLE."),
    0x005D2918: ("833d1ccd870100", "Depth selector 4 reads the active global depth-buffer mode."),
    0x005D2921: ("c745c801000000", "Depth mode 0 maps to D3DZB_TRUE."),
    0x005D292A: ("8b151ccd8701", "Loads a nonzero depth mode for selector-4 mapping."),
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
    body = ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b""
    return hashlib.sha256(body).hexdigest()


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
