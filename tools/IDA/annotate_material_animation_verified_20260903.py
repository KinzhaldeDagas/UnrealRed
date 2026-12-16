"""Persist the verified retail material animation/alpha decode into RF.i64."""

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
import ida_name
import ida_nalt
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [material-animation-20260903]"
PRIOR_CONSUMER_COMMENT = "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Mesh-face submission consumer for the decoded RGB8 paths. It computes ambient/diffuse vertex bytes with 0x0052A000, requests specular bytes from 0x0052A1E0 when material field +0x84 is positive, and—when that helper's point-hit flag is set—emits a separate pass whose alpha is the arithmetic mean of specular R, G, and B.\nUNREALRED VERIFIED [reflection-uv-20260903]: When material reflection-stage field +0xB4 is positive, computes per-vertex spherical reflection UV with 0x0052A870, copies it to packet offsets +0x1C/+0x20, derives pass alpha from material reflection amount +0x8C times mesh fade, packs state (1,1,0,3,1,0), and submits primitive mode 1.\nUNREALRED VERIFIED [self-illumination-20260903]: After ordinary non-world diffuse lighting, evaluates material self-illumination, computes round(255*value), and raises each vertex RGB byte independently to at least that common floor. Material type 2 then modulates the resulting RGB by its per-channel bytes at +0x09..+0x0B."

FUNCTIONS = {
    0x005C90F0: {
        "name": "rf_material_texture_slot_select_frame", "end": 0x005C91E4,
        "body_sha256": "b037dfb608966ef17e673634548a89882cba4938ae5b5cef53ccdfd593061d2f",
        "before_names": ("sub_5C90F0", "rf_material_texture_slot_select_frame"), "before_comments": ("",),
        "comment": MARKER + ": Selects the bitmap handle for one 52-byte material texture slot at a given 15-Hz render time. Single-frame slots return their base handle. Animated slots derive floor(max(0,(time-start)/15 * fps * speed)); modes 0 and 2 loop, mode 1 holds the final frame, and multi-frame handles are base+frame+1.",
    },
    0x005C9340: {
        "name": "rf_material_initialize", "end": 0x005C9497,
        "body_sha256": "91dcc815cd91f98b6e57c003c38410a4a8b15aa61e84d503932ed4c9474684d0",
        "before_names": ("sub_5C9340", "rf_material_initialize"), "before_comments": ("",),
        "comment": MARKER + ": Initializes one 200-byte runtime material: constructs two 52-byte texture slots, sets their handles to -1, initializes white RGBA state, sets the shared curve rate +0x78 to 15, and clears transition, self-illumination, and alpha curve counts/pointers.",
    },
    0x005C9580: {
        "name": "rf_material_evaluate_texture_crossfade", "end": 0x005C9683,
        "body_sha256": "4f291bcc28cac3c6b4e2c29af8be3585b74948cb68046eaff7ba4871cfe94b34",
        "before_names": ("sub_5C9580", "rf_material_evaluate_texture_crossfade"), "before_comments": ("",),
        "comment": MARKER + ": Evaluates the two-texture material's crossfade curve from count/pointer +0x7C/+0x80 at frame=(time/15)*rate(+0x78), using adjacent-key linear interpolation, final-key hold, and [0,1] clamp. Material types 0 and 2 return zero; the consumer weights slot 0 by 1-value and slot 1 by value.",
    },
    0x005C9770: {
        "name": "rf_material_evaluate_alpha", "end": 0x005C984F,
        "body_sha256": "5909fc088dbcacdafb85bdbd4e8032496b7b9fe2d7cb004bdd6a10a6f56996ea",
        "before_names": ("sub_5C9770", "rf_material_evaluate_alpha"), "before_comments": ("",),
        "comment": MARKER + ": Evaluates the material alpha curve from count/pointer +0xC0/+0xC4 at frame=(time/15)*rate(+0x78), using adjacent-key linear interpolation, final-key hold, and [0,1] clamp. Mesh submission multiplies this value into every base, crossfade, specular, and reflection pass alpha.",
    },
    0x005C9850: {
        "name": "rf_material_deserialize", "end": 0x005CA021,
        "body_sha256": "36d717da87e109636dc55151ca348f8e6740c5996ac9cd21571b68f61ec7364f",
        "before_names": ("sub_5C9850", "rf_material_deserialize"), "before_comments": ("",),
        "comment": MARKER + ": Deserializes one runtime material and its pooled curves. Types 0/1 load texture slot 0; type 1 also loads slot 1 and the clamped crossfade curve at +0x7C/+0x80; all supported types load self-illumination +0xB8/+0xBC and, for stream version >=0x40005, alpha +0xC0/+0xC4. Shared rate +0x78 defaults to 15 from version 0x40003 onward.",
    },
    0x005D78B0: {
        "name": "sub_5D78B0", "end": 0x005D8CAB,
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "before_names": ("sub_5D78B0",),
        "before_comments": (PRIOR_CONSUMER_COMMENT,),
        "comment": PRIOR_CONSUMER_COMMENT + "\n" + MARKER + ": Evaluates material alpha once per face and multiplies it into all pass alpha. Type 0 submits one selected texture frame; type 1 binds and submits slot 0 at weight 1-crossfade, then slot 1 at crossfade; type 2 submits vertex color without a texture. Texture-slot frame selection uses each slot's start, speed, and playback mode.",
    },
}

