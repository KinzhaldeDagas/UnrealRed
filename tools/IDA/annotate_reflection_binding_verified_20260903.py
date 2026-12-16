"""Persist the verified retail reflection binding-lifetime decode into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [reflection-binding-20260903]"
PRIOR_CONSUMER_COMMENT = "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Mesh-face submission consumer for the decoded RGB8 paths. It computes ambient/diffuse vertex bytes with 0x0052A000, requests specular bytes from 0x0052A1E0 when material field +0x84 is positive, and—when that helper's point-hit flag is set—emits a separate pass whose alpha is the arithmetic mean of specular R, G, and B.\nUNREALRED VERIFIED [reflection-uv-20260903]: When material reflection-stage field +0xB4 is positive, computes per-vertex spherical reflection UV with 0x0052A870, copies it to packet offsets +0x1C/+0x20, derives pass alpha from material reflection amount +0x8C times mesh fade, packs state (1,1,0,3,1,0), and submits primitive mode 1.\nUNREALRED VERIFIED [self-illumination-20260903]: After ordinary non-world diffuse lighting, evaluates material self-illumination, computes round(255*value), and raises each vertex RGB byte independently to at least that common floor. Material type 2 then modulates the resulting RGB by its per-channel bytes at +0x09..+0x0B.\nUNREALRED VERIFIED [material-animation-20260903]: Evaluates material alpha once per face and multiplies it into all pass alpha. Type 0 submits one selected texture frame; type 1 binds and submits slot 0 at weight 1-crossfade, then slot 1 at crossfade; type 2 submits vertex color without a texture. Texture-slot frame selection uses each slot's start, speed, and playback mode."

FUNCTIONS = {
    0x00571F30: {
        "name": "rf_renderer_set_pending_texture_handles", "end": 0x00571F46,
        "body_sha256": "e64f81f5baf97e0aad8302c276d6facbbe2393adfa9c8cc75b3bf15f785de0de",
        "before_names": ("sub_571F30", "rf_renderer_set_pending_texture_handles"), "before_comments": ("",),
        "comment": MARKER + ": Stores pending primary and secondary texture handles in globals 0x0187CCE8/0x0187CCEC. Immediate polygon drawing later consumes the primary handle for D3D stage 0; this function performs no backend bind itself.",
    },
    0x0057E780: {
        "name": "rf_renderer_submit_immediate_polygon", "end": 0x0057E7C0,
        "body_sha256": "40834e7d4b6a4ae5ee95274cb8b51f79f693b5886f874d8f46c8bed42e47de61",
        "before_names": ("sub_57E780", "rf_renderer_submit_immediate_polygon"), "before_comments": ("",),
        "comment": MARKER + ": Renderer front end for immediate polygon submission. It forwards vertex count/list, vertex-format flags, packed state, override-depth flag, and depth to the D3D8 backend only when backend id 102 is active.",
    },
    0x00580270: {
        "name": "rf_renderer_submit_mesh_faces", "end": 0x0058029B,
        "body_sha256": "f6996bb19f746587a15258a635985347f74026b3358d385e5cca5ff05f029eac",
        "before_names": ("sub_580270", "rf_renderer_submit_mesh_faces"), "before_comments": ("",),
        "comment": MARKER + ": Renderer front end for mesh-face submission. It dispatches the mesh instance and 15-Hz render time to the decoded D3D8 mesh path only when backend id 102 is active.",
    },
    0x005D2C70: {
        "name": "rf_d3d8_bind_textures_and_apply_state", "end": 0x005D2CF9,
        "body_sha256": "88e0f011f4ca6a4fae6cac44a2eb42ed579e418e81310516f1cb48bf002c8478",
        "before_names": ("sub_5D2C70", "rf_d3d8_bind_textures_and_apply_state"), "before_comments": ("",),
        "comment": MARKER + ": Applies one packed D3D8 draw state with explicit texture handles. Nonnegative handle 0 binds D3D stage 0; nonnegative handle 1 binds stage 1; then 0x005D09C0 applies the packed texture-stage/blend/depth/fog descriptor. It performs no material-handle lookup or substitution.",
    },
    0x005D3FF0: {
        "name": "rf_d3d8_draw_immediate_polygon", "end": 0x005D4257,
        "body_sha256": "bcc5b13f660d51cb0c1a360f60b1cfbbdba5b1826340d2ba42e314568b4a5e65",
        "before_names": ("sub_5D3FF0", "rf_d3d8_draw_immediate_polygon"), "before_comments": ("",),
        "comment": MARKER + ": Converts immediate vertices and draws the polygon. Before conversion it calls 0x005D2C70 with the caller's packed state, pending primary handle 0x0187CCE8 as stage 0, and -1 for stage 1. Therefore every mesh reflection submission uses the last pending base-slot texture unless another path explicitly changes that global.",
    },
    0x005D78B0: {
        "name": "rf_d3d8_submit_mesh_faces", "end": 0x005D8CAB,
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "before_names": ("sub_5D78B0", "rf_d3d8_submit_mesh_faces"),
        "before_comments": (PRIOR_CONSUMER_COMMENT,),
        "comment": PRIOR_CONSUMER_COMMENT + "\n" + MARKER + ": Corrected reflection texture lifetime: material +0xB4 is only a positive presence gate. The reflection branch never passes or selects that handle; immediate drawing binds stage 0 from pending primary handle 0x0187CCE8, left by the last base-slot bind (slot 0 for type 0, slot 1 for type 1, and potentially prior state for untextured type 2). This is retail behavior, not an inferred environment-map bind.",
    },
    0x005DDB70: {
        "name": "rf_d3d8_submit_immediate_polygon", "end": 0x005DDD25,
        "body_sha256": "5be1ee97c7130e86f4d4b475fc50804d91de3fef13d716b6bf0db7102f2316ce",
        "before_names": ("sub_5DDB70", "rf_d3d8_submit_immediate_polygon"), "before_comments": ("",),
        "comment": MARKER + ": D3D8 immediate-polygon submission backend. It stages vertex pointers, optionally clips against the 48-plane/outcode path, performs vertex preparation, and forwards the surviving polygon plus vertex flags and packed state to 0x005D3FF0.",
    },
}

INSTRUCTIONS = {
    0x00571F36: ("a3e8cc8701", MARKER + ": Stores the pending primary texture handle; this is the only runtime writer after renderer initialization."),
    0x00571F3E: ("890deccc8701", MARKER + ": Stores the pending secondary texture handle."),
    0x005B8756: ("89840ab4000000", MARKER + ": Stores the resolved authored reflection-bitmap handle at material +0xB4."),
    0x005B8774: ("c78402b4000000ffffffff", MARKER + ": Stores -1 at material +0xB4 when the authored reflection-bitmap name is empty."),
    0x005C9DDC: ("8982b4000000", MARKER + ": Deserialization stores the resolved reflection-bitmap handle at material +0xB4."),
    0x005C9DE7: ("c780b4000000ffffffff", MARKER + ": Deserialization stores -1 at +0xB4 for an empty reflection-bitmap name."),
    0x005D2C8D: ("e89e0c0100", MARKER + ": Binds the explicit nonnegative primary handle to D3D texture stage 0."),
    0x005D2CDB: ("e8500c0100", MARKER + ": Binds the explicit nonnegative secondary handle to D3D texture stage 1; immediate polygons pass -1 here."),
    0x005D2CEF: ("e8ccdcffff", MARKER + ": Applies the packed state only after explicit texture binding; no reflection-handle remap occurs."),
    0x005D3FF8: ("a1e8cc8701", MARKER + ": Loads the pending primary texture handle that every immediate polygon passes as stage 0."),
    0x005D4002: ("e869ecffff", MARKER + ": Binds pending primary to stage 0, passes -1 for stage 1, and applies the polygon's packed state."),
    0x005D8333: ("e8f89bf9ff", MARKER + ": Type-0 base rendering leaves its selected texture frame as the pending primary handle."),
    0x005D8C82: ("51", MARKER + ": Pushes only the packed reflection state; no material +0xB4 texture handle is passed to submission."),
    0x005DDCCD: ("e81e63ffff", MARKER + ": Forwards the surviving polygon to immediate drawing, which consumes the pending primary texture handle."),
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
        raise RuntimeError("Reflection-binding preflight failed: " + "; ".join(failures))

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
    print("UNREALRED_REFLECTION_BINDING_ANNOTATED functions=%d instructions=%d failures=0" % (len(FUNCTIONS), len(INSTRUCTIONS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
