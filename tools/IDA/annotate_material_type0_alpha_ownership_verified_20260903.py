"""Persist the verified RF material type-0 alpha ownership into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type0-alpha-ownership-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "Every textured type-0 state enables diffuse/current alpha through selector 0 or 3. Selector 3 modulates texture alpha by diffuse alpha; selector 0 uses diffuse alpha and is selected only for a texture classified opaque.",
    },
    0x005D3FF0: {
        "end": 0x005D4257,
        "name": "rf_d3d8_draw_immediate_polygon",
        "body_sha256": "bcc5b13f660d51cb0c1a360f60b1cfbbdba5b1826340d2ba42e314568b4a5e65",
        "summary": "Textured type-0 packets use flags 5. Flag 4 admits submitted vertex RGB, but absent flag 8 rejects submitted vertex alpha and loads current renderer alpha. Vertex alpha therefore cannot participate in type-0 coverage.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "Material type 0 rounds materialAlpha*255 into current renderer alpha, then every textured LOD-override, additive, alpha-texture, or opaque-texture branch submits packet flags 5. Coverage owns material alpha and, where alpha selector 3 applies, texture alpha; no branch admits vertex alpha.",
    },
}

INSTRUCTIONS = {
    # Type dispatch and current material-alpha publication.
    0x005D8193: ("83bd6cfeffff00", "Compares the runtime material type with 0."),
    0x005D819A: ("741f", "Routes material type 0 to the single-slot base implementation."),
    0x005D8291: ("e89af5f8ff", "Rounds type-0 materialAlpha*255 to the current renderer byte."),
    0x005D8299: ("0fb6d0", "Zero-extends the rounded type-0 alpha byte."),
    0x005D82AC: ("e89f9bf9ff", "Publishes white current RGB and the rounded material alpha."),
    # Every textured type-0 branch uses flags 5, never flag 8.
    0x005D8346: ("83e108", "Tests the mesh LOD 0x8 state override before ordinary material-state selection."),
    0x005D8353: ("8b1554cc8701", "The LOD-override path loads fixed alpha-modulating state 0x0187CC54."),
    0x005D835A: ("6a05", "The LOD-override type-0 packet uses flags 5."),
    0x005D8362: ("e81964faff", "Submits the LOD-override type-0 packet."),
    0x005D8375: ("0fb65108", "Loads the material additive byte before ordinary type-0 state selection."),
    0x005D8385: ("a160cc8701", "The additive path loads fixed alpha-modulating state 0x0187CC60."),
    0x005D838B: ("6a05", "The additive type-0 packet uses flags 5."),
    0x005D8393: ("e8e863faff", "Submits the additive type-0 packet."),
    0x005D83A4: ("e8d7e1f9ff", "The ordinary path classifies the selected texture alpha."),
    0x005D83B1: ("7421", "An opaque texture selects the alternate state; this does not alter packet flags."),
    0x005D83B3: ("6a00", "Begins dynamic alpha-texture state packing with fog selector 0."),
    0x005D83B5: ("6a05", "The alpha-texture state uses depth/alpha-test selector 5."),
    0x005D83B7: ("6a03", "The alpha-texture state uses source-over blend selector 3."),
    0x005D83B9: ("6a03", "The alpha-texture state uses texture-times-diffuse alpha selector 3."),
    0x005D83BB: ("6a02", "The alpha-texture state uses texture-times-diffuse RGB selector 2."),
    0x005D83BD: ("6a01", "The alpha-texture state uses texture mode 1."),
    0x005D83C5: ("e816ebe3ff", "Packs the alpha-texture state (1,2,3,3,5,0)."),
    0x005D83D4: ("8b158ccc8701", "The opaque-texture path loads fixed state 0x0187CC8C."),
    0x005D83EF: ("6a05", "The ordinary textured type-0 packet uses flags 5."),
    0x005D83F7: ("e88463faff", "Submits either ordinary textured type-0 state with the same packet flags."),
    # Alpha selectors and texture mode 1 establish optional texture-alpha ownership.
    0x005D2465: ("c6053d4a660001", "Alpha selector 0 enables diffuse/current alpha."),
    0x005D2480: ("c6053d4a660001", "Alpha selector 3 enables diffuse/current alpha."),
    0x005D0C8D: ("837dec03", "Texture mode 1 tests alpha selector 3."),
    0x005D0C93: ("6a04", "Alpha selector 3 writes D3DTOP_MODULATE."),
    0x005D0CF8: ("6a02", "Alpha selector 3 supplies D3DTA_TEXTURE as ALPHAARG1."),
    0x005D0D15: ("6a00", "Alpha selector 3 supplies D3DTA_DIFFUSE as ALPHAARG2."),
    # Immediate conversion: flags 5 has RGB bit 4 but lacks alpha bit 8.
    0x005D40B0: ("0fb6053d4a6600", "Loads whether the packed alpha selector enables diffuse alpha."),
    0x005D40BE: ("83e108", "Tests packet flag 8 before accepting submitted vertex alpha."),
    0x005D40C1: ("7412", "With flag 8 absent, branches to current renderer alpha."),
    0x005D40D5: ("0fb605e7cc8701", "Loads current renderer alpha instead of vertex alpha."),
    0x005D40F6: ("83e204", "Tests packet flag 4 before accepting submitted vertex RGB."),
    # Fixed alpha-modulating state used by the LOD override.
    0x0062E083: ("6a00", "Sets LOD-override fog selector 0."),
    0x0062E085: ("6a01", "Sets LOD-override depth selector 1."),
    0x0062E087: ("6a03", "Sets LOD-override source-over blend selector 3."),
    0x0062E089: ("6a03", "Sets LOD-override alpha selector 3."),
    0x0062E08B: ("6a02", "Sets LOD-override RGB selector 2."),
    0x0062E08D: ("6a01", "Sets LOD-override texture mode 1."),
    0x0062E094: ("e8478edeff", "Packs state (1,2,3,3,1,0) into 0x0187CC54."),
    # Fixed alpha-modulating additive state.
    0x0062DFC3: ("6a03", "Sets additive fog selector 3."),
    0x0062DFC5: ("6a01", "Sets additive depth selector 1."),
    0x0062DFC7: ("6a02", "Sets additive blend selector 2."),
    0x0062DFC9: ("6a03", "Sets additive alpha selector 3."),
    0x0062DFCB: ("6a02", "Sets additive RGB selector 2."),
    0x0062DFCD: ("6a01", "Sets additive texture mode 1."),
    0x0062DFD4: ("e8078fdeff", "Packs state (1,2,3,2,1,3) into 0x0187CC60."),
    # Fixed opaque-texture state; its classified texture alpha is one.
    0x0062E023: ("6a00", "Sets opaque-texture fog selector 0."),
    0x0062E025: ("6a04", "Sets opaque-texture depth selector 4."),
    0x0062E027: ("6a03", "Sets opaque-texture source-over blend selector 3."),
    0x0062E029: ("6a00", "Sets opaque-texture diffuse-alpha selector 0."),
    0x0062E02B: ("6a02", "Sets opaque-texture RGB selector 2."),
    0x0062E02D: ("6a01", "Sets opaque-texture texture mode 1."),
    0x0062E034: ("e8a78edeff", "Packs state (1,2,0,3,4,0) into 0x0187CC8C."),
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
