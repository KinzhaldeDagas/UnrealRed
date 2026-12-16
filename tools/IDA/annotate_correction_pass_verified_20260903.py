"""Apply the hash-locked 2026-09-03 RF.i64 annotation correction pass.

This pass is deliberately narrow: it restores cumulative verified comments that
were lost to last-writer-wins annotators and names one independently corroborated
player-view function. It never changes executable bytes, function boundaries, or
types.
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


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
AUTO_NAME_PATTERN = re.compile(r"^(?:sub|loc|locret|nullsub)_[0-9A-Fa-f]+$")

FUNCTIONS = {
    0x00442BC0: {
        "name": "rf_player_render_view",
        "end": 0x0044493F,
        "body_sha256": "6d4217dbb53b7dda025e694687a5c75d71a17bd78be8e875f1b31097bbaaa6e0",
        "before_names": ("sub_442BC0", "rf_player_render_view"),
        "before_comments": (
            "VERIFIED CORRECTION: Player-view frame renderer fog selection. An eligible liquid room uses its RGB, zero start, and room end. Outside that branch, enabled global fog first applies fixed RGB (92,61,27), then eligible level-custom RGB/start/end can override it in the same frame. Selected RGB also becomes clear color. Fog is disabled before later presentation overlays.\nUNREALRED VERIFIED [authored-sky-renderer] Player rendering passes no sky transform while angular speed is nonpositive and passes the current axis-rotation matrix while speed is positive.",
            "VERIFIED CORRECTION: Player-view frame renderer fog selection. An eligible liquid room uses its RGB, zero start, and room end. Outside that branch, enabled global fog first applies fixed RGB (92,61,27), then eligible level-custom RGB/start/end can override it in the same frame. Selected RGB also becomes clear color. Fog is disabled before later presentation overlays.\nUNREALRED VERIFIED [authored-sky-renderer] Player rendering passes no sky transform while angular speed is nonpositive and passes the current axis-rotation matrix while speed is positive.\nUNREALRED VERIFIED [correction-pass-20260903]: Root player-view frame renderer for one player/view; owns camera and FOV setup, world and authored-sky presentation, first-person weapon work, and ordered gameplay HUD/overlay dispatch.",
        ),
        "comment": "VERIFIED CORRECTION: Player-view frame renderer fog selection. An eligible liquid room uses its RGB, zero start, and room end. Outside that branch, enabled global fog first applies fixed RGB (92,61,27), then eligible level-custom RGB/start/end can override it in the same frame. Selected RGB also becomes clear color. Fog is disabled before later presentation overlays.\nUNREALRED VERIFIED [authored-sky-renderer] Player rendering passes no sky transform while angular speed is nonpositive and passes the current axis-rotation matrix while speed is positive.\nUNREALRED VERIFIED [correction-pass-20260903]: Root player-view frame renderer for one player/view; owns camera and FOV setup, world and authored-sky presentation, first-person weapon work, and ordered gameplay HUD/overlay dispatch.",
    },
    0x005D09C0: {
        "name": "rf_renderer_apply_packed_render_state",
        "end": 0x005D2AFA,
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "before_names": ("rf_renderer_apply_packed_render_state",),
        "before_comments": (
            "VERIFIED [world-light-fog-clip]: Packed D3D8 render-state dispatcher. Fog mode is descriptor bits 25..29 (extracted at 0x5DF740). Modes 0..2 enable D3DRS_FOGENABLE (28) only when RF's front-end flag 0x0187CCF0 is nonzero; otherwise they disable it. Mode 3 always clears RF's applied-fog byte and sets D3DRS_FOGENABLE=FALSE; modes above 3 leave fog unchanged. Both world projected-light modes 0x06110C42 and 0x06110C4B carry fog mode 3. The dual-stage 0x06110C4B path uses glograd*diffuse, ground-detail MODULATE2X, SRCALPHA/ONE, depth test, and no depth write.",
            "VERIFIED: Packed D3D8 renderer-mode state dispatcher. Its 0x06110C4B dynamic-light branch configures stage 0 as glograd*diffuse and stage 1 as wrapped ground-detail MODULATE2X(current), then uses additive source-alpha blending, no depth write, and no fog. Other dispatcher modes remain separately undecoded.\nUNREALRED VERIFIED [general-gap-20260830]: Decodes a packed renderer mode into D3D8 texture-stage, blend, depth, and fog state. Static-world case 4 selects base texture on UV0 then ordinary lightmap MODULATE on clamped UV1; it is not MODULATE2X.\nVERIFIED [world-light-fog-clip]: Packed D3D8 render-state dispatcher. Fog mode is descriptor bits 25..29 (extracted at 0x5DF740). Modes 0..2 enable D3DRS_FOGENABLE (28) only when RF's front-end flag 0x0187CCF0 is nonzero; otherwise they disable it. Mode 3 always clears RF's applied-fog byte and sets D3DRS_FOGENABLE=FALSE; modes above 3 leave fog unchanged. Both world projected-light modes 0x06110C42 and 0x06110C4B carry fog mode 3. The dual-stage 0x06110C4B path uses glograd*diffuse, ground-detail MODULATE2X, SRCALPHA/ONE, depth test, and no depth write.",
        ),
        "comment": "VERIFIED: Packed D3D8 renderer-mode state dispatcher. Its 0x06110C4B dynamic-light branch configures stage 0 as glograd*diffuse and stage 1 as wrapped ground-detail MODULATE2X(current), then uses additive source-alpha blending, no depth write, and no fog. Other dispatcher modes remain separately undecoded.\nUNREALRED VERIFIED [general-gap-20260830]: Decodes a packed renderer mode into D3D8 texture-stage, blend, depth, and fog state. Static-world case 4 selects base texture on UV0 then ordinary lightmap MODULATE on clamped UV1; it is not MODULATE2X.\nVERIFIED [world-light-fog-clip]: Packed D3D8 render-state dispatcher. Fog mode is descriptor bits 25..29 (extracted at 0x5DF740). Modes 0..2 enable D3DRS_FOGENABLE (28) only when RF's front-end flag 0x0187CCF0 is nonzero; otherwise they disable it. Mode 3 always clears RF's applied-fog byte and sets D3DRS_FOGENABLE=FALSE; modes above 3 leave fog unchanged. Both world projected-light modes 0x06110C42 and 0x06110C4B carry fog mode 3. The dual-stage 0x06110C4B path uses glograd*diffuse, ground-detail MODULATE2X, SRCALPHA/ONE, depth test, and no depth write.",
    },
}

INSTRUCTIONS = {
    0x005D2AD4: {
        "bytes": "c605e414e00100",
        "before_comments": (
            "VERIFIED [world-light-fog-clip]: Clears RF's applied-fog byte and sets D3DRS_FOGENABLE (28)=FALSE; projected-light fog mode 3 always reaches this branch.",
            "VERIFIED: Dynamic-light accumulation clears RF fog flag and sets D3DRS_FOGENABLE (28) = FALSE.\nVERIFIED [world-light-fog-clip]: Clears RF's applied-fog byte and sets D3DRS_FOGENABLE (28)=FALSE; projected-light fog mode 3 always reaches this branch.",
        ),
        "comment": "VERIFIED: Dynamic-light accumulation clears RF fog flag and sets D3DRS_FOGENABLE (28) = FALSE.\nVERIFIED [world-light-fog-clip]: Clears RF's applied-fog byte and sets D3DRS_FOGENABLE (28)=FALSE; projected-light fog mode 3 always reaches this branch.",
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
    result = []

    def visitor(ea, file_position, original_value, patched_value):
        result.append(hex_ea(ea))
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return result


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
    if input_sha256 != EXPECTED_SHA256:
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
        if current_comment not in update["before_comments"]:
            failures.append("unexpected instruction comment at %s" % hex_ea(ea))

    if failures:
        raise RuntimeError("Correction-pass preflight failed: " + "; ".join(failures))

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
                raise RuntimeError("Failed to reconcile function comment at %s" % hex_ea(ea))
        report["functions"].append({
            "address": hex_ea(ea),
            "end": hex_ea(update["end"]),
            "body_sha256": body_hash(ea, update["end"]),
            "before_name": before_name,
            "name": ida_funcs.get_func_name(ea),
            "before_comment": before_comment,
            "comment": ida_funcs.get_func_cmt(function, True) or "",
        })

    for ea, update in sorted(INSTRUCTIONS.items()):
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        if before_comment != update["comment"]:
            if not ida_bytes.set_cmt(ea, update["comment"], True):
                raise RuntimeError("Failed to reconcile instruction comment at %s" % hex_ea(ea))
        report["instructions"].append({
            "address": hex_ea(ea),
            "bytes": (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex(),
            "before_comment": before_comment,
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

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
        raise RuntimeError("Correction-pass readback failed: " + "; ".join(readback_failures))

    if not ida_loader.save_database(None, 0):
        raise RuntimeError("IDA failed to save RF.i64")
    report["database_saved"] = True
    report["patched_bytes_after"] = patched_addresses()
    report["failure_count"] = 0
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_CORRECTION_PASS_ANNOTATED functions=%d instructions=%d failures=0"
        % (len(report["functions"]), len(report["instructions"]))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    abandon_database()
    idc.qexit(1)