INSTRUCTIONS = {
    0x005C9113: ("e888b9faff", MARKER + ": Queries frame count and total duration for the slot's base bitmap handle."),
    0x005C913C: ("d84a2c", MARKER + ": Applies texture-slot playback speed at slot +0x2C to the bitmap's derived frames-per-second rate."),
    0x005C9145: ("db4028", MARKER + ": Loads the texture-slot start tick at slot +0x28."),
    0x005C9182: ("8b4230", MARKER + ": Loads texture-slot playback mode at slot +0x30: 0/2 loop and 1 holds the final frame."),
    0x005C91A8: ("f77df0", MARKER + ": Loop modes wrap an elapsed frame index modulo the bitmap frame count."),
    0x005C91DA: ("8d441101", MARKER + ": Multi-frame resources resolve to base bitmap handle + selected frame + 1."),
    0x005C95BB: ("da4a78", MARKER + ": Converts time to the shared material curve frame using rate field +0x78 and a 15-Hz timebase."),
    0x005C9600: ("3b427c", MARKER + ": Tests the next index against the two-texture crossfade key count at +0x7C."),
    0x005C9641: ("dec1", MARKER + ": Completes crossfade key[i]*(1-fraction) + key[i+1]*fraction."),
    0x005C9785: ("da4878", MARKER + ": Converts time to the shared material alpha-curve frame using rate field +0x78 and a 15-Hz timebase."),
    0x005C97CA: ("3b88c0000000", MARKER + ": Tests the next index against material alpha key count at +0xC0."),
    0x005C9811: ("dec1", MARKER + ": Completes alpha key[i]*(1-fraction) + key[i+1]*fraction."),
    0x005C9BD1: ("89427c", MARKER + ": Stores the type-1 texture crossfade key count at material +0x7C."),
    0x005C9C1A: ("899080000000", MARKER + ": Stores the pooled type-1 crossfade key pointer at material +0x80."),
    0x005C9E82: ("8981c0000000", MARKER + ": Stores the versioned material alpha key count at +0xC0."),
    0x005C9E9C: ("898ac4000000", MARKER + ": Stores the pooled material alpha key pointer at +0xC4."),
    0x005D817A: ("e8f115ffff", MARKER + ": Evaluates the face material's clamped alpha curve once for all subsequent passes."),
    0x005D8449: ("e83211ffff", MARKER + ": Evaluates the type-1 two-texture crossfade value; slot weights are 1-value and value."),
    0x005D8488: ("e8a39af9ff", MARKER + ": Binds the selected frame from type-1 texture slot 0 before its weighted submission."),
    0x005D870F: ("e8dc09ffff", MARKER + ": Selects the current animated frame from type-1 texture slot 1."),
    0x005D8723: ("e80898f9ff", MARKER + ": Binds the selected frame from type-1 texture slot 1 before its weighted submission."),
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


def main():
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    if sha256_file(ida_nalt.get_input_file_path()) != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch")
    if patched_addresses():
        raise RuntimeError("RF.i64 contains patched bytes")
    failures = []
    for ea, update in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea or function.end_ea != update["end"]:
            failures.append("boundary 0x%08X" % ea)
            continue
        if body_hash(ea, update["end"]) != update["body_sha256"]:
            failures.append("body 0x%08X" % ea)
        if ida_funcs.get_func_name(ea) not in update["before_names"]:
            failures.append("name 0x%08X" % ea)
        current_comment = ida_funcs.get_func_cmt(function, True) or ""
        if current_comment not in update["before_comments"] + (update["comment"],):
            failures.append("comment 0x%08X" % ea)
        collision = ida_name.get_name_ea(idc.BADADDR, update["name"])
        if collision not in (idc.BADADDR, ea):
            failures.append("collision %s" % update["name"])
    for ea, (expected, comment) in sorted(INSTRUCTIONS.items()):
        if (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex() != expected:
            failures.append("instruction 0x%08X" % ea)
        if (ida_bytes.get_cmt(ea, True) or "") not in ("", comment):
            failures.append("instruction comment 0x%08X" % ea)
    if failures:
        raise RuntimeError("Material-animation preflight failed: " + "; ".join(failures))

    report = {"database": idc.get_idb_path(), "database_saved": False,
              "input_sha256": EXPECTED_EXE_SHA256, "patched_bytes_before": patched_addresses(),
              "functions": [], "instructions": []}
    for ea, update in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        before_name = ida_funcs.get_func_name(ea)
        before_comment = ida_funcs.get_func_cmt(function, True) or ""
        if before_name != update["name"] and not ida_name.set_name(ea, update["name"], ida_name.SN_FORCE | ida_name.SN_NOWARN):
            raise RuntimeError("Failed to name 0x%08X" % ea)
        if before_comment != update["comment"] and not ida_funcs.set_func_cmt(function, update["comment"], True):
            raise RuntimeError("Failed to comment 0x%08X" % ea)
        report["functions"].append({"address": "0x%08X" % ea, "before_name": before_name,
            "name": ida_funcs.get_func_name(ea), "before_comment": before_comment,
            "comment": ida_funcs.get_func_cmt(function, True) or "", "body_sha256": body_hash(ea, update["end"])})
    for ea, (expected, comment) in sorted(INSTRUCTIONS.items()):
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        if before_comment != comment and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed instruction comment 0x%08X" % ea)
        report["instructions"].append({"address": "0x%08X" % ea, "bytes": expected,
            "before_comment": before_comment, "comment": ida_bytes.get_cmt(ea, True) or ""})
    for ea, update in FUNCTIONS.items():
        function = ida_funcs.get_func(ea)
        if ida_funcs.get_func_name(ea) != update["name"] or (ida_funcs.get_func_cmt(function, True) or "") != update["comment"] or body_hash(ea, update["end"]) != update["body_sha256"]:
            raise RuntimeError("Function readback 0x%08X" % ea)
    for ea, (_, comment) in INSTRUCTIONS.items():
        if (ida_bytes.get_cmt(ea, True) or "") != comment:
            raise RuntimeError("Instruction readback 0x%08X" % ea)
    if patched_addresses():
        raise RuntimeError("Database gained patched bytes")
    if not ida_loader.save_database(None, 0):
        raise RuntimeError("IDA save failed")
    report["database_saved"] = True
    report["patched_bytes_after"] = patched_addresses()
    report["failure_count"] = 0
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_MATERIAL_ANIMATION_ANNOTATED functions=%d instructions=%d failures=0" % (len(FUNCTIONS), len(INSTRUCTIONS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
