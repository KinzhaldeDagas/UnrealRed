"""Persist hash-locked RF ambient-audio ownership and admission evidence."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [ambient-audio]"

FUNCTIONS = {
    0x0040D0F0: (
        "rf_replicator_is_armed",
        "Returns true exactly when the embedded millisecond deadline is nonnegative; reset state -1 is disarmed.",
    ),
    0x004756C0: (
        "rf_ambient_sound_system_construct",
        "Initializes the persistent ambient intrusive-list sentinel, tail, record count, and level-owned bookkeeping, then registers shutdown cleanup.",
    ),
    0x00475710: (
        "rf_ambient_sounds_destroy_all",
        "Walks the persistent ambient intrusive list safely and destroys every 0x3C-byte record.",
    ),
    0x00475750: (
        "rf_ambient_sound_destroy",
        "Unlinks one persistent ambient record. If it owns a frontend slot, source gain is cleared before record destruction; the slot itself remains frontend-owned until level reset.",
    ),
    0x00475800: (
        "rf_ambient_sound_level_reset",
        "Runs ambient level cleanup and restores the persistent-list sentinel and tail to an empty state.",
    ),
    0x00475830: (
        "rf_ambient_sound_create",
        "Registers the sound resource, then allocates and links one 0x3C-byte persistent record: links +0/+4, UID +8, resource handle +12, frontend slot +16, position +20, filename +32, minimum distance +40, authored volume +44, rolloff +48, startup delay milliseconds +52, and timer/replicator +56.",
    ),
    0x004759D0: (
        "rf_ambient_sounds_initialize_frontend_slots",
        "Initial admission pass over every persistent record. Zero-delay records immediately reserve one of 25 frontend slots in list order; nonzero-delay records arm their +56 timer for the exact authored +52 milliseconds.",
    ),
    0x00475A50: (
        "rf_ambient_sounds_update",
        "Updates every persistent ambient record. Assigned records refresh frontend position; unassigned records whose timer is armed and elapsed retry 25-slot reservation, then reset the timer even when the pool remains full.",
    ),
    0x00475C60: (
        "rf_ambient_sound_find_by_uid",
        "Returns the first persistent ambient record whose UID at +8 matches the requested value.",
    ),
    0x00475CA0: (
        "rf_ambient_sound_disable_by_uid",
        "Finds one persistent record and writes 0.0 only to its live frontend source gain. The authored volume at record +44 is preserved; an unassigned slot produces no frontend mutation.",
    ),
    0x00475CE0: (
        "rf_ambient_sound_enable_by_uid",
        "Finds one persistent record and restores its live frontend source gain from authored volume +44. An unassigned slot produces no frontend mutation.",
    ),
    0x00475D70: (
        "rf_ambient_sound_record_construct",
        "Constructs the embedded position, filename string, and timer/replicator fields of a 0x3C-byte persistent ambient record.",
    ),
    0x0047E990: (
        "rf_rfl_ambient_sounds_section_load",
        "Loads RFL section 0x500. Each version-180 record consumes UID, position, one ignored boolean byte, uint16-length filename, minimum distance, volume, version-103+ rolloff defaulting to 1.0, and version-103+ startup delay milliseconds defaulting to zero. Dedicated mode skips persistent creation after consuming the complete record.",
    ),
    0x005684D0: (
        "rf_positioned_voice_update",
        "Validates a generation-tagged common voice handle, stores source gain and position, recomputes positional gain/pan, applies channel-group gain, and updates its live backend voice.",
    ),
    0x00568780: (
        "rf_ambient_sound_resource_register",
        "Registers an ambient sound resource with minimum distance, authored volume, and rolloff only while the sound system is ready; otherwise returns -1.",
    ),
    0x005687C0: (
        "rf_ambient_voice_reserve_frontend_slot",
        "Scans exactly 25 frontend ambient slots for the first free record, stores sound handle, position, and source gain, initializes backend voice to -1, and returns the slot index. Reservation does not start backend playback.",
    ),
    0x00568880: (
        "rf_ambient_voice_set_source_gain",
        "For a valid assigned frontend slot 0..24, updates only its live source-gain field at +20.",
    ),
    0x005688D0: (
        "rf_ambient_voice_set_position",
        "For a valid assigned frontend slot 0..24, updates its three-float position at +8.",
    ),
    0x00568D20: (
        "rf_sound_update_listener_and_instances",
        "Updates listener transforms, 30 common positioned voices, and all 25 reserved ambient frontend slots. Ambient backend playback starts when recomputed gain is at least 0.1 and stops below 0.1 while the frontend slot remains reserved.",
    ),
    0x00569100: (
        "rf_ambient_voice_slot_reset",
        "Resets one 24-byte frontend ambient slot: sound handle -1, backend voice -1, zero position, and zero source gain.",
    ),
    0x00569140: (
        "rf_gamesound_initialize_level_state",
        "Initializes listener/channel state, resets 30 generation-tagged common voices, resets all 25 fixed frontend ambient slots, initializes the backend, and clears transient fields on 2600 sound resources.",
    ),
    0x0055EF80: (
        "rf_replicator_arm_milliseconds",
        "Arms the embedded deadline from a signed millisecond offset relative to the wrapped 1,072,800,000-millisecond game clock.",
    ),
    0x0055F020: (
        "rf_replicator_reset",
        "Disarms the embedded millisecond deadline by writing -1.",
    ),
    0x0055F040: (
        "rf_replicator_has_elapsed",
        "Tests an armed deadline against the wrapped game clock using the half-period 536,400,000-millisecond boundary.",
    ),
}

INSTRUCTIONS = {
    0x004759FB: "Persistent record +52 is the authored startup delay in milliseconds; zero reserves immediately and nonzero arms the embedded timer.",
    0x00475A2C: "Pass the exact authored startup-delay milliseconds from record +52 into the embedded +56 timer/replicator.",
    0x00475AA8: "An unassigned persistent record retries frontend reservation only after its embedded startup timer reports elapsed.",
    0x00475AE0: "Disarm the startup timer after its one reservation attempt, including when all 25 frontend slots are occupied.",
    0x0047EA4C: "Consume the version-gated ambient boolean byte; the return value is intentionally ignored by the retail loader.",
    0x0047EA5C: "Consume the ambient sound's uint16-length filename string.",
    0x0047EA6C: "Consume ambient minimum distance as the first authored float.",
    0x0047EA7F: "Consume ambient authored volume as the second authored float.",
    0x0047EA92: "Consume version-103+ ambient rolloff; older versions use 1.0.",
    0x0047EAA1: "Consume version-103+ ambient startup delay as signed milliseconds; older versions use zero.",
    0x0047EAB0: "Dedicated mode is checked only after the complete ambient record has been consumed; persistent runtime creation is skipped when the byte equals one.",
    0x0056880F: "Frontend ambient reservation scans exactly 25 slots.",
    0x00568E0B: "Listener update processes exactly 25 reserved frontend ambient slots.",
    0x00568E75: "Compare a live ambient backend voice against the exact 0.1 gain threshold; values below it stop the backend voice but retain the frontend slot.",
    0x00568EE2: "An ambient frontend slot with no backend voice starts one only when recomputed gain is at least 0.1.",
}

DATA = {
    0x006FB1FC: (
        "rf_ambient_sound_record_count",
        "Current number of linked 0x3C-byte persistent ambient records.",
    ),
    0x006FB208: (
        "rf_ambient_sound_list_head",
        "Persistent ambient intrusive-list sentinel/head link.",
    ),
    0x006FB20C: (
        "rf_ambient_sound_list_tail",
        "Persistent ambient intrusive-list tail link.",
    ),
    0x0180895C: (
        "rf_ambient_voice_channel_group",
        "Channel-group index applied to frontend ambient gain during listener updates.",
    ),
    0x01808968: (
        "rf_ambient_voice_pool",
        "Fixed frontend ambient pool: 25 records, 24 bytes each. Fields are sound handle +0, backend voice +4, position +8, and live source gain +20.",
    ),
}


def append_comment(existing, addition):
    existing = existing or ""
    addition = "%s: %s" % (MARKER, addition)
    if addition in existing:
        return existing, False
    return existing + ("\n" if existing else "") + addition, True


def hex_ea(ea):
    return "0x%08X" % ea


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    function_results = []
    for ea, (desired_name, summary) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
        if not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name function at %s" % hex_ea(ea))
        comment, changed = append_comment(
            ida_funcs.get_func_cmt(function, True), summary
        )
        if changed and not ida_funcs.set_func_cmt(function, comment, True):
            raise RuntimeError("Failed to comment function at %s" % hex_ea(ea))
        function_results.append({
            "address": hex_ea(ea),
            "name": ida_funcs.get_func_name(ea),
            "comment": ida_funcs.get_func_cmt(function, True) or "",
        })

    instruction_results = []
    for ea, summary in sorted(INSTRUCTIONS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing instruction at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment instruction at %s" % hex_ea(ea))
        instruction_results.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

    data_results = []
    for ea, (desired_name, summary) in sorted(DATA.items()):
        if not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name data at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment data at %s" % hex_ea(ea))
        data_results.append({
            "address": hex_ea(ea),
            "name": ida_name.get_name(ea),
            "comment": ida_bytes.get_cmt(ea, True) or "",
        })

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")
    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "database_saved": True,
        "verified_invariants": {
            "rfl_section": "0x00000500",
            "persistent_record_bytes": 60,
            "frontend_slot_count": 25,
            "frontend_slot_bytes": 24,
            "backend_start_gain": 0.1,
            "delayed_records_attempt_once_when_timer_elapsed": True,
            "frontend_reservation_starts_backend": False,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_AMBIENT_AUDIO_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
