"""Persist hash-locked RF sound-resource, voice-pool, and music evidence."""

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
MARKER = "UNREALRED VERIFIED [sound-backend]"

FUNCTIONS = {
    0x00567FB0: (
        "rf_gamesound_resolve_and_load",
        "Resolves a game-sound event to its registered 64-byte resource record and performs lazy resource loading before voice admission.",
    ),
    0x00568050: (
        "rf_gamesound_play_event",
        "Reclaims finished entries, then admits into the first free entry of the fixed 30-record common voice pool. Live voices are not evicted. Resource byte +0x3E selects streaming versus resident backend start, and source gain is multiplied by the selected channel-group gain.",
    ),
    0x00568410: (
        "rf_sound_channel_group_set_gain",
        "Accepts channel-group indices 0..3, stores the gain, and immediately reapplies gain/pan to all 30 active common voices in that group. Group index 1 also propagates to the separate streamed-instance set.",
    ),
    0x005685A0: (
        "rf_gamesound_voice_set_gain_and_pan",
        "Validates a generation-tagged common voice handle, stores source gain and pan, applies the voice's channel-group multiplier, and updates the live backend voice when nonpositional.",
    ),
    0x00568920: (
        "rf_sound_query_duration",
        "Resolves and lazy-loads one sound event, then returns the backend-reported duration for its registered resource.",
    ),
    0x00568970: (
        "rf_gamesound_voice_is_playing",
        "Validates a generation-tagged common voice handle and asks the backend whether that slot's live voice is still playing.",
    ),
    0x00568A00: (
        "rf_sound_backend_set_paused",
        "Selects one of the lower backend pause/resume operations from a boolean argument while the sound system is ready.",
    ),
    0x00568A20: (
        "rf_music_play_owned_filename",
        "Registers and lazy-loads one filename as music, multiplies caller gain by the configured music channel-group gain, selects resident or streaming start from resource byte +0x3E, and stores the owned resource and backend voice handles.",
    ),
    0x00568B20: (
        "rf_music_play_unowned_filename",
        "Registers and lazy-loads a one-shot music filename, applies channel-group zero gain, and starts a resident music backend voice without replacing the owned music globals.",
    ),
    0x00568BB0: (
        "rf_music_owned_is_playing",
        "Returns whether the owned music backend voice handle is nonnegative.",
    ),
    0x00568BD0: (
        "rf_music_owned_stop",
        "Stops the owned music backend voice when present, then clears both owned voice and resource handles.",
    ),
    0x00568C10: (
        "rf_music_owned_reset_and_stop",
        "Requests a lower backend music reset for a live owned voice, then follows the common owned-music stop and clear path.",
    ),
    0x00568C40: (
        "rf_music_owned_fade",
        "Forwards a fade duration or parameter to the lower backend for the current owned music voice when one exists.",
    ),
    0x00568C70: (
        "rf_streamed_group_one_set_gain",
        "Propagates channel-group index 1 gain to the separate streamed backend instances tracked outside the 30 common voice records.",
    ),
    0x00568F90: (
        "rf_sound_frontend_update",
        "Ages referenced nonpersistent sound resources across all 2600 registry records, then invokes the lower backend update.",
    ),
    0x00569010: (
        "rf_sound_release_unreferenced",
        "Stops and resets common and ambient frontend voices whose resources are no longer retained, then asks the lower backend to release unreferenced resources.",
    ),
    0x005C0220: (
        "rf_sound_find_or_register",
        "Performs case-insensitive lookup or registration in the 2600-entry, 64-byte sound registry. Stores authored gain/distance/rolloff data and derives resource bytes +0x3C and +0x3E from virtual-file metadata flags.",
    ),
    0x005C04C0: (
        "rf_sound_load_entry",
        "Lazy-loads a registered sound through the virtual filesystem and forwards filename, resolved source, size, resource options, and load mode to the lower backend. This RF wrapper is format-agnostic and contains no waveform codec loop.",
    ),
    0x005C07C0: (
        "rf_sound_backend_tick",
        "Invokes the active lower sound backend's periodic update operation.",
    ),
    0x005C07D0: (
        "rf_sound_backend_release_unreferenced",
        "Asks the active lower backend to release unreferenced sound resources, with the argument controlling the additional cleanup branch.",
    ),
    0x005C07F0: (
        "rf_sound_voice_start_resident",
        "Lazy-loads a sound resource, applies resource gain normalization when requested, and starts a lower backend effect voice with streaming selector zero.",
    ),
    0x005C08F0: (
        "rf_sound_voice_start_streaming",
        "Lazy-loads a sound resource, applies resource gain normalization when requested, and starts a lower backend effect voice with streaming selector one.",
    ),
    0x005C09B0: (
        "rf_music_voice_start_resident",
        "Lazy-loads in music mode, normalizes gain, rejects gain below 0.05, and starts a lower backend music voice with streaming selector zero.",
    ),
    0x005C0A60: (
        "rf_music_voice_start_streaming",
        "Bounds-checks the resource index, lazy-loads in music mode, rejects normalized gain below 0.05, and starts a lower backend music voice with streaming selector one.",
    ),
    0x005C0B30: (
        "rf_streaming_voice_set_position",
        "Updates the backend position associated with a streaming sound voice when the active backend and handle are valid.",
    ),
    0x005C1250: (
        "rf_sound_backend_voice_stop",
        "Stops a valid lower backend voice handle.",
    ),
    0x005C1290: (
        "rf_music_backend_reset",
        "Requests the lower backend reset operation for a valid music voice handle.",
    ),
    0x005C1300: (
        "rf_music_backend_fade",
        "Forwards a fade duration or parameter for a valid lower backend music voice handle.",
    ),
    0x005C1340: (
        "rf_sound_backend_voice_is_playing",
        "Queries the active lower backend for whether a voice handle is still playing.",
    ),
    0x005C1380: (
        "rf_sound_backend_voice_set_gain",
        "Updates gain on a valid lower backend voice handle.",
    ),
    0x005C1470: (
        "rf_sound_backend_voice_set_pan",
        "Updates pan on a valid lower backend voice handle.",
    ),
    0x005C1740: (
        "rf_sound_file_probe",
        "Resolves virtual-file metadata for a proposed sound filename before registry admission.",
    ),
    0x005C1840: (
        "rf_sound_query_duration_backend",
        "Bounds-checks and lazy-loads a registered sound, then returns its lower backend duration.",
    ),
}

