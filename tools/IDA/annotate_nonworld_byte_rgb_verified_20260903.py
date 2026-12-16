"""Persist the verified RF non-world byte-RGB lighting decode into RF.i64.

Only names and cumulative repeatable comments are changed. Function bodies,
boundaries, types, and executable bytes are preflighted and left untouched.
"""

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
MARKER = "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]"

FUNCTIONS = {
    0x0040D660: {
        "name": "sub_40D660", "end": 0x0040D67E,
        "body_sha256": "939b584be99797a30b7bccc0ec0f4d6c3ee73fed371ab4d722af7a27656d445d",
        "before_names": ("sub_40D660",), "before_comments": ("",),
        "comment": MARKER + ": Exact two-float minimum helper. Returns a2 when a2 <= a1, otherwise returns a1.",
    },
    0x005292C0: {
        "name": "rf_renderer_light_distance_and_direction", "end": 0x005292FE,
        "body_sha256": "da1c47c07c697764cbee7e978ed45334d0ce7bb65b93288eeaf22f36e09deb29",
        "before_names": ("sub_5292C0", "rf_renderer_light_distance_and_direction"), "before_comments": ("",),
        "comment": MARKER + ": Subtracts the sample position from the selected light position, returns the vector length, and optionally writes the normalized sample-to-light direction.",
    },
    0x005297F0: {
        "name": "rf_renderer_accumulate_active_light_rgb", "end": 0x00529E7E,
        "body_sha256": "441bfb501dceb07b290c3a33bb915b0c672cef30a4a30bf4d4b64b9b52e95254",
        "before_names": ("rf_renderer_accumulate_point_spot_light", "rf_renderer_accumulate_active_light_rgb"),
        "before_comments": ("VERIFIED: Non-world point/spot contribution helper. Spot angular interpolation is linear by default and is squared only when renderer byte +0x4E is set. RFL runtime creation passes zero for that optional flag.\nUNREALRED VERIFIED [rfl-light-decode]: Accumulates non-world point/spot contribution using the decoded attenuation selector and optional squared spot angular factor.",),
        "comment": "VERIFIED: Non-world point/spot contribution helper. Spot angular interpolation is linear by default and is squared only when renderer byte +0x4E is set. RFL runtime creation passes zero for that optional flag.\nUNREALRED VERIFIED [rfl-light-decode]: Accumulates non-world point/spot contribution using the decoded attenuation selector and optional squared spot angular factor.\n" + MARKER + ": Corrected scope: iterates active light records of types 1 through 4, applies their type-specific directional, point, spot, or tube contribution rules and optional per-light byte weights, and accumulates floating RGB. The former point/spot-only name was incomplete.",
    },
    0x00529E90: {
        "name": "rf_renderer_compute_point_light_surface_terms", "end": 0x00529F40,
        "body_sha256": "763c44ab6fc84899b8d36ace9b597885e21b9ea6810f24ac455743fe8ea11072",
        "before_names": ("sub_529E90", "rf_renderer_compute_point_light_surface_terms"), "before_comments": ("",),
        "comment": MARKER + ": Computes sample-to-point-light distance and a positive surface term inside the light range, using normalized N dot L when a normal is supplied and the legacy smoothed fallback otherwise.",
    },
    0x00529F40: {
        "name": "rf_renderer_compute_spot_light_surface_terms", "end": 0x00529FF7,
        "body_sha256": "2788865b6932ffe2582ee4134029b8e65d31154b8bdfe51145362a8acf8e67b2",
        "before_names": ("sub_529F40", "rf_renderer_compute_spot_light_surface_terms"), "before_comments": ("",),
        "comment": MARKER + ": Computes the spot sample distance, positive surface term, and sample-direction dot spot-axis value used by cone admission and interpolation.",
    },
    0x0052A000: {
        "name": "rf_renderer_compute_nonworld_diffuse_rgb8", "end": 0x0052A1D7,
        "body_sha256": "e02934d9f67f56759b4df5ee40f6ad62cc5ed989074a060d26f78d5391647300",
        "before_names": ("sub_52A000", "rf_renderer_compute_nonworld_diffuse_rgb8"), "before_comments": ("",),
        "comment": MARKER + ": Produces non-world ambient/diffuse RGB8. It optionally seeds ambient RGB, accumulates all active light types, max-channel normalizes values above one, then applies the caller scale. Scale <= 1 floors each channel at ambient; scale > 1 caps each at one. Finally it multiplies by 255 and truncates toward zero.",
    },
    0x0052A1E0: {
        "name": "rf_renderer_compute_mesh_vertex_specular_rgb8", "end": 0x0052A866,
        "body_sha256": "bce762e8d593e8efe8931e087425e2930eb730818ac0633e9d6897da27289a94",
        "before_names": ("rf_renderer_compute_object_light_rgb", "rf_renderer_compute_mesh_vertex_specular_rgb8"),
        "before_comments": ("VERIFIED: Non-world/object light RGB helper. It gates on global lighting, sums eligible active contributions, normalizes all accumulated channels only when the maximum RGB channel exceeds 1, then quantizes RGB to bytes.\nUNREALRED VERIFIED [rfl-light-decode]: Accumulates object lighting, max-channel normalizes values above one, and emits byte RGB.",),
        "comment": "VERIFIED: Non-world/object light RGB helper. It gates on global lighting, sums eligible active contributions, normalizes all accumulated channels only when the maximum RGB channel exceeds 1, then quantizes RGB to bytes.\nUNREALRED VERIFIED [rfl-light-decode]: Accumulates object lighting, max-channel normalizes values above one, and emits byte RGB.\n" + MARKER + ": Corrected role: computes per-vertex mesh specular RGB8 from active point and spot lights. Point weight is caller strength times squared radial falloff times squared thresholded reflection alignment; spot weight uses selected attenuation times linear cone interpolation times the same squared alignment. It max-channel normalizes above one, multiplies by 255, and truncates toward zero. Its return flag is set only by a nonzero point-light highlight, even though spot RGB is accumulated.",
    },
    0x005D78B0: {
        "name": "sub_5D78B0", "end": 0x005D8CAB,
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "before_names": ("sub_5D78B0",), "before_comments": ("",),
        "comment": MARKER + ": Mesh-face submission consumer for the decoded RGB8 paths. It computes ambient/diffuse vertex bytes with 0x0052A000, requests specular bytes from 0x0052A1E0 when material field +0x84 is positive, and—when that helper's point-hit flag is set—emits a separate pass whose alpha is the arithmetic mean of specular R, G, and B.",
    },
    0x00605F00: {
        "name": "__ftol2_sse", "end": 0x00605F1C,
        "body_sha256": "fd78841c692d9ec34dbfd6d63fd5be90d8c2fc8a74098e93f738dbb3a84ea614",
        "before_names": ("__ftol2_sse",), "before_comments": ("",),
        "comment": MARKER + ": Converts the x87 input to an integer with truncation toward zero: the enabled fast path uses CVTTSD2SI, while the disabled path jumps to __ftol2 at 0x00605F36.",
    },
    0x00605F36: {
        "name": "__ftol2", "end": 0x00605FAB,
        "body_sha256": "5333b186c02836974c6f792303aeb2c00d856316b93ccbbe65f51def6ae661b4",
        "before_names": ("__ftol2",), "before_comments": ("",),
        "comment": MARKER + ": x87 fallback used by __ftol2_sse; compensates the current x87 integer conversion result using the fractional remainder to implement truncation toward zero.",
    },
}

