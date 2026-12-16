"""Persist the verified retail material self-illumination decode into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [self-illumination-20260903]"
PRIOR_CONSUMER_COMMENT = "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Mesh-face submission consumer for the decoded RGB8 paths. It computes ambient/diffuse vertex bytes with 0x0052A000, requests specular bytes from 0x0052A1E0 when material field +0x84 is positive, and—when that helper's point-hit flag is set—emits a separate pass whose alpha is the arithmetic mean of specular R, G, and B.\nUNREALRED VERIFIED [reflection-uv-20260903]: When material reflection-stage field +0xB4 is positive, computes per-vertex spherical reflection UV with 0x0052A870, copies it to packet offsets +0x1C/+0x20, derives pass alpha from material reflection amount +0x8C times mesh fade, packs state (1,1,0,3,1,0), and submits primitive mode 1."

FUNCTIONS = {
    0x00567830: {
        "name": "rf_round_nonnegative_float_to_int", "end": 0x00567843,
        "body_sha256": "757bae15adaf20255f2713dd6e3b6e21b967a5f403b0087bed70b6878aea35a0",
        "before_names": ("sub_567830", "rf_round_nonnegative_float_to_int"),
        "before_comments": ("",),
        "comment": MARKER + ": Rounds a nonnegative float to the nearest integer by adding 0.5 and invoking the truncation-toward-zero helper __ftol2_sse. The self-illumination consumer supplies a clamped 0..255 value and retains the low byte.",
    },
    0x005B82C0: {
        "name": "sub_5B82C0", "end": 0x005B88F1,
        "body_sha256": "793d7154d2cb9a44ca8739529412493832d20dd7462e958fff4cd9dd8d746250",
        "before_names": ("sub_5B82C0",), "before_comments": ("",),
        "comment": MARKER + ": V3D mesh/material source loader. For every 200-byte runtime material it creates a one-element curve at +0xB8/+0xBC and reads the authored SelfIllumination float into that sole key, followed by authored unknown0 at +0x84, unknown1 at +0x88, and ReflectionAmount at +0x8C.",
    },
    0x005C9690: {
        "name": "rf_material_evaluate_self_illumination", "end": 0x005C976F,
        "body_sha256": "3f23e76a210726e99a113b62959661625ac11683422b463b0b44a45c962a918f",
        "before_names": ("sub_5C9690", "rf_material_evaluate_self_illumination"),
        "before_comments": ("",),
        "comment": MARKER + ": Evaluates the material self-illumination curve. It computes frame=(time/15)*Material[+0x78], linearly interpolates adjacent float keys from count/pointer +0xB8/+0xBC, holds the final key past the curve end, and clamps the result to [0,1].",
    },
    0x005D78B0: {
        "name": "sub_5D78B0", "end": 0x005D8CAB,
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "before_names": ("sub_5D78B0",),
        "before_comments": (PRIOR_CONSUMER_COMMENT,),
        "comment": PRIOR_CONSUMER_COMMENT + "\n" + MARKER + ": After ordinary non-world diffuse lighting, evaluates material self-illumination, computes round(255*value), and raises each vertex RGB byte independently to at least that common floor. Material type 2 then modulates the resulting RGB by its per-channel bytes at +0x09..+0x0B.",
    },
}

INSTRUCTIONS = {
    0x00567836: ("dc05b80f6300", MARKER + ": Adds 0.5 before truncation, implementing nearest-integer rounding for the nonnegative caller domain."),
    0x005B859B: ("c78411b800000001000000", MARKER + ": Initializes the V3D material self-illumination curve count at +0xB8 to one key."),
    0x005B85D1: ("898411bc000000", MARKER + ": Stores the allocated one-float self-illumination key array at material +0xBC."),
    0x005B85E3: ("e8a874feff", MARKER + ": Reads the authored V3D SelfIllumination float, immediately before storing it as the sole curve key."),
    0x005B8604: ("d919", MARKER + ": Stores the authored SelfIllumination value into self-illumination key[0]."),
    0x005C96A5: ("da4878", MARKER + ": Scales time/15 by material field +0x78 to obtain the floating curve-frame coordinate."),
    0x005C96EA: ("3b88b8000000", MARKER + ": Compares the next key index against self-illumination key count at +0xB8; out-of-range evaluation holds the final key."),
    0x005C9731: ("dec1", MARKER + ": Completes linear interpolation key[i]*(1-frac) + key[i+1]*frac."),
    0x005D7EC7: ("e8c417ffff", MARKER + ": Evaluates the current material's clamped self-illumination curve for this vertex."),
    0x005D7ECC: ("dc0d58176300", MARKER + ": Scales clamped self-illumination by 255 before nearest-integer conversion."),
    0x005D7EE2: ("e849f9f8ff", MARKER + ": Rounds the 0..255 self-illumination value; the low byte becomes the common RGB floor."),
    0x005D7F11: ("885119", MARKER + ": Raises the lit red byte to the self-illumination floor when it is lower."),
    0x005D7F35: ("88481a", MARKER + ": Raises the lit green byte to the self-illumination floor when it is lower."),
    0x005D7F59: ("88421b", MARKER + ": Raises the lit blue byte to the self-illumination floor when it is lower."),
    0x005D7F62: ("833902", MARKER + ": Material type 2 takes the subsequent per-channel tint-modulation path after the self-illumination floor is applied."),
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
        raise RuntimeError("Self-illumination preflight failed: " + "; ".join(failures))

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
    print("UNREALRED_SELF_ILLUMINATION_ANNOTATED functions=%d instructions=%d failures=0" % (len(FUNCTIONS), len(INSTRUCTIONS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
