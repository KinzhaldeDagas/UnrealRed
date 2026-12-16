"""Persist verified material type-2 alpha ownership into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type2-alpha-ownership-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "The type-2 base state is packed as (texture=0,rgb=0,alpha=0,blend=3,depth=4,fog=0). Texture mode 0 unbinds both stages, while RGB and alpha selectors 0 enable diffuse payload values. Thus no texture alpha participates in type-2 coverage.",
    },
    0x005D3FF0: {
        "end": 0x005D4257,
        "name": "rf_d3d8_draw_immediate_polygon",
        "body_sha256": "bcc5b13f660d51cb0c1a360f60b1cfbbdba5b1826340d2ba42e314568b4a5e65",
        "summary": "A type-2 packet uses flags 4. Flag 4 accepts the submitted vertex RGB bytes, but absent flag 8 rejects vertex alpha and instead loads the current renderer alpha byte into D3D diffuse ARGB.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "Material type 2 rounds materialAlpha*255, publishes that byte as current renderer alpha with white current RGB, then submits its independently tinted vertex RGB using packet flags 4 and the untextured state at 0x0187CD30. Base-pass coverage therefore owns material alpha only, not vertex or texture alpha.",
    },
}

INSTRUCTIONS = {
    # Untextured state and diffuse payload enablement.
    0x005D0A9F: ("6a00", "Texture mode 0 begins by targeting stage 0 for unbinding."),
    0x005D0AA7: ("6aff", "Texture mode 0 supplies handle -1 to unbind stage 0."),
    0x005D0AAB: ("e8802e0100", "Texture mode 0 applies the stage-0 unbind."),
    0x005D2424: ("c6053c4a660001", "RGB selector 0 enables diffuse RGB payload consumption."),
    0x005D2465: ("c6053d4a660001", "Alpha selector 0 enables diffuse/current alpha consumption."),
    # Immediate flags 4: vertex RGB, current alpha.
    0x005D40BE: ("83e108", "Tests packet flag 8 before accepting vertex alpha."),
    0x005D40C1: ("7412", "Absent flag 8 branches to current renderer alpha."),
    0x005D40D5: ("0fb605e7cc8701", "Loads current renderer alpha when vertex alpha is absent."),
    0x005D40F6: ("83e204", "Tests packet flag 4 before accepting vertex RGB."),
    0x005D4104: ("0fb6422c", "Loads submitted vertex red for the type-2 packet."),
    0x005D411B: ("0fb6512d", "Loads submitted vertex green for the type-2 packet."),
    0x005D4132: ("0fb6482e", "Loads submitted vertex blue for the type-2 packet."),
    # Type-2 material-alpha publication and submission.
    0x005D8A21: ("e80aeef8ff", "Rounds type-2 materialAlpha*255 to one byte."),
    0x005D8A29: ("0fb6d0", "Zero-extends the rounded type-2 alpha byte."),
    0x005D8A2C: ("52", "Passes the rounded byte as current renderer alpha."),
    0x005D8A2D: ("68ff000000", "Passes current blue 255 independently of vertex RGB."),
    0x005D8A32: ("68ff000000", "Passes current green 255 independently of vertex RGB."),
    0x005D8A37: ("68ff000000", "Passes current red 255 independently of vertex RGB."),
    0x005D8A3C: ("e80f94f9ff", "Publishes white current RGB and rounded material alpha."),
    0x005D8A4B: ("a130cd8701", "Loads the fixed untextured type-2 base state."),
    0x005D8A51: ("6a04", "Type-2 base submission uses flags 4: vertex RGB only."),
    0x005D8A59: ("e8225dfaff", "Submits the untextured type-2 base polygon."),
    # Static state (texture=0,rgb=0,alpha=0,blend=3,depth=4,fog=0).
    0x0062DF03: ("6a00", "Sets type-2 fog selector 0."),
    0x0062DF05: ("6a04", "Sets type-2 depth/alpha selector 4."),
    0x0062DF07: ("6a03", "Sets type-2 source-over blend selector 3."),
    0x0062DF09: ("6a00", "Sets type-2 alpha selector 0."),
    0x0062DF0B: ("6a00", "Sets type-2 RGB selector 0."),
    0x0062DF0D: ("6a00", "Sets type-2 texture mode 0."),
    0x0062DF14: ("e8c78fdeff", "Packs type-2 state (0,0,0,3,4,0) into 0x0187CD30."),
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
