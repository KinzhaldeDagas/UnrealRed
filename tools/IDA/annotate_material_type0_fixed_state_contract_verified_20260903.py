"""Persist the verified RF material type-0 fixed-state contract into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type0-fixed-state-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "Type-0 depth selectors are fixed by the selected packed state. Selector 1 depth-tests without writes; selector 4 depth-tests and writes with alpha test off; selector 5 depth-tests and writes with alpha test GREATER than reference 7. No submitted section-level no-depth request participates.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "Material type 0 first gives mesh LOD flag 0x8 priority, forcing source-over state (1,2,3,3,1,0). Otherwise material additive byte +8 selects (1,2,3,2,1,3); an alpha texture selects (1,2,3,3,5,0); and an opaque texture selects (1,2,0,3,4,0).",
    },
}

INSTRUCTIONS = {
    # Depth selector dispatch and selector 1: test, no write, alpha test off.
    0x005D2704: ("837dd405", "Dispatches the six-entry packed depth/alpha selector."),
    0x005D276C: ("6a00", "Selector 1 disables D3DRS_ALPHATESTENABLE."),
    0x005D2786: ("833d1ccd870100", "Selector 1 reads the active renderer depth mode."),
    0x005D278F: ("c745d001000000", "Selector 1 maps depth mode 0 to D3DZB_TRUE."),
    0x005D2798: ("8b0d1ccd8701", "Selector 1 loads a nonzero depth mode."),
    0x005D27A8: ("83c102", "Selector 1 completes the USEW/FALSE mapping."),
    0x005D27B2: ("6a07", "Selector 1 writes the mapped D3DRS_ZENABLE value."),
    0x005D27CA: ("6a00", "Selector 1 supplies FALSE for depth writes."),
    0x005D27CC: ("6a0e", "Selector 1 writes D3DRS_ZWRITEENABLE FALSE."),
    # Selector 4: test and write, alpha test off.
    0x005D28FE: ("6a00", "Selector 4 disables D3DRS_ALPHATESTENABLE."),
    0x005D2918: ("833d1ccd870100", "Selector 4 reads the active renderer depth mode."),
    0x005D2921: ("c745c801000000", "Selector 4 maps depth mode 0 to D3DZB_TRUE."),
    0x005D292A: ("8b151ccd8701", "Selector 4 loads a nonzero depth mode."),
    0x005D293A: ("83c202", "Selector 4 completes the USEW/FALSE mapping."),
    0x005D2944: ("6a07", "Selector 4 writes the mapped D3DRS_ZENABLE value."),
    0x005D295C: ("6a01", "Selector 4 supplies TRUE for depth writes."),
    0x005D295E: ("6a0e", "Selector 4 writes D3DRS_ZWRITEENABLE TRUE."),
    # Selector 5: test and write, alpha greater than 7.
    0x005D29A4: ("833d1ccd870100", "Selector 5 reads the active renderer depth mode."),
    0x005D29AD: ("c745c401000000", "Selector 5 maps depth mode 0 to D3DZB_TRUE."),
    0x005D29B6: ("8b151ccd8701", "Selector 5 loads a nonzero depth mode."),
    0x005D29C6: ("83c202", "Selector 5 completes the USEW/FALSE mapping."),
    0x005D29D0: ("6a07", "Selector 5 writes the mapped D3DRS_ZENABLE value."),
    0x005D29E8: ("6a01", "Selector 5 supplies TRUE for depth writes."),
    0x005D29EA: ("6a0e", "Selector 5 writes D3DRS_ZWRITEENABLE TRUE."),
    0x005D2A2B: ("6a01", "Selector 5 supplies TRUE for alpha testing."),
    0x005D2A2D: ("6a0f", "Selector 5 writes D3DRS_ALPHATESTENABLE TRUE."),
    0x005D2A46: ("6a10", "Selector 5 supplies D3DCMP_GREATER."),
    0x005D2A48: ("6a18", "Selector 5 writes D3DRS_ALPHAFUNC."),
    0x005D2A60: ("6a07", "Selector 5 supplies alpha reference 7."),
    0x005D2A62: ("6a19", "Selector 5 writes D3DRS_ALPHAREF."),
    # Type-0 branch priority and packed-state selection.
    0x005D8346: ("83e108", "Tests mesh LOD flag 0x8 before material or texture state."),
    0x005D8349: ("7424", "Only an absent LOD flag 0x8 enters ordinary state selection."),
    0x005D8353: ("8b1554cc8701", "LOD flag 0x8 loads fixed source-over/no-write state 0x0187CC54."),
    0x005D8362: ("e81964faff", "Submits type 0 through the LOD-override state."),
    0x005D8375: ("0fb65108", "Without the LOD override, loads material additive byte +8."),
    0x005D837B: ("7420", "An absent additive byte enters texture-alpha classification."),
    0x005D8385: ("a160cc8701", "The additive branch loads fixed state 0x0187CC60."),
    0x005D8393: ("e8e863faff", "Submits type 0 through the additive state."),
    0x005D83A4: ("e8d7e1f9ff", "Classifies the selected texture's alpha channel."),
    0x005D83B1: ("7421", "An opaque texture selects the alternate ordinary state."),
    0x005D83B3: ("6a00", "Alpha-texture state sets fog selector 0."),
    0x005D83B5: ("6a05", "Alpha-texture state sets depth/alpha selector 5."),
    0x005D83B7: ("6a03", "Alpha-texture state sets source-over blend selector 3."),
    0x005D83B9: ("6a03", "Alpha-texture state sets alpha selector 3."),
    0x005D83BB: ("6a02", "Alpha-texture state sets RGB selector 2."),
    0x005D83BD: ("6a01", "Alpha-texture state sets texture mode 1."),
    0x005D83C5: ("e816ebe3ff", "Packs alpha-texture state (1,2,3,3,5,0)."),
    0x005D83D4: ("8b158ccc8701", "Opaque texture loads fixed state 0x0187CC8C."),
    0x005D83F7: ("e88463faff", "Submits either ordinary type-0 state."),
    # Static state constructors used by the three fixed branches.
    0x0062DFC5: ("6a01", "The additive state selects depth selector 1."),
    0x0062DFC7: ("6a02", "The additive state selects blend selector 2."),
    0x0062DFD4: ("e8078fdeff", "Packs additive state (1,2,3,2,1,3) into 0x0187CC60."),
    0x0062E025: ("6a04", "The opaque-texture state selects depth selector 4."),
    0x0062E027: ("6a03", "The opaque-texture state selects blend selector 3."),
    0x0062E034: ("e8a78edeff", "Packs opaque-texture state (1,2,0,3,4,0) into 0x0187CC8C."),
    0x0062E085: ("6a01", "The LOD-override state selects depth selector 1."),
    0x0062E087: ("6a03", "The LOD-override state selects blend selector 3."),
    0x0062E094: ("e8478edeff", "Packs LOD-override state (1,2,3,3,1,0) into 0x0187CC54."),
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
            "address": "0x%08X" % ea, "bytes": actual.hex(),
            "before_comment": before, "comment": ida_bytes.get_cmt(ea, True) or ""})

    ida_loader.save_database(idc.get_idb_path(), 0)
    report = {
        "database": idc.get_idb_path(), "database_saved": True,
        "input_sha256": input_sha, "failure_count": 0,
        "functions": function_report, "instructions": instruction_report,
        "patched_bytes": patched_addresses()}
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
