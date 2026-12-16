"""Persist the verified retail detail-toggle state lifetime into RF.i64."""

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
import ida_segment
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [detail-toggle-lifetime-20260903]"
PRIOR_DISPATCH_COMMENT = "VERIFIED: Packed D3D8 renderer-mode state dispatcher. Its 0x06110C4B dynamic-light branch configures stage 0 as glograd*diffuse and stage 1 as wrapped ground-detail MODULATE2X(current), then uses additive source-alpha blending, no depth write, and no fog. Other dispatcher modes remain separately undecoded.\nUNREALRED VERIFIED [general-gap-20260830]: Decodes a packed renderer mode into D3D8 texture-stage, blend, depth, and fog state. Static-world case 4 selects base texture on UV0 then ordinary lightmap MODULATE on clamped UV1; it is not MODULATE2X.\nVERIFIED [world-light-fog-clip]: Packed D3D8 render-state dispatcher. Fog mode is descriptor bits 25..29 (extracted at 0x5DF740). Modes 0..2 enable D3DRS_FOGENABLE (28) only when RF's front-end flag 0x0187CCF0 is nonzero; otherwise they disable it. Mode 3 always clears RF's applied-fog byte and sets D3DRS_FOGENABLE=FALSE; modes above 3 leave fog unchanged. Both world projected-light modes 0x06110C42 and 0x06110C4B carry fog mode 3. The dual-stage 0x06110C4B path uses glograd*diffuse, ground-detail MODULATE2X, SRCALPHA/ONE, depth test, and no depth write."

FUNCTIONS = {
    0x005D0850: {
        "name": "rf_renderer_toggle_trilinear_filtering", "end": 0x005D08D5,
        "body_sha256": "041be43e4a9f8784ad819d22913adafce4459b0a286b61f15ee3c4a75289db18",
        "materialize": True, "before_names": ("", "rf_renderer_toggle_trilinear_filtering"),
        "before_comments": ("",),
        "comment": MARKER + ": Toggles renderer byte 0x01E014E7 only when the D3D device-ready global is nonzero, then immediately writes stage-0 D3DTSS_MIPFILTER as LINEAR (enabled) or POINT (disabled).",
    },
    0x005D08E0: {
        "name": "rf_renderer_toggle_detail_textures", "end": 0x005D09B9,
        "body_sha256": "4f51bc1e3fb42cdd3070ab3566ae6971fd53e1916af0634458a0000009b42bfb",
        "materialize": True, "before_names": ("", "rf_renderer_toggle_detail_textures"),
        "before_comments": ("",),
        "comment": MARKER + ": Toggles rf_detail_textures_enabled only when the D3D device-ready global is nonzero. It directly writes stage-1 MIPFILTER LINEAR and LOD bias -1.5 when enabled, or MIPFILTER NONE and LOD bias 0 when disabled; it performs no texture bind or unbind.",
    },
    0x005D09C0: {
        "name": "rf_renderer_apply_packed_render_state", "end": 0x005D2AFA,
        "body_sha256": "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2",
        "materialize": False, "before_names": ("rf_renderer_apply_packed_render_state",),
        "before_comments": (PRIOR_DISPATCH_COMMENT,),
        "comment": PRIOR_DISPATCH_COMMENT + "\n" + MARKER + ": Corrected detail-option lifetime. Equal packed descriptors return before all state writes. A changed descriptor always restores stage-0 LOD bias -0.75. Texture modes 10 and 11 explicitly force stage-1 MIPFILTER LINEAR, while no packed mode writes stage-1 LOD bias. Therefore the detail toggle's stage-1 bias persists until the next toggle, but its disabled MIPFILTER can be overwritten by mode 10/11 without consulting the option byte.",
    },
}

GLOBALS = {
    0x00646D04: ("rf_detail_texture_lod_bias", ("flt_646D04", "rf_detail_texture_lod_bias"), MARKER + ": IEEE-754 value -1.5 written to stage-1 D3DTSS_MIPMAPLODBIAS when detail textures are enabled."),
    0x00664A3E: ("rf_detail_textures_enabled", ("byte_664A3E", "rf_detail_textures_enabled"), MARKER + ": Retail detail-option byte. PE initial value is 1; only its toggle routine writes it, and only the generic vertex builder otherwise reads it. The projected-world-light bind path does not consult it."),
    0x00664A48: ("rf_stage0_texture_lod_bias", ("dword_664A48", "rf_stage0_texture_lod_bias"), MARKER + ": IEEE-754 value -0.75 unconditionally restored to stage 0 whenever a changed packed render descriptor is applied."),
}

OLD_DETAIL_ON = "VERIFIED: Detail-enabled branch sets stage 1 D3DTSS_MIPFILTER (18) = D3DTEXF_LINEAR (2)."
OLD_DETAIL_BIAS = "VERIFIED: Detail-enabled branch sets stage 1 D3DTSS_MIPMAPLODBIAS (19) from the decoded -1.5 constant."
OLD_DETAIL_OFF = "VERIFIED: Detail-disabled branch sets stage 1 D3DTSS_MIPFILTER (18) = D3DTEXF_NONE (0)."
OLD_CAPABILITY = "VERIFIED: Dynamic-light detail branch tests renderer multitexture capability before choosing a second texture stage."

