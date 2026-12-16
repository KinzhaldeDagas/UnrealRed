"""Persist hash-locked RF particle lifecycle evidence into the canonical RF.i64."""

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
MARKER = "UNREALRED VERIFIED [vfx-particle-lifecycle]"

FUNCTIONS = {
    0x004CB200: (
        "rf_particle_pool_update",
        "Updates one live-particle list: ages and grows particles, moves or contact-traces them, then applies flagged acceleration, gravity, wind, squared color interpolation, VBM animation, and damage.",
    ),
    0x004CBC70: (
        "rf_particle_move_and_resolve_contact",
        "Sweeps one particle for the frame, resolves world or liquid contact, applies bounce and stick response, optionally emits collision fragments, and expires collide_and_die particles.",
    ),
    0x004CC220: (
        "rf_particle_decode_bounciness",
        "Returns particle flag bits 16..19 divided by 16.0; authored value 15 therefore decodes to 0.9375.",
    ),
    0x004CC250: (
        "rf_particle_decode_stickiness",
        "Returns the square of particle flag bits 20..23 divided by 16.0.",
    ),
    0x004CC290: (
        "rf_particle_spawn_collision_fragment",
        "Acquires a particle from the matching fixed pool and clones contact state while scaling radius and randomizing lifetime for an explode child.",
    ),
    0x004CC4E0: (
        "rf_particle_trace_world_contact",
        "Traces a particle segment through room geometry and optional liquid faces, recursively crossing eligible room boundaries with a five-call depth limit.",
    ),
    0x004CD100: (
        "rf_particle_allocate_and_initialize",
        "Acquires one live particle from the selected fixed pool and copies emitter position, velocity, physics, color, material, orientation, and ownership fields.",
    ),
    0x004CD520: (
        "rf_particle_emitter_spawn_particle",
        "Builds one randomized emitter particle, selects parent velocity when accel_with_parent or the flame-owner rule applies, and rearms the spawn delay.",
    ),
    0x004CD960: (
        "rf_particle_emitter_choose_alternate_duration",
        "Samples the current on or off base time plus or minus its variance and clamps the selected duration to at least 0.1 seconds.",
    ),
    0x004CDAA0: (
        "rf_particle_emitter_initialize",
        "Copies a 132-byte definition into runtime state, handles authored initial emission, sets the runtime enabled state, and initializes alternate timing.",
    ),
    0x004CDE00: (
        "rf_particle_emitter_detach_live_particles",
        "Unlinks every live particle owned by an emitter, clears its emitter owner, and moves it to the global live-particle list so it can finish naturally.",
    ),
    0x004CDEE0: (
        "rf_particle_emitter_set_world_frame",
        "Updates an emitter's world position and direction while resolving the spatial owner crossed by the position change.",
    ),
    0x004CDF40: (
        "rf_particle_emitter_process",
        "Advances alternate timing by frame delta, toggles once when due, emits exactly once when enabled and admitted, and refreshes parent spatial ownership unless detached.",
    ),
    0x004CE380: (
        "rf_particle_emitter_definition_parse",
        "Parses the complete 132-byte emitter definition, including alternate times, parent flags, collision response nibbles, VBM metadata, and particle behavior bits.",
    ),
    0x004CEC90: (
        "rf_particle_emitter_create",
        "Acquires and links one emitter from the fixed runtime pool, initializes it, computes conservative vertical extent, and increments the active count.",
    ),
    0x004CEDE0: (
        "rf_particle_emitter_destroy",
        "Detaches live particles before unlinking the emitter, returning the emitter record to its free list, and decrementing the active count.",
    ),
}

INSTRUCTIONS = {
    0x004CB3F7: "Particle flag 0x10 alone selects contact tracing; particles without collide use direct velocity integration.",
    0x004CB4BA: "Particle flag 0x40 admits authored acceleration after the current frame's movement is resolved.",
    0x004CB546: "Randomize a particle direction inside the authored minimum-dot cone rather than linearly blending vectors.",
    0x004CB57A: "Particle flag 0x8 applies authored gravity after movement and optional acceleration.",
    0x004CB5BA: "Particle flag 0x4 admits start-to-destination color interpolation.",
    0x004CB605: "Square normalized particle age before interpolating every color channel.",
    0x004CBFBF: "Decode the four-bit bounciness coefficient used by the contact response.",
    0x004CC046: "Admit tangential stick damping only when the encoded stickiness nibble is nonzero.",
    0x004CC051: "Decode squared stickiness before subtracting the scaled tangential component.",
    0x004CC086: "Particle flag 0x80 admits collision fragmentation for particles with sufficient radius and contact speed.",
    0x004CC1DF: "Particle flag 0x800 expires the particle at contact after any admitted explode handling.",
    0x004CC22C: "Extract bounciness from particle flag bits 16..19 before division by 16.0.",
    0x004CC25C: "Extract stickiness from particle flag bits 20..23 before division by 16.0 and squaring.",
    0x004CC4ED: "Bound recursive room-boundary traversal to five particle trace calls.",
    0x004CD6D2: "Emitter flag 0x80 is accel_with_parent and selects the resolved parent's velocity.",
    0x004CD6DC: "Use parent velocity as the spawned particle's base velocity when accel_with_parent is authored.",
    0x004CD96C: "Select on-time fields while runtime enabled byte +0x140 is true, otherwise select off-time fields.",
    0x004CDA09: "Clamp every sampled alternate-state duration below 0.1 seconds up to exactly 0.1.",
    0x004CDF60: "Emitter flag 0x20 admits alternate on/off state processing.",
    0x004CDF68: "Accumulate the global frame delta into alternate-state elapsed seconds at runtime +0x13C.",
    0x004CDF9B: "Reset elapsed time to zero on transition rather than preserving frame overshoot.",
    0x004CDFA3: "Toggle runtime enabled byte +0x140 exactly once when the sampled duration is reached.",
    0x004CDFDA: "Emitter flag 0x4 is continuous and bypasses the spawn deadline while still producing one particle per process call.",
    0x004CE01B: "Emitter flag 0x40 suppresses automatic parent spatial-owner refresh during processing.",
    0x004CEDE6: "Detach live particles before the emitter record itself is returned to the free list.",
}


def append_comment(existing, summary):
    tagged = "%s %s" % (MARKER, summary)
    existing = existing or ""
    if tagged in existing:
        return existing, False
    return existing + ("\n" if existing else "") + tagged, True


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
        comment, changed = append_comment(ida_funcs.get_func_cmt(function, True), summary)
        if changed and not ida_funcs.set_func_cmt(function, comment, True):
            raise RuntimeError("Failed to comment function at %s" % hex_ea(ea))
        function_results.append({"address": hex_ea(ea), "name": ida_funcs.get_func_name(ea)})

    instruction_results = []
    for ea, summary in sorted(INSTRUCTIONS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing expected instruction at %s" % hex_ea(ea))
        comment, changed = append_comment(ida_bytes.get_cmt(ea, True), summary)
        if changed and not ida_bytes.set_cmt(ea, comment, True):
            raise RuntimeError("Failed to comment instruction at %s" % hex_ea(ea))
        instruction_results.append({"address": hex_ea(ea), "disassembly": idc.generate_disasm_line(ea, 0) or ""})

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")
    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "database_saved": True,
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print("UNREALRED_VFX_PARTICLE_ANNOTATIONS functions=%d instructions=%d" % (
        len(function_results), len(instruction_results)))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
