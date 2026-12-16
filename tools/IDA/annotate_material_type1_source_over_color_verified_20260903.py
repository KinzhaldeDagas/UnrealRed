"""Persist verified material type-1 source-over color semantics into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type1-source-over-color-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "For texture mode 1 with RGB selector 2, stage 0 computes texture RGB times diffuse RGB. Alpha selector 3 computes texture alpha times diffuse alpha; selector 0 selects diffuse alpha and bypasses texture alpha. Blend selector 3 is source-over on both device branches.",
    },
    0x005D3FF0: {
        "end": 0x005D4257,
        "name": "rf_d3d8_draw_immediate_polygon",
        "body_sha256": "bcc5b13f660d51cb0c1a360f60b1cfbbdba5b1826340d2ba42e314568b4a5e65",
        "summary": "Immediate packet flag 4 selects per-vertex RGB bytes through the renderer gamma LUT; flag 8 selects per-vertex alpha. Type-1 flag value 5 therefore consumes vertex RGB but takes alpha from the current independently rounded renderer byte, never vertex alpha.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "Type 1 submits slot 0 then slot 1 with packet flags 5. Each source RGB is texture times its independently truncated weighted vertex RGB; each source alpha is its independently rounded renderer alpha, additionally multiplied by texture alpha only for alpha-bearing textures. Non-additive framebuffer composition is ordered source-over.",
    },
}

INSTRUCTIONS = {
    # Texture mode 1 fixed-function stage 0.
    0x005D0C14: ("837df402", "Texture mode 1 tests RGB selector 2."),
    0x005D0C1A: ("6a04", "RGB selector 2 writes D3DTOP_MODULATE for stage-0 COLOROP."),
    0x005D0C55: ("6a02", "Stage-0 COLORARG1 is D3DTA_TEXTURE."),
    0x005D0C71: ("6a00", "Stage-0 COLORARG2 is D3DTA_DIFFUSE."),
    0x005D0C8D: ("837dec03", "Texture mode 1 tests alpha selector 3."),
    0x005D0C93: ("6a04", "Alpha selector 3 writes D3DTOP_MODULATE for texture-alpha times diffuse-alpha."),
    0x005D0CD6: ("837dec00", "Texture mode 1 tests alpha selector 0."),
    0x005D0CDC: ("6a03", "Alpha selector 0 writes D3DTOP_SELECTARG2, bypassing texture alpha."),
    0x005D0CF8: ("6a02", "Stage-0 ALPHAARG1 is D3DTA_TEXTURE."),
    0x005D0D15: ("6a00", "Stage-0 ALPHAARG2 is D3DTA_DIFFUSE."),
    # Descriptor modulation and blend selectors.
    0x005D2436: ("c6053c4a660001", "RGB selector 2 enables the packet RGB payload."),
    0x005D2465: ("c6053d4a660001", "Alpha selector 0 enables the packet/current alpha payload."),
    0x005D2480: ("c6053d4a660001", "Alpha selector 3 enables the packet/current alpha payload."),
    0x005D2569: ("a13ce8da01", "Blend selector 3 chooses between equivalent source-over encodings by device capability."),
    0x005D2573: ("6a01", "The explicit selector-3 branch enables alpha blending."),
    0x005D258D: ("6a05", "The explicit selector-3 branch writes D3DBLEND_SRCALPHA."),
    0x005D25A8: ("6a06", "The explicit selector-3 branch writes D3DBLEND_INVSRCALPHA."),
    0x005D25C4: ("6a01", "The compatibility selector-3 branch enables alpha blending."),
    0x005D25DE: ("6a0c", "The compatibility branch writes D3DBLEND_BOTHSRCALPHA, the paired source-over factors."),
    # Immediate vertex conversion.
    0x005D40B0: ("0fb6053d4a6600", "Loads whether the packed alpha selector enables diffuse alpha."),
    0x005D40BE: ("83e108", "Tests packet flag 8 before accepting per-vertex alpha."),
    0x005D40D5: ("0fb605e7cc8701", "With flag 8 clear, loads current renderer alpha instead of vertex alpha."),
    0x005D40E8: ("0fb60d3c4a6600", "Loads whether the packed RGB selector enables diffuse RGB."),
    0x005D40F3: ("8b5510", "Begins the packet RGB-flag selection."),
    0x005D40F6: ("83e204", "Tests packet flag 4 before accepting per-vertex RGB."),
    0x005D4104: ("0fb6422c", "Loads the submitted per-vertex red byte."),
    0x005D411B: ("0fb6512d", "Loads the submitted per-vertex green byte."),
    0x005D4132: ("0fb6482e", "Loads the submitted per-vertex blue byte."),
    0x005D4194: ("8b45f4", "Begins packing selected current alpha with selected per-vertex RGB into D3D diffuse ARGB."),
    # Every type-1 submission uses packet flags 5 (UV plus RGB, no alpha).
    0x005D8698: ("6a05", "Slot-0 additive submission uses packet flags 5: UV and vertex RGB, no vertex alpha."),
    0x005D86CE: ("6a05", "Alpha-bearing slot-0 source-over submission uses packet flags 5."),
    0x005D86EF: ("6a05", "Opaque slot-0 source-over submission uses packet flags 5."),
    0x005D88F9: ("6a05", "Slot-1 additive submission uses packet flags 5: UV and vertex RGB, no vertex alpha."),
    0x005D8930: ("6a05", "Alpha-bearing slot-1 source-over submission uses packet flags 5."),
    0x005D8951: ("6a05", "Opaque slot-1 source-over submission uses packet flags 5."),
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
    print("UNREALRED_MATERIAL_TYPE1_COLOR_ANNOTATED functions=%d instructions=%d failures=0" % (
        len(function_report), len(instruction_report)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