INSTRUCTIONS = {
    0x0052A056: ("e895f7ffff", MARKER + ": Adds floating RGB from the complete active type-1-through-type-4 non-world light accumulator."),
    0x0052A07D: ("e87e35eeff", MARKER + ": Completes max(R,G,B); values above one are normalized before caller scaling."),
    0x0052A109: ("e85235eeff", MARKER + ": In the scale-above-one branch, caps each scaled diffuse channel at 1.0."),
    0x0052A157: ("e8a434eeff", MARKER + ": In the scale-at-most-one branch, floors each scaled diffuse channel at the corresponding ambient channel."),
    0x0052A1A3: ("e858bd0d00", MARKER + ": First of three RGB writes: converts channel*255 with truncation toward zero, then stores AL."),
    0x0052A48C: ("e86f31eeff", MARKER + ": Clamps the point-light reflection-alignment ramp at zero before squaring it."),
    0x0052A614: ("ffd1", MARKER + ": Applies the spot light's selected non-world attenuation function after scaling distance by (1 - light+0x38)."),
    0x0052A731: ("e8ca2eeeff", MARKER + ": Clamps the spot-light reflection-alignment ramp at zero before squaring it."),
    0x0052A7DA: ("e8212eeeff", MARKER + ": Completes max(specular R,G,B); values above one are normalized by the reciprocal maximum."),
    0x0052A82F: ("e8ccb60d00", MARKER + ": First of three specular RGB writes: converts channel*255 with truncation toward zero, then stores AL."),
    0x005D7EB3: ("e84821f5ff", MARKER + ": Computes ambient/diffuse RGB8 for this mesh vertex from its position and averaged normal, with ambient enabled and caller scale 2.0."),
    0x005D810E: ("e8cd20f5ff", MARKER + ": Computes point/spot specular RGB8 using material fields +0x84/+0x88 and records the helper's point-hit return flag."),
    0x005D8A61: ("0fb65593", MARKER + ": Gates the separate specular mesh pass on the OR of per-vertex return flags; spot-only RGB does not set that flag."),
    0x005D8B2A: ("88412f", MARKER + ": Stores specular alpha as integer (R+G+B)/3 after writing the three specular color bytes."),
    0x005D8B8B: ("e850e3e3ff", MARKER + ": Packs render state (0,0,0,2,1,0) for the separate specular vertex-color pass."),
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
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    if sha256_file(ida_nalt.get_input_file_path()) != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch")
    if patched_addresses():
        raise RuntimeError("RF.i64 contains patched executable bytes")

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
        if (ida_funcs.get_func_cmt(function, True) or "") not in update["before_comments"] + (update["comment"],):
            failures.append("comment 0x%08X" % ea)
        collision = ida_name.get_name_ea(idc.BADADDR, update["name"])
        if collision not in (idc.BADADDR, ea):
            failures.append("collision %s" % update["name"])
    for ea, (expected_bytes, comment) in sorted(INSTRUCTIONS.items()):
        actual = (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex()
        if actual != expected_bytes:
            failures.append("instruction 0x%08X" % ea)
        if (ida_bytes.get_cmt(ea, True) or "") not in ("", comment):
            failures.append("instruction comment 0x%08X" % ea)
    if failures:
        raise RuntimeError("Non-world RGB preflight failed: " + "; ".join(failures))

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
    for ea, (expected_bytes, comment) in sorted(INSTRUCTIONS.items()):
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        if before_comment != comment and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment instruction 0x%08X" % ea)
        report["instructions"].append({"address": "0x%08X" % ea, "bytes": expected_bytes,
            "before_comment": before_comment, "comment": ida_bytes.get_cmt(ea, True) or ""})

    for ea, update in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if ida_funcs.get_func_name(ea) != update["name"] or (ida_funcs.get_func_cmt(function, True) or "") != update["comment"] or body_hash(ea, update["end"]) != update["body_sha256"]:
            raise RuntimeError("Function readback failed at 0x%08X" % ea)
    for ea, (_, comment) in sorted(INSTRUCTIONS.items()):
        if (ida_bytes.get_cmt(ea, True) or "") != comment:
            raise RuntimeError("Instruction readback failed at 0x%08X" % ea)
    if patched_addresses():
        raise RuntimeError("Database gained patched bytes")
    if not ida_loader.save_database(None, 0):
        raise RuntimeError("IDA failed to save RF.i64")
    report["database_saved"] = True
    report["patched_bytes_after"] = patched_addresses()
    report["failure_count"] = 0
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_NONWORLD_BYTE_RGB_ANNOTATED functions=%d instructions=%d failures=0" % (len(FUNCTIONS), len(INSTRUCTIONS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