INSTRUCTIONS = {
    0x005680B1: "Finished-voice reclamation scans exactly 30 common voice records.",
    0x00568109: "New voice admission scans exactly 30 records and uses the first free slot; no live-voice eviction path follows.",
    0x00568141: "Read resource byte +0x3E to choose streaming versus resident effect-voice start.",
    0x0056815E: "Multiply caller source gain by the indexed channel-group gain before streaming start.",
    0x00568197: "Multiply caller source gain by the same indexed channel-group gain before resident start.",
    0x0056842C: "Only channel-group indices below four are accepted.",
    0x00568456: "A channel-group gain change immediately visits all 30 common voice records.",
    0x005684A8: "Channel-group index 1 additionally propagates into the separate streamed-instance set.",
    0x00568AAE: "Owned music reads resource byte +0x3E to select streaming or resident music start.",
    0x005C0329: "The registered sound-resource capacity is exactly 2600 records.",
    0x005C043E: "Store virtual-file metadata bit 0x20000000 as sound-resource byte +0x3C.",
    0x005C0457: "Store virtual-file metadata bit 0x40000000 as sound-resource byte +0x3E; frontend playback uses this as the streaming selector.",
    0x005C051E: "A nonnegative sound-resource field +0x30 means the lower backend resource is already loaded.",
    0x005C067D: "Forward the virtual filename, resolved source/buffer, size, record +0x34 options, and caller load mode to the lower backend loader.",
    0x005C0691: "Persist the loader's third argument at sound-resource byte +0x3F after the lazy-load attempt.",
    0x005C09FC: "Resident music rejects normalized gain below the exact 0.05 backend admission threshold.",
    0x005C0A2D: "Resident music passes streaming selector zero to the lower backend voice start.",
    0x005C0AC3: "Streaming music rejects normalized gain below the same exact 0.05 threshold.",
    0x005C0AF4: "Streaming music passes streaming selector one to the lower backend voice start.",
}

DATA = {
    0x00663EA8: (
        "rf_music_channel_group_index",
        "Channel-group index multiplied into owned music gain before backend voice start.",
    ),
    0x01808944: (
        "rf_sound_channel_group_gains",
        "Four floating-point channel-group gains. User settings write indices 0, 1, and 2; index 1 also propagates to streamed instances.",
    ),
    0x01808954: (
        "rf_music_owned_backend_voice",
        "Current owned music backend voice handle, or -1 when no owned music is active.",
    ),
    0x01808958: (
        "rf_music_owned_sound_handle",
        "Registered sound-resource handle owned by the current music lifecycle.",
    ),
    0x01808BD0: (
        "rf_gamesound_voice_pool",
        "Fixed common game-sound pool: 30 records, 44 bytes each, with backend voice +0, sound handle +4, channel group +8, generation +12, source gain +16, pan +20, and positional flag +40.",
    ),
    0x01D85DB8: (
        "rf_sound_resource_registry",
        "Fixed registry of 2600 sound-resource records, 64 bytes each.",
    ),
    0x01DAE7C8: (
        "rf_sound_resource_count",
        "Current number of registered 64-byte sound resources; hard capacity is 2600.",
    ),
    0x01DAE7CC: (
        "rf_sound_backend_ready",
        "Nonzero while the lower sound backend is available for load, playback, query, and release operations.",
    ),
    0x01DAE7D0: (
        "rf_sound_backend_mode",
        "Lower sound backend mode; the decoded load and voice-start wrappers dispatch when this value equals one.",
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
            "sound_resource_capacity": 2600,
            "sound_resource_bytes": 64,
            "common_voice_slots": 30,
            "common_voice_bytes": 44,
            "channel_group_count": 4,
            "stream_selector_record_offset": "0x3E",
            "music_backend_minimum_gain": 0.05,
            "rf_wrapper_contains_waveform_codec_loop": False,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_SOUND_BACKEND_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (
            len(function_results),
            len(instruction_results),
            len(data_results),
            input_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
