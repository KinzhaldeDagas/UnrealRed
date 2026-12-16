"""Persist the verified retail reflection-UV decode into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [reflection-uv-20260903]"

FUNCTIONS = {
    0x0052A870: {
        "name": "rf_renderer_compute_reflection_uv", "end": 0x0052A92E,
        "body_sha256": "89cab7c554cacc22f9b81406247e4013a3e2a53469f2aed2565f3b12ad6ddacf",
        "before_names": ("sub_52A870", "rf_renderer_compute_reflection_uv"),
        "before_comments": ("",),
        "comment": MARKER + ": Computes retail spherical reflection-map UV for one mesh vertex. With V = normalize(view_position - vertex_position) and unit surface normal N, it forms and normalizes R = 2*N*dot(N,V) - V, then writes U = 0.5*(atan2(R.z,R.x)/pi + 1) and V = 0.5*(1 - R.y). Its sole caller is mesh-face submission at 0x005D78B0.",
    },
    0x0052AA50: {
        "name": "_atan2f", "end": 0x0052AA6B,
        "body_sha256": "774425c7cb6e4a1051ea4e9c945fc23dd7a58b505f4e53a5b501a59170603560",
        "before_names": ("_hypotf", "_atan2f"),
        "before_comments": ("",),
        "comment": MARKER + ": Corrected CRT wrapper identity: forwards two floats through 0x0052AA70 to the atan2 intrinsic dispatch descriptor at 0x00665D60. The former _hypotf label was inconsistent with both the dispatcher descriptor and every angular caller.",
    },
    0x0052AA70: {
        "name": "sub_52AA70", "end": 0x0052AA89,
        "body_sha256": "46794bb653098e885c2bc24fe4bff5b32be31e1c5efc1babee24c402599a5805",
        "before_names": ("sub_52AA70",), "before_comments": ("",),
        "comment": MARKER + ": Loads both float arguments onto the x87 stack, invokes the atan2 intrinsic dispatcher at 0x0060ACBA, and returns its floating result.",
    },
    0x005D78B0: {
        "name": "sub_5D78B0", "end": 0x005D8CAB,
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "before_names": ("sub_5D78B0",),
        "before_comments": ("UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Mesh-face submission consumer for the decoded RGB8 paths. It computes ambient/diffuse vertex bytes with 0x0052A000, requests specular bytes from 0x0052A1E0 when material field +0x84 is positive, and—when that helper's point-hit flag is set—emits a separate pass whose alpha is the arithmetic mean of specular R, G, and B.",),
        "comment": "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Mesh-face submission consumer for the decoded RGB8 paths. It computes ambient/diffuse vertex bytes with 0x0052A000, requests specular bytes from 0x0052A1E0 when material field +0x84 is positive, and—when that helper's point-hit flag is set—emits a separate pass whose alpha is the arithmetic mean of specular R, G, and B.\n" + MARKER + ": When material reflection-stage field +0xB4 is positive, computes per-vertex spherical reflection UV with 0x0052A870, copies it to packet offsets +0x1C/+0x20, derives pass alpha from material reflection amount +0x8C times mesh fade, packs state (1,1,0,3,1,0), and submits primitive mode 1.",
    },
    0x0060ACBA: {
        "name": "sub_60ACBA", "end": 0x0060ACC4,
        "body_sha256": "0d224325a2e1343a7a72c1fc83b26f12fffeee6330662a60477ed1788536fc8e",
        "before_names": ("sub_60ACBA",), "before_comments": ("",),
        "comment": MARKER + ": Tail-dispatches the two x87 inputs through CRT descriptor 0x00665D60. That descriptor begins with the length-prefixed name 'atan2' and references __fFATN2/_rtforatn20 handlers.",
    },
}

INSTRUCTIONS = {
    0x0052A88B: ("e88026eeff", MARKER + ": Forms the incident/view vector as global view position 0x018CD5E8 minus the vertex position."),
    0x0052A89F: ("e86c28eeff", MARKER + ": Computes dot(N,V) from the supplied vertex normal and camera-to-vertex view vector."),
    0x0052A8C8: ("e8c327eeff", MARKER + ": Completes 2*N*dot(N,V) before subtracting V to form the reflected view vector."),
    0x0052A8CF: ("e83c26eeff", MARKER + ": Forms reflection vector R = 2*N*dot(N,V) - V."),
    0x0052A8E4: ("e817ea0200", MARKER + ": Normalizes the reflected vector before spherical projection."),
    0x0052A8F7: ("e854010000", MARKER + ": Calls corrected _atan2f(R.z, R.x), not hypotf."),
    0x0052A8FF: ("dc0d10fb6300", MARKER + ": Multiplies atan2(R.z,R.x) by 1/pi for longitude normalization."),
    0x0052A912: ("d918", MARKER + ": Stores U = 0.5*(atan2(R.z,R.x)/pi + 1)."),
    0x0052A928: ("d919", MARKER + ": Stores V = 0.5*(1 - R.y)."),
    0x0052AA61: ("e80a000000", MARKER + ": Forwards both float operands to the x87 atan2 wrapper."),
    0x0060ACBA: ("ba605d6600", MARKER + ": Selects CRT descriptor 0x00665D60, whose length-prefixed operation name is 'atan2'."),
    0x005D8160: ("e80b27f5ff", MARKER + ": Computes reflection UV for one mesh vertex when material field +0xB4 is positive."),
    0x005D8BA9: ("83bab400000000", MARKER + ": Admits the reflection pass only when the material's +0xB4 reflection-stage field is positive."),
    0x005D8BF7: ("d9581c", MARKER + ": Copies computed reflection U into render-packet coordinate offset +0x1C."),
    0x005D8C11: ("d95820", MARKER + ": Copies computed reflection V into render-packet coordinate offset +0x20."),
    0x005D8C1C: ("d9828c000000", MARKER + ": Loads material reflection amount +0x8C; pass alpha is amount*255*mesh fade."),
    0x005D8C7B: ("e860e2e3ff", MARKER + ": Packs reflection-pass render state (1,1,0,3,1,0)."),
    0x005D8C8B: ("e8f05afaff", MARKER + ": Submits the three-vertex reflection pass in primitive mode 1 using the generated UV pair."),
}

GLOBALS = {
    0x00665D60: {
        "bytes": "056174616e3200000000000000021000",
        "comment": MARKER + ": CRT two-argument intrinsic descriptor. Its first bytes are length 5 followed by ASCII 'atan2'; later entries reference __fFATN2 and _rtforatn20 handlers.",
    },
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
        if (ida_funcs.get_func_cmt(function, True) or "") not in update["before_comments"] + (update["comment"],):
            failures.append("comment 0x%08X" % ea)
        collision = ida_name.get_name_ea(idc.BADADDR, update["name"])
        if collision not in (idc.BADADDR, ea):
            failures.append("collision %s" % update["name"])
    for ea, (expected, comment) in sorted(INSTRUCTIONS.items()):
        if (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex() != expected:
            failures.append("instruction 0x%08X" % ea)
        if (ida_bytes.get_cmt(ea, True) or "") not in ("", comment):
            failures.append("instruction comment 0x%08X" % ea)
    for ea, update in sorted(GLOBALS.items()):
        if (ida_bytes.get_bytes(ea, len(bytes.fromhex(update["bytes"]))) or b"").hex() != update["bytes"]:
            failures.append("global bytes 0x%08X" % ea)
        if (ida_bytes.get_cmt(ea, True) or "") not in ("", update["comment"]):
            failures.append("global comment 0x%08X" % ea)
    if failures:
        raise RuntimeError("Reflection-UV preflight failed: " + "; ".join(failures))

    report = {"database": idc.get_idb_path(), "database_saved": False,
              "input_sha256": EXPECTED_EXE_SHA256, "patched_bytes_before": patched_addresses(),
              "functions": [], "instructions": [], "globals": []}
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
    for ea, update in sorted(GLOBALS.items()):
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        if before_comment != update["comment"] and not ida_bytes.set_cmt(ea, update["comment"], True):
            raise RuntimeError("Failed global comment 0x%08X" % ea)
        report["globals"].append({"address": "0x%08X" % ea, "bytes": update["bytes"],
            "before_comment": before_comment, "comment": ida_bytes.get_cmt(ea, True) or ""})
    for ea, update in FUNCTIONS.items():
        function = ida_funcs.get_func(ea)
        if ida_funcs.get_func_name(ea) != update["name"] or (ida_funcs.get_func_cmt(function, True) or "") != update["comment"] or body_hash(ea, update["end"]) != update["body_sha256"]:
            raise RuntimeError("Function readback 0x%08X" % ea)
    for ea, (_, comment) in INSTRUCTIONS.items():
        if (ida_bytes.get_cmt(ea, True) or "") != comment:
            raise RuntimeError("Instruction readback 0x%08X" % ea)
    for ea, update in GLOBALS.items():
        if (ida_bytes.get_cmt(ea, True) or "") != update["comment"]:
            raise RuntimeError("Global readback 0x%08X" % ea)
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
    print("UNREALRED_REFLECTION_UV_ANNOTATED functions=%d instructions=%d globals=%d failures=0" % (len(FUNCTIONS), len(INSTRUCTIONS), len(GLOBALS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
