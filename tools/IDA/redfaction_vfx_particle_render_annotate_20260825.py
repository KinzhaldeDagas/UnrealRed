"""Persist hash-locked RF particle render and VBM evidence into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [vfx-particle-render]"

GLOBALS = {
    0x0187CC80: "rf_particle_standard_billboard_render_state",
    0x0187CC84: "rf_particle_glow_billboard_render_state",
}

FUNCTIONS = {
    0x004CA8D0: (
        "rf_particle_render_billboard",
        "Selects one particle bitmap frame from age and VBM metadata, chooses standard or additive glow state, optionally disables depth testing, and draws a normal or velocity-stretched billboard.",
    ),
    0x004CD010: (
        "rf_particle_submit_global_lists_for_room",
        "Submits matching particles from the primary and detached global live lists to the room renderer.",
    ),
    0x004CEBB0: (
        "rf_particle_emitter_render_live_particles",
        "Walks one emitter's owned live-particle list and renders every particle through the shared billboard path.",
    ),
    0x004CEC00: (
        "rf_particle_submit_emitters_for_room",
        "Walks live emitters in one room and submits each emitter bounds record with the owned-particle render callback.",
    ),
    0x00574AA0: (
        "rf_bitmap_animation_metadata_query",
        "Returns a bitmap sequence frame count and optionally derives total animation seconds from frame_count divided by the authored frames-per-second rate.",
    ),
    0x005763A0: (
        "rf_bitmap_vbm_sequence_load",
        "Loads a bitmap or VBM sequence, writes the frame count and rounded authored frames per second, and returns the first drawable frame handle.",
    ),
}

INSTRUCTIONS = {
    0x004CA8F7: "Read the signed 16-bit VBM frame count copied into live particle offset +0x4C.",
    0x004CA90F: "Particle flag 0x100 selects RF's looping VBM frame arithmetic.",
    0x004CA934: "Loop playback multiplies fractional particle age by the retail 15.0 frame clock before dividing by frame count.",
    0x004CA947: "RF rounds the selected frame by adding 0.5 before floor conversion.",
    0x004CA976: "Secondary particle flag 0x4 selects hold-last-frame playback.",
    0x004CA981: "Hold-last playback scales particle life by age_pct_to_finish_vbm before selecting and clamping a frame.",
    0x004CA9D8: "Ordinary playback selects a VBM frame from particle age divided by particle life.",
    0x004CAA1C: "Clamp every selected frame to the inclusive range zero through frame_count minus one.",
    0x004CAA36: "Particle flag 0x2 selects the separately initialized additive glow render state.",
    0x004CAA43: "Particles without glow use the standard source-alpha billboard render state.",
    0x004CAA57: "Particle flag 0x2000 is no_z_check and removes the packed depth-test selector.",
    0x004CAA8B: "Particle flag 0x4000 selects the velocity-stretched billboard helper.",
    0x005763CC: "A runtime bitmap record type of one identifies a multi-frame sequence.",
    0x005763D6: "Write the sequence frame count from runtime bitmap byte +0x43.",
    0x00576415: "Recover authored VBM frames per second by multiplying the runtime rate field by 1000 before rounding.",
    0x0062DF94: "Initialize the standard particle state with source-alpha blending and depth test enabled without depth writes.",
    0x0062DFB4: "Initialize the glow particle state with additive source-alpha blending and depth test enabled without depth writes.",
}


def append_comment(existing, summary):
    tagged = "%s %s" % (MARKER, summary)
    existing = existing or ""
    retained_lines = [
        line for line in existing.splitlines()
        if not line.startswith(MARKER)
    ]
    updated = "\n".join(retained_lines + [tagged])
    return updated, updated != existing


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

    global_results = []
    for ea, desired_name in sorted(GLOBALS.items()):
        if not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name global at %s" % hex_ea(ea))
        global_results.append({"address": hex_ea(ea), "name": idc.get_name(ea)})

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
        "globals": global_results,
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print("UNREALRED_VFX_PARTICLE_RENDER_ANNOTATIONS globals=%d functions=%d instructions=%d" % (
        len(global_results), len(function_results), len(instruction_results)))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
