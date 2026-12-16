"""Read-only verification of the RF RFL-backed world-UID ownership decode."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_nalt
import ida_typeinf
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

FUNCTION_NAMES = {
    0x00475830: "rf_ambient_sound_create",
    0x00475A50: "rf_ambient_sounds_update",
    0x00475C60: "rf_ambient_sound_find_by_uid",
    0x00475CA0: "rf_ambient_sound_disable_by_uid",
    0x00475CE0: "rf_ambient_sound_enable_by_uid",
    0x00477D30: "rf_push_region_find_containing_point",
    0x00478760: "rf_rfl_light_find_by_uid",
    0x004787C0: "rf_particle_emitter_find_by_uid",
    0x00478820: "rf_bolt_emitter_find_by_uid",
    0x00478880: "rf_push_region_find_by_uid",
    0x0047B7A0: "rf_rfl_light_set_enabled",
    0x0047B8F0: "rf_rfl_particle_emitters_section_load",
    0x0047BEB0: "rf_rfl_bolt_emitters_section_load",
    0x0047E990: "rf_rfl_ambient_sounds_section_load",
    0x0047FC70: "rf_rfl_push_regions_section_load",
    0x004C1120: "rf_bolt_emitter_refresh_attachment",
    0x004C1160: "rf_bolt_emitter_enable",
    0x004C1190: "rf_bolt_emitter_disable",
    0x004CD520: "rf_particle_emitter_spawn_particle",
    0x004CDAA0: "rf_particle_emitter_initialize",
    0x004CDF40: "rf_particle_emitter_process",
    0x004CE070: "rf_particle_emitter_enable",
    0x004CE0B0: "rf_particle_emitter_disable",
    0x004CE380: "rf_particle_emitter_definition_parse",
    0x004CEC90: "rf_particle_emitter_create",
    0x004F74A0: "rf_mission_target_activate_reverse_by_uid",
    0x004FBD50: "rf_event_push_region_state_apply_forward",
    0x004FBF40: "rf_event_bolt_state_apply_forward",
    0x004FBFB0: "rf_event_particle_state_apply_forward",
    0x004FCFB0: "rf_event_push_region_state_apply_reverse",
    0x004FD0F0: "rf_event_bolt_state_apply_reverse",
    0x004FD150: "rf_event_particle_state_apply_reverse",
    0x004FFFD0: "rf_event_set_light_state_apply_forward",
    0x00500090: "rf_event_switch_apply_targets",
    0x00500360: "rf_event_switch_toggle_apply_forward",
}

COMMENT_ONLY_FUNCTIONS = {
    0x00477EC0: "raw flags include bit 0x40",
    0x004C1010: "derived endpoint and spatial-owner state",
}

GLOBALS = {
    0x006FB208: "rf_ambient_sound_list_head",
    0x006FC3B8: "rf_particle_emitter_registry",
    0x006FC3C4: "rf_bolt_emitter_registry",
    0x006FC3D0: "rf_rfl_light_registry",
    0x006FC3F4: "rf_push_region_registry",
}

ENUM_MEMBERS = {
    "RF_RFL_SECTION_AMBIENT_SOUNDS": 0x500,
    "RF_RFL_SECTION_PARTICLE_EMITTERS": 0xA00,
    "RF_RFL_SECTION_BOLT_EMITTERS": 0xE00,
    "RF_RFL_SECTION_PUSH_REGIONS": 0x1100,
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main():
    ida_auto.auto_wait()
    report_path = os.environ.get("UNREALRED_WORLD_UID_VERIFY_REPORT", "")
    if not report_path:
        raise RuntimeError("UNREALRED_WORLD_UID_VERIFY_REPORT is required")

    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    checks = []
    for ea, expected_name in sorted(FUNCTION_NAMES.items()):
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        checks.append(
            {
                "kind": "function",
                "address": "0x%08X" % ea,
                "exact_start": bool(function and function.start_ea == ea),
                "expected_name": expected_name,
                "actual_name": actual_name,
                "name_ok": actual_name == expected_name,
                "comment_ok": "UNREALRED VERIFIED [" in (comment or ""),
            }
        )

    for ea, marker in sorted(COMMENT_ONLY_FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        checks.append(
            {
                "kind": "comment_only_function",
                "address": "0x%08X" % ea,
                "exact_start": bool(function and function.start_ea == ea),
                "expected_name": "",
                "actual_name": ida_funcs.get_func_name(ea) if function else "",
                "name_ok": True,
                "comment_ok": marker in (comment or ""),
            }
        )

    for ea, expected_name in sorted(GLOBALS.items()):
        comment = ida_bytes.get_cmt(ea, True) or ""
        checks.append(
            {
                "kind": "global",
                "address": "0x%08X" % ea,
                "exact_start": True,
                "expected_name": expected_name,
                "actual_name": idc.get_name(ea) or "",
                "name_ok": (idc.get_name(ea) or "") == expected_name,
                "comment_ok": "UNREALRED VERIFIED [world-uid-ownership]" in comment,
            }
        )

    type_library = ida_typeinf.get_idati()
    enum_ordinal = ida_typeinf.get_type_ordinal(type_library, "RFRflSectionId")
    if not enum_ordinal:
        raise RuntimeError("RFRflSectionId is missing")
    enum_text = ida_typeinf.idc_get_local_type(
        enum_ordinal, ida_typeinf.PRTYPE_MULTI | ida_typeinf.PRTYPE_DEF
    ) or ""
    enum_checks = []
    for member_name, value in ENUM_MEMBERS.items():
        marker = "%s = 0x%X" % (member_name, value)
        enum_checks.append(
            {
                "name": member_name,
                "value": "0x%X" % value,
                "present": member_name in enum_text,
                "value_ok": marker in enum_text,
            }
        )

    patched_bytes = []

    def patched_visitor(ea, file_position, original_value, patched_value):
        patched_bytes.append("0x%08X" % ea)
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, patched_visitor)

    failures = [
        entry
        for entry in checks
        if not entry["exact_start"] or not entry["name_ok"] or not entry["comment_ok"]
    ]
    failures.extend(
        entry for entry in enum_checks if not entry["present"] or not entry["value_ok"]
    )
    if patched_bytes:
        failures.append({"patched_bytes": patched_bytes})

    report = {
        "database": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "checks": checks,
        "enum_ordinal": int(enum_ordinal),
        "enum_text": enum_text,
        "enum_checks": enum_checks,
        "patched_bytes": patched_bytes,
        "summary": {
            "function_count": len(FUNCTION_NAMES),
            "comment_only_function_count": len(COMMENT_ONLY_FUNCTIONS),
            "global_count": len(GLOBALS),
            "enum_member_count": len(ENUM_MEMBERS),
            "failure_count": len(failures),
        },
        "failures": failures,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "RF_WORLD_UID_VERIFY functions=%d comment_only=%d globals=%d enum_members=%d failures=%d"
        % (
            len(FUNCTION_NAMES),
            len(COMMENT_ONLY_FUNCTIONS),
            len(GLOBALS),
            len(ENUM_MEMBERS),
            len(failures),
        )
    )
    if failures:
        raise RuntimeError("World-UID ownership verification failed")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