INSTRUCTIONS = {
    0x005D08F3: ("0fb6053e4a6600", MARKER + ": Reads the current detail-option byte before Boolean inversion."),
    0x005D0901: ("a23e4a6600", MARKER + ": Sole executable writer stores the inverted detail-option byte."),
    0x005D0911: ("6a02", OLD_DETAIL_ON + "\n" + MARKER + ": Direct toggle write; this does not bind the ground-detail texture."),
    0x005D092E: ("d905046d6400", OLD_DETAIL_BIAS + "\n" + MARKER + ": Loads exact IEEE-754 value -1.5."),
    0x005D0966: ("6a00", OLD_DETAIL_OFF + "\n" + MARKER + ": Direct toggle write; later packed texture modes 10/11 may replace it with LINEAR."),
    0x005D0983: ("d9ee", MARKER + ": Detail-disabled branch loads zero for stage-1 MIPMAPLODBIAS."),
    0x005D09F9: ("85c9", MARKER + ": Equal-descriptor cache hit exits before any packed render-state writes."),
    0x005D0A63: ("8b0d484a6600", MARKER + ": Changed packed descriptor loads the independent stage-0 LOD bias -0.75."),
    0x005D209B: ("6a02", MARKER + ": Packed texture mode 10 forces stage-1 MIPFILTER LINEAR without reading the detail option."),
    0x005D230F: ("6a02", MARKER + ": Packed texture mode 11 forces stage-1 MIPFILTER LINEAR without reading the detail option."),
    0x005D527D: ("0fb6153e4a6600", MARKER + ": Only non-toggle read of the detail-option byte; gates an auxiliary generic-vertex value together with the renderer fog/front-end byte."),
    0x005E9A1E: ("0fb60df4edda01", OLD_CAPABILITY + "\n" + MARKER + ": Projected-light stage-1 admission checks capability/compatibility globals, not rf_detail_textures_enabled."),
    0x005E9AAA: ("8b0d0c4a6600", MARKER + ": Loads ground_detailmap01.tga for the admitted dual-stage projected-light path without consulting the detail-option byte."),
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
    def visitor(ea, _position, _old, _new):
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
        if update["materialize"]:
            if function and (function.start_ea != ea or function.end_ea != update["end"]):
                failures.append("boundary 0x%08X" % ea)
        elif not function or function.start_ea != ea or function.end_ea != update["end"]:
            failures.append("boundary 0x%08X" % ea)
        if body_hash(ea, update["end"]) != update["body_sha256"]:
            failures.append("body 0x%08X" % ea)
        current_name = ida_funcs.get_func_name(ea) if function else (idc.get_name(ea) or "")
        if current_name not in update["before_names"]:
            failures.append("name 0x%08X" % ea)
        current_comment = ida_funcs.get_func_cmt(function, True) if function else ""
        if (current_comment or "") not in update["before_comments"] + (update["comment"],):
            failures.append("comment 0x%08X" % ea)
        collision = ida_name.get_name_ea(idc.BADADDR, update["name"])
        if collision not in (idc.BADADDR, ea):
            failures.append("collision %s" % update["name"])
    for ea, (name, before_names, comment) in sorted(GLOBALS.items()):
        if not ida_segment.getseg(ea) or (idc.get_name(ea) or "") not in before_names:
            failures.append("global 0x%08X" % ea)
        collision = ida_name.get_name_ea(idc.BADADDR, name)
        if collision not in (idc.BADADDR, ea):
            failures.append("collision %s" % name)
        if (ida_bytes.get_cmt(ea, True) or "") not in ("", comment):
            failures.append("global comment 0x%08X" % ea)
    for ea, (expected, comment) in sorted(INSTRUCTIONS.items()):
        if (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex() != expected:
            failures.append("instruction 0x%08X" % ea)
        current = ida_bytes.get_cmt(ea, True) or ""
        accepted = ("", comment)
        if "\n" in comment:
            accepted += (comment.split("\n", 1)[0],)
        if current not in accepted:
            failures.append("instruction comment 0x%08X" % ea)
    if failures:
        raise RuntimeError("Detail-toggle-lifetime preflight failed: " + "; ".join(failures))

    report = {"database": idc.get_idb_path(), "database_saved": False,
              "input_sha256": EXPECTED_EXE_SHA256, "patched_bytes_before": patched_addresses(),
              "functions": [], "globals": [], "instructions": [], "materialized_function_count": 0}
    for ea, update in sorted(FUNCTIONS.items()):
        if not ida_funcs.get_func(ea):
            if not ida_funcs.add_func(ea, update["end"]):
                raise RuntimeError("Failed to materialize 0x%08X" % ea)
            report["materialized_function_count"] += 1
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
    for ea, (name, _before_names, comment) in sorted(GLOBALS.items()):
        before_name = idc.get_name(ea) or ""
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        if before_name != name and not ida_name.set_name(ea, name, ida_name.SN_FORCE | ida_name.SN_NOWARN):
            raise RuntimeError("Failed global name 0x%08X" % ea)
        if before_comment != comment and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed global comment 0x%08X" % ea)
        report["globals"].append({"address": "0x%08X" % ea, "before_name": before_name,
            "name": idc.get_name(ea) or "", "before_comment": before_comment,
            "comment": ida_bytes.get_cmt(ea, True) or ""})
    for ea, (expected, comment) in sorted(INSTRUCTIONS.items()):
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        if before_comment != comment and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed instruction comment 0x%08X" % ea)
        report["instructions"].append({"address": "0x%08X" % ea, "bytes": expected,
            "before_comment": before_comment, "comment": ida_bytes.get_cmt(ea, True) or ""})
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
    print("UNREALRED_DETAIL_TOGGLE_LIFETIME_ANNOTATED functions=%d globals=%d instructions=%d failures=0" %
          (len(FUNCTIONS), len(GLOBALS), len(INSTRUCTIONS)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
