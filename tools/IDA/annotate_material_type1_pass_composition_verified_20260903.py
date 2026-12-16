"""Persist verified material type-1 pass alpha/state composition into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type1-pass-composition-20260903]"
FUNCTION_EA = 0x005D78B0
FUNCTION_END = 0x005D8CAB
FUNCTION_NAME = "rf_d3d8_submit_mesh_faces"
FUNCTION_BODY_SHA256 = "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba"
FUNCTION_COMMENT = (
    MARKER
    + ": Type 1 submits slot 0 before slot 1. Each slot receives an independently "
      "rounded global alpha byte, round(material_alpha*255*(1-w)) then "
      "round(material_alpha*255*w). Non-additive slots select blend mode 3 "
      "(source alpha over inverse source alpha on the normal device path), while "
      "material flag +8 selects blend mode 2 (source alpha over one) for both slots."
)

INSTRUCTIONS = {
    # Static packed-state construction. Arguments are pushed right-to-left as
    # fog, depth, blend, alpha modulation, RGB modulation, and texture mode.
    0x0062DFC3: ("6a03", "Begins additive state construction with fog selector 3."),
    0x0062DFC5: ("6a01", "Sets additive state depth selector 1 (test, no writes)."),
    0x0062DFC7: ("6a02", "Sets additive state blend selector 2 (SRCALPHA, ONE)."),
    0x0062DFC9: ("6a03", "Sets additive state alpha-modulation selector 3."),
    0x0062DFCB: ("6a02", "Sets additive state RGB-modulation selector 2."),
    0x0062DFCD: ("6a01", "Sets additive state texture mode 1."),
    0x0062DFD4: ("e8078fdeff", "Packs state (1,2,3,2,1,3) into 0x0187CC60."),
    0x0062E023: ("6a00", "Begins opaque-texture alpha-blend state with fog selector 0."),
    0x0062E025: ("6a04", "Sets opaque-texture state depth selector 4 (test and writes)."),
    0x0062E027: ("6a03", "Sets opaque-texture blend selector 3 (source alpha over)."),
    0x0062E029: ("6a00", "Sets opaque-texture alpha-modulation selector 0."),
    0x0062E02B: ("6a02", "Sets opaque-texture RGB-modulation selector 2."),
    0x0062E02D: ("6a01", "Sets opaque-texture texture mode 1."),
    0x0062E034: ("e8a78edeff", "Packs state (1,2,0,3,4,0) into 0x0187CC8C."),
    0x0062E063: ("6a00", "Begins alpha-texture blend state with fog selector 0."),
    0x0062E065: ("6a04", "Sets alpha-texture state depth selector 4 (test and writes)."),
    0x0062E067: ("6a03", "Sets alpha-texture blend selector 3 (source alpha over)."),
    0x0062E069: ("6a03", "Sets alpha-texture alpha-modulation selector 3."),
    0x0062E06B: ("6a02", "Sets alpha-texture RGB-modulation selector 2."),
    0x0062E06D: ("6a01", "Sets alpha-texture texture mode 1."),
    0x0062E074: ("e8678edeff", "Packs state (1,2,3,3,4,0) into 0x0187CC50."),
    # Slot 0 alpha and state selection.
    0x005D84B2: ("e879f3f8ff", "Rounds slot-0 material alpha*255*(1-w) independently."),
    0x005D84CD: ("e87e99f9ff", "Publishes the rounded slot-0 byte as renderer alpha."),
    0x005D8691: ("8b1560cc8701", "Material flag +8 selects additive state for slot 0."),
    0x005D86A0: ("e8db60faff", "Submits slot 0 with additive state when flag +8 is set."),
    0x005D86C8: ("a150cc8701", "An alpha-bearing slot-0 texture selects alpha-texture source-over state."),
    0x005D86D6: ("e8a560faff", "Submits alpha-bearing slot 0 with source-over state."),
    0x005D86E8: ("8b158ccc8701", "An opaque slot-0 texture selects global-alpha source-over state."),
    0x005D86F7: ("e88460faff", "Submits opaque slot 0 with global-alpha source-over state."),
    # Slot 1 alpha and the same state decision, after slot 0.
    0x005D874D: ("e8def0f8ff", "Rounds slot-1 material alpha*255*w independently."),
    0x005D8768: ("e8e396f9ff", "Publishes the rounded slot-1 byte as renderer alpha."),
    0x005D88F2: ("8b0d60cc8701", "Material flag +8 selects additive state for slot 1."),
    0x005D8901: ("e87a5efaff", "Submits slot 1 with additive state when flag +8 is set."),
    0x005D8929: ("8b1550cc8701", "An alpha-bearing slot-1 texture selects alpha-texture source-over state."),
    0x005D8938: ("e8435efaff", "Submits alpha-bearing slot 1 with source-over state."),
    0x005D894A: ("8b0d8ccc8701", "An opaque slot-1 texture selects global-alpha source-over state."),
    0x005D8959: ("e8225efaff", "Submits opaque slot 1 with global-alpha source-over state."),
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
    print("UNREALRED_MATERIAL_TYPE1_PASS_COMPOSITION_ANNOTATED instructions=%d failures=0" % len(INSTRUCTIONS))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
