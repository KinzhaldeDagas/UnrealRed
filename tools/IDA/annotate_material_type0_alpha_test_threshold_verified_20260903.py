"""Persist verified RF material type-0 alpha-test threshold semantics into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [material-type0-alpha-test-threshold-20260903]"
FUNCTIONS = {
    0x005D09C0: {
        "end": 0x005D2AFA,
        "name": "rf_renderer_apply_packed_render_state",
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "summary": "Depth/alpha selector 5 enables D3DRS_ALPHATESTENABLE, sets D3DRS_ALPHAFUNC to D3DCMP_GREATER, and sets D3DRS_ALPHAREF to byte value 7. Thus the first admitted 8-bit alpha value is 8.",
    },
    0x005D78B0: {
        "end": 0x005D8CAB,
        "name": "rf_d3d8_submit_mesh_faces",
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "summary": "Only ordinary material type 0 with a texture classified as alpha-bearing dynamically packs depth/alpha selector 5. LOD-override, additive, and opaque-texture branches select other fixed states.",
    },
}
INSTRUCTIONS = {
    0x005D29A4: ("833d1ccd870100", "Enters selector 5 by reading the active renderer depth mode."),
    0x005D29D0: ("6a07", "Selector 5 writes the mapped D3DRS_ZENABLE value."),
    0x005D29E8: ("6a01", "Selector 5 supplies TRUE for depth writes."),
    0x005D29EA: ("6a0e", "Selector 5 writes D3DRS_ZWRITEENABLE TRUE."),
    0x005D2A2B: ("6a01", "Selector 5 supplies TRUE for alpha testing."),
    0x005D2A2D: ("6a0f", "Selector 5 writes D3DRS_ALPHATESTENABLE TRUE."),
    0x005D2A46: ("6a10", "Selector 5 supplies D3DCMP_GREATER."),
    0x005D2A48: ("6a18", "Selector 5 writes D3DRS_ALPHAFUNC."),
    0x005D2A60: ("6a07", "Selector 5 supplies alpha reference byte 7."),
    0x005D2A62: ("6a19", "Selector 5 writes D3DRS_ALPHAREF."),
    0x005D83A4: ("e8d7e1f9ff", "The ordinary type-0 path classifies the selected texture alpha."),
    0x005D83B1: ("7421", "Only an alpha-bearing texture enters dynamic selector-5 packing."),
    0x005D83B3: ("6a00", "The alpha-texture state sets fog selector 0."),
    0x005D83B5: ("6a05", "The alpha-texture state selects depth/alpha selector 5."),
    0x005D83B7: ("6a03", "The alpha-texture state selects source-over blend selector 3."),
    0x005D83B9: ("6a03", "The alpha-texture state selects texture-times-diffuse alpha selector 3."),
    0x005D83BB: ("6a02", "The alpha-texture state selects texture-times-diffuse RGB selector 2."),
    0x005D83BD: ("6a01", "The alpha-texture state selects texture mode 1."),
    0x005D83C5: ("e816ebe3ff", "Packs alpha-texture state (1,2,3,3,5,0)."),
    0x005D83D4: ("8b158ccc8701", "An opaque texture instead loads the selector-4 fixed state."),
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_hash(function):
    return hashlib.sha256(ida_bytes.get_bytes(function.start_ea, function.end_ea-function.start_ea) or b"").hexdigest()


def patched_addresses():
    result = []
    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, lambda ea, _fp, _ov, _pv: result.append("0x%08X" % ea) or 0)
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
        if not function or function.start_ea != ea or function.end_ea != expected["end"] or ida_funcs.get_func_name(ea) != expected["name"] or body_hash(function) != expected["body_sha256"]:
            raise RuntimeError("Function identity mismatch at 0x%08X" % ea)
        required = MARKER + ": " + expected["summary"]
        before = ida_funcs.get_func_cmt(function, True) or ""
        merged = merge_comment(before, required)
        if merged != before and not ida_funcs.set_func_cmt(function, merged, True):
            raise RuntimeError("Function comment write failed at 0x%08X" % ea)
        function_report.append({"address":"0x%08X"%ea,"name":expected["name"],"body_sha256":body_hash(function),"before_comment":before,"comment":ida_funcs.get_func_cmt(function,True) or ""})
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
        instruction_report.append({"address":"0x%08X"%ea,"bytes":actual.hex(),"before_comment":before,"comment":ida_bytes.get_cmt(ea,True) or ""})
    ida_loader.save_database(idc.get_idb_path(), 0)
    report = {"database":idc.get_idb_path(),"database_saved":True,"input_sha256":input_sha,"failure_count":0,"functions":function_report,"instructions":instruction_report,"patched_bytes":patched_addresses()}
    with open(report_path,"w",encoding="utf-8") as destination:
        json.dump(report,destination,indent=2,sort_keys=True); destination.write("\n")


try:
    main(); idc.qexit(0)
except Exception:
    traceback.print_exc(); idc.qexit(1)
