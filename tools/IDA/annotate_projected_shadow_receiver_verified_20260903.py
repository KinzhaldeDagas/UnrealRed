"""Persist the verified projected-shadow receiver decode into RF.i64.

The write set is limited to semantic names and cumulative repeatable comments.
Executable bytes, function boundaries, and types are never changed.
"""

import hashlib
import json
import os
import re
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
AUTO_NAME_PATTERN = re.compile(r"^(?:sub|loc|locret|nullsub)_[0-9A-Fa-f]+$")

MARKER = "UNREALRED VERIFIED [projected-shadow-receiver-20260903]"

FUNCTIONS = {
    0x00512A10: {
        "name": "rf_projected_shadow_clip_polygon",
        "end": 0x00512C49,
        "body_sha256": "230bf3bc39fbcfdd594b2a4ffc55c3720ccd6438184c666215a85e5caa2124a0",
        "before_names": ("rf_projected_shadow_clip_polygon",),
        "before_comments": (
            "UNREALRED VERIFIED [general-gap-20260830]: Clips one candidate polygon against the projected volume, computes projected texture coordinates, carries the view-fade alpha, and forwards surviving geometry for vertex emission.",
            "UNREALRED VERIFIED [general-gap-20260830]: Clips one candidate polygon against the projected volume, computes projected texture coordinates, carries the view-fade alpha, and forwards surviving geometry for vertex emission.\nUNREALRED VERIFIED [projected-shadow-receiver-20260903]: Iterates every face in one BSP-node face collection; rejects portals, Face+0x28 flags 0x04/0x40, and Face+0x04 values below 0.1; copies each complete cyclic vertex ring; clips it against all six projector planes; then computes UV/alpha and submits every surviving polygon.",
        ),
        "comment": "UNREALRED VERIFIED [general-gap-20260830]: Clips one candidate polygon against the projected volume, computes projected texture coordinates, carries the view-fade alpha, and forwards surviving geometry for vertex emission.\nUNREALRED VERIFIED [projected-shadow-receiver-20260903]: Iterates every face in one BSP-node face collection; rejects portals, Face+0x28 flags 0x04/0x40, and Face+0x04 values below 0.1; copies each complete cyclic vertex ring; clips it against all six projector planes; then computes UV/alpha and submits every surviving polygon.",
    },
    0x00512C50: {
        "name": "rf_projected_shadow_clip_solid_polygons",
        "end": 0x00512E89,
        "body_sha256": "9a9dad29ac09c50231a14ad3df4979ff2ce9a5a555890e0987b1127e8f556ea9",
        "before_names": ("sub_512C50", "rf_projected_shadow_clip_solid_polygons"),
        "before_comments": (
            "",
            "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Solid-face counterpart of 0x00512A10. It walks the solid face collection through its alternate iterator, applies the same portal/0x44/Face+0x04 admission and six-plane clip, computes projector UV and view-fade alpha, optionally transforms surviving positions back from solid-local space, and emits every surviving polygon.",
        ),
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Solid-face counterpart of 0x00512A10. It walks the solid face collection through its alternate iterator, applies the same portal/0x44/Face+0x04 admission and six-plane clip, computes projector UV and view-fade alpha, optionally transforms surviving positions back from solid-local space, and emits every surviving polygon.",
    },
    0x00512E90: {
        "name": "rf_projected_shadow_walk_intersecting_geometry",
        "end": 0x00512FCD,
        "body_sha256": "de752d6473f9cdf30d175b265588e46a39a8a2741fe38eb81de8035b8e1387f6",
        "before_names": ("rf_projected_shadow_walk_intersecting_geometry",),
        "before_comments": (
            "UNREALRED VERIFIED [general-gap-20260830]: Recursively walks intersecting level geometry for one projected-shadow volume and clips each admitted candidate polygon.",
            "UNREALRED VERIFIED [general-gap-20260830]: Recursively walks intersecting level geometry for one projected-shadow volume and clips each admitted candidate polygon.\nUNREALRED VERIFIED [projected-shadow-receiver-20260903]: Binds the shadow texture, starts an explicit node stack at Room+0x3C, AABB-tests every node against Projector+0xE4/+0xF0, pushes both non-null children at Node+0x20/+0x24, processes the face collection at Node+0x18, and recursively traverses every room pointer in Room+0x6C. This is an all-overlap traversal, not a nearest-hit query.",
        ),
        "comment": "UNREALRED VERIFIED [general-gap-20260830]: Recursively walks intersecting level geometry for one projected-shadow volume and clips each admitted candidate polygon.\nUNREALRED VERIFIED [projected-shadow-receiver-20260903]: Binds the shadow texture, starts an explicit node stack at Room+0x3C, AABB-tests every node against Projector+0xE4/+0xF0, pushes both non-null children at Node+0x20/+0x24, processes the face collection at Node+0x18, and recursively traverses every room pointer in Room+0x6C. This is an all-overlap traversal, not a nearest-hit query.",
    },
    0x00512FD0: {
        "name": "rf_projected_shadow_build_and_submit",
        "end": 0x005137E7,
        "body_sha256": "e04c982dbc0d49dc59d6f2e647d703988ebace3f2ddde5b37f0b77e0d8d4fd89",
        "before_names": ("rf_projected_shadow_build_and_submit",),
        "before_comments": (
            "UNREALRED VERIFIED [general-gap-20260830]: Builds and submits one texture-projected shadow volume, refuses work once the global per-frame count reaches eight, and gathers intersecting room and solid geometry.",
            "UNREALRED VERIFIED [general-gap-20260830]: Builds and submits one texture-projected shadow volume, refuses work once the global per-frame count reaches eight, and gathers intersecting room and solid geometry.\nUNREALRED VERIFIED [projected-shadow-receiver-20260903]: Constructs six 16-byte projector clip planes, submits the source room through the full BSP-node traversal, transforms that projector state into every matching solid instance before clipping its complete face collection, and repeats the room traversal for every adjacent room whose bounds overlap the projector volume.",
        ),
        "comment": "UNREALRED VERIFIED [general-gap-20260830]: Builds and submits one texture-projected shadow volume, refuses work once the global per-frame count reaches eight, and gathers intersecting room and solid geometry.\nUNREALRED VERIFIED [projected-shadow-receiver-20260903]: Constructs six 16-byte projector clip planes, submits the source room through the full BSP-node traversal, transforms that projector state into every matching solid instance before clipping its complete face collection, and repeats the room traversal for every adjacent room whose bounds overlap the projector volume.",
    },
    0x005C8BD0: {
        "name": "rf_clip_polygon_against_plane",
        "end": 0x005C8D74,
        "body_sha256": "88deef6f33fbd212da5af5672cc5cfbe44c84fb68f73d4e5ad29c9ec560c2de5",
        "before_names": ("sub_5C8BD0", "rf_clip_polygon_against_plane"),
        "before_comments": (
            "",
            "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Clips one cyclic 3D polygon against one 16-byte plane. It retains vertices on the classifier's accepted side and linearly inserts an intersection vertex whenever an edge crosses the plane, returning the new vertex count.",
        ),
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Clips one cyclic 3D polygon against one 16-byte plane. It retains vertices on the classifier's accepted side and linearly inserts an intersection vertex whenever an edge crosses the plane, returning the new vertex count.",
    },
    0x005C8E30: {
        "name": "rf_clip_polygon_against_planes",
        "end": 0x005C8F4E,
        "body_sha256": "b46063fe91ffa6f8f56841d1f79381c8ca22513e1f522b5b07d8f2a9b72ebb71",
        "before_names": ("sub_5C8E30", "rf_clip_polygon_against_planes"),
        "before_comments": (
            "",
            "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Generic convex-volume polygon clipper. It rejects input counts of 32 or more, ping-pongs the vertex list through each consecutive 16-byte plane via 0x005C8BD0, rejects as soon as fewer than three vertices survive, copies the final buffer when needed, and returns the surviving polygon count. Projected shadows call it with six planes.",
        ),
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Generic convex-volume polygon clipper. It rejects input counts of 32 or more, ping-pongs the vertex list through each consecutive 16-byte plane via 0x005C8BD0, rejects as soon as fewer than three vertices survive, copies the final buffer when needed, and returns the surviving polygon count. Projected shadows call it with six planes.",
    },
}

