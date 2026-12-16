"""Persist the verified retail V3D specular-field decode into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [v3d-specular-fields-20260903]"
PRIOR_SPECULAR_COMMENT = "VERIFIED: Non-world/object light RGB helper. It gates on global lighting, sums eligible active contributions, normalizes all accumulated channels only when the maximum RGB channel exceeds 1, then quantizes RGB to bytes.\nUNREALRED VERIFIED [rfl-light-decode]: Accumulates object lighting, max-channel normalizes values above one, and emits byte RGB.\nUNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Corrected role: computes per-vertex mesh specular RGB8 from active point and spot lights. Point weight is caller strength times squared radial falloff times squared thresholded reflection alignment; spot weight uses selected attenuation times linear cone interpolation times the same squared alignment. It max-channel normalizes above one, multiplies by 255, and truncates toward zero. Its return flag is set only by a nonzero point-light highlight, even though spot RGB is accumulated."
PRIOR_SOURCE_COMMENT = "UNREALRED VERIFIED [self-illumination-20260903]: V3D mesh/material source loader. For every 200-byte runtime material it creates a one-element curve at +0xB8/+0xBC and reads the authored SelfIllumination float into that sole key, followed by authored unknown0 at +0x84, unknown1 at +0x88, and ReflectionAmount at +0x8C."
PRIOR_DESERIALIZE_COMMENT = "UNREALRED VERIFIED [material-animation-20260903]: Deserializes one runtime material and its pooled curves. Types 0/1 load texture slot 0; type 1 also loads slot 1 and the clamped crossfade curve at +0x7C/+0x80; all supported types load self-illumination +0xB8/+0xBC and, for stream version >=0x40005, alpha +0xC0/+0xC4. Shared rate +0x78 defaults to 15 from version 0x40003 onward."

FUNCTIONS = {
    0x0052A1E0: {
        "name": "rf_renderer_compute_mesh_vertex_specular_rgb8", "end": 0x0052A866,
        "body_sha256": "bce762e8d593e8efe8931e087425e2930eb730818ac0633e9d6897da27289a94",
        "before_names": ("rf_renderer_compute_mesh_vertex_specular_rgb8",),
        "before_comments": (PRIOR_SPECULAR_COMMENT,),
        "comment": PRIOR_SPECULAR_COMMENT + "\n" + MARKER + ": Resolves the former V3D unknown floats exactly. Runtime material +0x84 is specular strength. Field +0x88 is the reflection-alignment cutoff c. Point and spot branches both form response=max((dot(R,V)-c)/(1-c),0)^2 and multiply it by strength; their radial/cone attenuation terms are applied separately.",
    },
    0x005B82C0: {
        "name": "sub_5B82C0", "end": 0x005B88F1,
        "body_sha256": "793d7154d2cb9a44ca8739529412493832d20dd7462e958fff4cd9dd8d746250",
        "before_names": ("sub_5B82C0",), "before_comments": (PRIOR_SOURCE_COMMENT,),
        "comment": PRIOR_SOURCE_COMMENT + "\n" + MARKER + ": Corrected V3D source-field meanings: the float following SelfIllumination is specular strength and is stored at runtime material +0x84; the next float is the reflection-alignment cutoff and is stored at +0x88; ReflectionAmount follows at +0x8C.",
    },
    0x005C9850: {
        "name": "rf_material_deserialize", "end": 0x005CA021,
        "body_sha256": "36d717da87e109636dc55151ca348f8e6740c5996ac9cd21571b68f61ec7364f",
        "before_names": ("rf_material_deserialize",), "before_comments": (PRIOR_DESERIALIZE_COMMENT,),
        "comment": PRIOR_DESERIALIZE_COMMENT + "\n" + MARKER + ": Reads specular strength directly into material +0x84 and reflection-alignment cutoff directly into +0x88, immediately before ReflectionAmount at +0x8C.",
    },
}

INSTRUCTIONS = {
    0x0052A468: ("d86520", MARKER + ": Point branch subtracts the material reflection-alignment cutoff c from dot(R,V)."),
    0x0052A46E: ("d94520", MARKER + ": Point branch forms the normalization denominator 1-c."),
    0x0052A4AA: ("d84db4", MARKER + ": Squares the clamped point reflection-alignment ramp."),
    0x0052A4B0: ("d9451c", MARKER + ": Multiplies point highlight weight by material specular strength."),
    0x0052A701: ("d86520", MARKER + ": Spot branch subtracts the same material reflection-alignment cutoff c from dot(R,V)."),
    0x0052A70A: ("d94520", MARKER + ": Spot branch forms the normalization denominator 1-c."),
    0x0052A758: ("d88d7cffffff", MARKER + ": Squares the clamped spot reflection-alignment ramp."),
    0x0052A764: ("d9451c", MARKER + ": Multiplies spot highlight weight by material specular strength."),
    0x005B862B: ("d99c1184000000", MARKER + ": Stores the first formerly unknown V3D float as runtime specular strength +0x84."),
    0x005B8657: ("d99c1188000000", MARKER + ": Stores the second formerly unknown V3D float as reflection-alignment cutoff +0x88."),
    0x005C9D41: ("d99984000000", MARKER + ": Deserializes material specular strength into +0x84."),
    0x005C9D5A: ("d99a88000000", MARKER + ": Deserializes material reflection-alignment cutoff into +0x88."),
    0x005D80B7: ("d98088000000", MARKER + ": Passes material +0x88 as the specular reflection-alignment cutoff argument."),
    0x005D80C7: ("d98184000000", MARKER + ": Passes material +0x84 as the specular-strength argument."),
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
        raise RuntimeError("V3D-specular-field preflight failed: " + "; ".join(failures))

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
    print("UNREALRED_V3D_SPECULAR_FIELDS_ANNOTATED functions=%d instructions=%d failures=0" % (len(FUNCTIONS), len(INSTRUCTIONS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
