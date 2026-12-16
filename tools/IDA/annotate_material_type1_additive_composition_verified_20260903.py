"""Persist verified material type-1 additive composition semantics into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type1-additive-composition-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "The type-1 additive packed state uses texture mode 1, RGB selector 2 and alpha selector 3, producing texture*diffuse RGB and texture*diffuse alpha. Blend selector 2 is SRCALPHA/ONE; depth selector 1 tests depth without writes and fog selector 3 disables fog.",
    },
    0x005D3FF0: {
        "end": 0x005D4257,
        "name": "rf_d3d8_draw_immediate_polygon",
        "body_sha256": "bcc5b13f660d51cb0c1a360f60b1cfbbdba5b1826340d2ba42e314568b4a5e65",
        "summary": "Type-1 additive packets use flags 5: UV plus per-vertex RGB, with flag 8 clear. The immediate converter therefore uses independently weighted vertex RGB but the current renderer alpha byte rather than vertex alpha.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "Material type 1 with flag +8 submits slot 0 then slot 1 through the same additive state. Each slot has independently truncated weighted vertex RGB and independently rounded global alpha. The framebuffer result is D + S0*A0 + S1*A1, with texture alpha included in each Ai for alpha-bearing textures.",
    },
}

INSTRUCTIONS = {
    # Fixed-function texture modulation used by the additive state.
    0x005D0C14: ("837df402", "Texture mode 1 tests RGB selector 2."),
    0x005D0C1A: ("6a04", "RGB selector 2 writes D3DTOP_MODULATE."),
    0x005D0C55: ("6a02", "Stage-0 COLORARG1 is D3DTA_TEXTURE."),
    0x005D0C71: ("6a00", "Stage-0 COLORARG2 is D3DTA_DIFFUSE."),
    0x005D0C8D: ("837dec03", "Texture mode 1 tests alpha selector 3."),
    0x005D0C93: ("6a04", "Alpha selector 3 writes D3DTOP_MODULATE."),
    0x005D0CF8: ("6a02", "Stage-0 ALPHAARG1 is D3DTA_TEXTURE."),
    0x005D0D15: ("6a00", "Stage-0 ALPHAARG2 is D3DTA_DIFFUSE."),
    # Blend selector 2 is the retail additive equation.
    0x005D2515: ("6a01", "Blend selector 2 enables alpha blending."),
    0x005D252F: ("6a05", "Blend selector 2 writes D3DBLEND_SRCALPHA."),
    0x005D2549: ("6a02", "Blend selector 2 writes D3DBLEND_ONE."),
    # Immediate packet flags choose vertex RGB and current alpha.
    0x005D40BE: ("83e108", "Tests packet flag 8 before accepting per-vertex alpha."),
    0x005D40D5: ("0fb605e7cc8701", "With flag 8 clear, loads current renderer alpha."),
    0x005D40F6: ("83e204", "Tests packet flag 4 before accepting per-vertex RGB."),
    0x005D4104: ("0fb6422c", "Loads the submitted per-vertex red byte."),
    0x005D411B: ("0fb6512d", "Loads the submitted per-vertex green byte."),
    0x005D4132: ("0fb6482e", "Loads the submitted per-vertex blue byte."),
    # Static construction of state (texture=1,rgb=2,alpha=3,blend=2,depth=1,fog=3).
    0x0062DFC3: ("6a03", "Begins additive state construction with fog selector 3."),
    0x0062DFC5: ("6a01", "Sets depth selector 1: test depth without writes."),
    0x0062DFC7: ("6a02", "Sets blend selector 2: SRCALPHA/ONE."),
    0x0062DFC9: ("6a03", "Sets alpha selector 3: texture alpha times diffuse alpha."),
    0x0062DFCB: ("6a02", "Sets RGB selector 2: texture RGB times diffuse RGB."),
    0x0062DFCD: ("6a01", "Sets texture mode 1."),
    0x0062DFD4: ("e8078fdeff", "Packs additive state (1,2,3,2,1,3) into 0x0187CC60."),
    # Slot 0, followed by slot 1, each with an independent alpha byte and flags 5.
    0x005D84B2: ("e879f3f8ff", "Rounds slot-0 material alpha*255*(1-w) independently."),
    0x005D84CD: ("e87e99f9ff", "Publishes the rounded slot-0 byte as current renderer alpha."),
    0x005D8691: ("8b1560cc8701", "Material flag +8 loads the additive state for slot 0."),
    0x005D8698: ("6a05", "Slot-0 additive submission uses packet flags 5."),
    0x005D86A0: ("e8db60faff", "Submits slot 0 through the additive state."),
    0x005D874D: ("e8def0f8ff", "Rounds slot-1 material alpha*255*w independently."),
    0x005D8768: ("e8e396f9ff", "Publishes the rounded slot-1 byte as current renderer alpha."),
    0x005D88F2: ("8b0d60cc8701", "Material flag +8 loads the additive state for slot 1."),
    0x005D88F9: ("6a05", "Slot-1 additive submission uses packet flags 5."),
    0x005D8901: ("e87a5efaff", "Submits slot 1 through the additive state after slot 0."),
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
    print("UNREALRED_MATERIAL_TYPE1_ADDITIVE_ANNOTATED functions=%d instructions=%d failures=0" % (
        len(function_report), len(instruction_report)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