INSTRUCTIONS = {
    0x00512B09: {
        "bytes": "e822630b00",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Clips one complete world/BSP face polygon sequentially against all six projector planes.",
    },
    0x00512D49: {
        "bytes": "e8e2600b00",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Clips one complete transformed-solid face polygon sequentially against all six projector planes.",
    },
    0x00512F04: {
        "bytes": "e8078ff7ff",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Rejects a room BSP node unless its Node+0x00/+0x0C AABB overlaps Projector+0xE4/+0xF0.",
    },
    0x00512F6E: {
        "bytes": "e89dfaffff",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Processes the admitted node's entire Node+0x18 face collection; there is no nearest-hit selection.",
    },
    0x00512FBF: {
        "bytes": "e8ccfeffff",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Recursively traverses each room pointer stored in the current Room+0x6C collection.",
    },
    0x00513669: {
        "bytes": "e822f8ffff",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Submits the source room through the complete overlapping-node and linked-room receiver traversal.",
    },
    0x005136FC: {
        "bytes": "e84ff5ffff",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Clips and emits every surviving face polygon from one matching solid using projector state transformed into solid-local space.",
    },
    0x005137D6: {
        "bytes": "e8b5f6ffff",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Repeats the full receiver traversal for an adjacent room whose bounds overlap the projector volume.",
    },
    0x005C8ED5: {
        "bytes": "e8f6fcffff",
        "comment": "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Applies the next 16-byte plane clip while ping-ponging the polygon's current and scratch vertex buffers.",
    },
}


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_hash(start, end):
    return hashlib.sha256(ida_bytes.get_bytes(start, end - start) or b"").hexdigest()


def patched_addresses():
    addresses = []

    def visitor(ea, _file_position, _original_value, _patched_value):
        addresses.append(hex_ea(ea))
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return addresses


def abandon_database():
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path as argv[1]")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)
    if patched_addresses():
        raise RuntimeError("RF.i64 contains patched executable bytes")

    failures = []
    for ea, update in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea or function.end_ea != update["end"]:
            failures.append("unexpected function boundary at %s" % hex_ea(ea))
            continue
        if body_hash(ea, update["end"]) != update["body_sha256"]:
            failures.append("function body hash mismatch at %s" % hex_ea(ea))
        current_name = ida_funcs.get_func_name(ea)
        if current_name not in update["before_names"]:
            failures.append("unexpected name %s at %s" % (current_name, hex_ea(ea)))
        collision = ida_name.get_name_ea(idc.BADADDR, update["name"])
        if collision not in (idc.BADADDR, ea):
            failures.append("name collision for %s at %s" % (update["name"], hex_ea(collision)))
        current_comment = ida_funcs.get_func_cmt(function, True) or ""
        if current_comment not in update["before_comments"]:
            failures.append("unexpected function comment at %s" % hex_ea(ea))

    for ea, update in sorted(INSTRUCTIONS.items()):
        if not ida_bytes.is_code(ida_bytes.get_full_flags(ea)):
            failures.append("missing instruction at %s" % hex_ea(ea))
            continue
        actual_bytes = (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex()
        if actual_bytes != update["bytes"]:
            failures.append("instruction byte mismatch at %s" % hex_ea(ea))
        current_comment = ida_bytes.get_cmt(ea, True) or ""
        if current_comment not in ("", update["comment"]):
            failures.append("unexpected instruction comment at %s" % hex_ea(ea))

    if failures:
        raise RuntimeError("Projected-shadow receiver preflight failed: " + "; ".join(failures))

    report = {
        "database": idc.get_idb_path(),
        "database_saved": False,
        "input_path": input_path,
        "input_sha256": input_sha256,
        "patched_bytes_before": patched_addresses(),
        "functions": [],
        "instructions": [],
    }

    for ea, update in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        before_name = ida_funcs.get_func_name(ea)
        before_comment = ida_funcs.get_func_cmt(function, True) or ""
        if before_name != update["name"]:
            if not AUTO_NAME_PATTERN.match(before_name):
                raise RuntimeError("Refusing to replace non-auto name at %s" % hex_ea(ea))
            if not ida_name.set_name(ea, update["name"], ida_name.SN_FORCE | ida_name.SN_NOWARN):
                raise RuntimeError("Failed to name function at %s" % hex_ea(ea))
        if before_comment != update["comment"]:
            if not ida_funcs.set_func_cmt(function, update["comment"], True):
                raise RuntimeError("Failed to set function comment at %s" % hex_ea(ea))
        report["functions"].append(
            {
                "address": hex_ea(ea),
                "end": hex_ea(update["end"]),
                "body_sha256": body_hash(ea, update["end"]),
                "before_name": before_name,
                "name": ida_funcs.get_func_name(ea),
                "before_comment": before_comment,
                "comment": ida_funcs.get_func_cmt(function, True) or "",
            }
        )

    for ea, update in sorted(INSTRUCTIONS.items()):
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        if before_comment != update["comment"]:
            if not ida_bytes.set_cmt(ea, update["comment"], True):
                raise RuntimeError("Failed to set instruction comment at %s" % hex_ea(ea))
        report["instructions"].append(
            {
                "address": hex_ea(ea),
                "bytes": (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex(),
                "before_comment": before_comment,
                "comment": ida_bytes.get_cmt(ea, True) or "",
            }
        )

    readback_failures = []
    for ea, update in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if ida_funcs.get_func_name(ea) != update["name"]:
            readback_failures.append("name readback failed at %s" % hex_ea(ea))
        if (ida_funcs.get_func_cmt(function, True) or "") != update["comment"]:
            readback_failures.append("comment readback failed at %s" % hex_ea(ea))
        if body_hash(ea, update["end"]) != update["body_sha256"]:
            readback_failures.append("body changed at %s" % hex_ea(ea))
    for ea, update in sorted(INSTRUCTIONS.items()):
        if (ida_bytes.get_cmt(ea, True) or "") != update["comment"]:
            readback_failures.append("instruction comment readback failed at %s" % hex_ea(ea))
    if patched_addresses():
        readback_failures.append("database gained patched bytes")
    if readback_failures:
        raise RuntimeError("Projected-shadow receiver readback failed: " + "; ".join(readback_failures))

    if not ida_loader.save_database(None, 0):
        raise RuntimeError("IDA failed to save RF.i64")
    report["database_saved"] = True
    report["patched_bytes_after"] = patched_addresses()
    report["failure_count"] = 0
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_PROJECTED_SHADOW_RECEIVER_ANNOTATED functions=%d instructions=%d failures=0"
        % (len(report["functions"]), len(report["instructions"]))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    abandon_database()
    idc.qexit(1)
