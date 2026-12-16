"""Persist hash-locked RF world-target HUD and RFL marker evidence."""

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
MARKER = "UNREALRED VERIFIED [hud-world-targets]"

FUNCTIONS = {
    0x00414680: (
        "rf_level_build_clutter_hud_registries",
        "Walks clutter in intrusive-list order. Class flag 0x40 searches runtime triggers in order and registers the first trigger link as a world HUD target; class flag 0x100 fills a separate capped clutter list.",
    ),
    0x00437B40: (
        "rf_entity_is_carrying_body",
        "Returns true only when the entity exists and its carried-body identifier at +0x75C is not -1; the player-status HUD uses this for body_indicator.tga and BODY text.",
    ),
    0x0044C310: (
        "rf_hud_world_target_registry_reset",
        "Clears the fixed world-target registry count without touching unrelated RFL target-marker objects.",
    ),
    0x0044C320: (
        "rf_hud_world_target_brackets_render",
        "Renders switch-clutter target brackets after player status and before countdown. It applies trigger range, behind-camera, staggered occlusion, projection, exact pulse/segment constants, and green/red eligibility state.",
    ),
    0x0044CA20: (
        "rf_hud_world_target_registry_add",
        "Appends object UID, owning trigger UID, reset red deadline, and clear occlusion byte to one 16-byte record while the fixed count is below 32.",
    ),
    0x0044CA90: (
        "rf_hud_world_target_registry_remove",
        "Removes the first matching object UID by compacting every remaining 16-byte target record in stable order.",
    ),
    0x0044CB80: (
        "rf_hud_world_target_arm_red_deadline",
        "Finds a target by object UID and arms its embedded red-bracket deadline from a caller-provided millisecond duration.",
    ),
    0x0044DAC0: (
        "rf_hud_player_status_render",
        "Renders attached-vehicle health art before the shared damage indicators, or on-foot health/suit; the independent carried-body branch follows on-foot damage and draws body_indicator.tga plus BODY.",
    ),
    0x0047C2B0: (
        "rf_rfl_target_markers_section_load",
        "Loads RFL section 0x00000F00: count, then UID, class string, position, 3x3 orientation, script string, and one version-gated tail byte. Each record creates common world-object type 0x1B; this is not the HUD switch-target registry.",
    ),
    0x004F7780: (
        "rf_world_object_create_base_record",
        "Creates a common world-object record from position and caller type. Mission events pass type 6; RFL target markers pass type 0x1B, correcting the former mission-event-only label.",
    ),
    0x005041A0: (
        "rf_trigger_sphere_contains_entity",
        "Tests whether an entity lies inside a type-0 spherical trigger; the HUD requires this before rendering a target owned by that trigger.",
    ),
    0x005054C0: (
        "rf_trigger_runtime_activate",
        "Applies trigger-linked object activation and reset accounting. Reusable switch targets arm the HUD red deadline; exhausted targets are removed from the registry.",
    ),
    0x005059A0: (
        "rf_trigger_activation_eligible",
        "Evaluates whether a trigger may activate for an entity and activation mode; the HUD turns a bracket red when this test fails.",
    ),
    0x00505C80: (
        "rf_trigger_find_by_uid",
        "Scans the runtime trigger list and returns the trigger whose common-object UID matches the requested identifier.",
    ),
    0x00505ED0: (
        "rf_trigger_volume_contains_entity",
        "Tests an entity against a type-1 oriented trigger volume; the HUD uses this as the box-trigger target range gate.",
    ),
}

INSTRUCTIONS = {
    0x004146B6: "Read clutter class flags and require exact switch bit 0x40 before searching trigger links.",
    0x004146CC: "Start the first-trigger search at the runtime trigger-list head.",
    0x00414727: "Compare one trigger link UID against the current clutter object's UID.",
    0x0041473E: "Register the switch clutter UID with the first owning trigger UID, then stop searching triggers for that clutter.",
    0x0044C356: "Reduce the shared frame seed modulo three for staggered occlusion ownership.",
    0x0044C37B: "Iterate the fixed world-target record count.",
    0x0044C3BB: "Reject a target whose resolved object definition visible byte at +0x161 is clear.",
    0x0044C409: "Reject a target whose normalized player-to-target direction is behind the view direction.",
    0x0044C474: "Use the type-0 spherical trigger containment gate.",
    0x0044C489: "Use the type-1 oriented-volume containment gate.",
    0x0044C4A7: "Refresh occlusion only when registry_index modulo three matches this frame's phase.",
    0x0044C4DB: "Trace from the player/view position to the target center for cached occlusion.",
    0x0044C4E9: "Store the refreshed occlusion result in record byte +0x0C.",
    0x0044C52D: "Scale target object radius by exact factor 0.6 before offset projection.",
    0x0044C697: "When only the opposite offset projects, reflect it through the projected center using exact factor 2.0.",
    0x0044C6BB: "Multiply global time by exact angular frequency 7.0 before the sine pulse.",
    0x0044C6DF: "Multiply the sine result by exact bracket expansion amplitude 3.0 pixels.",
    0x0044C72C: "Create the default exact target color RGBA(32,192,32,255).",
    0x0044C754: "Test the per-target red deadline before trigger eligibility.",
    0x0044C78B: "Create the exact red target color RGBA(192,32,32,128) while the deadline remains active.",
    0x0044C7CD: "Re-evaluate trigger activation eligibility; failure also selects the red bracket.",
    0x0044C819: "Each corner segment spans exact fraction 0.2 of its bracket edge.",
    0x0044CA06: "Finish the eighth short line segment of the four-corner target bracket.",
    0x0044CA23: "Reject registry additions once the exact 32-record capacity is reached.",
    0x0044CA32: "Use a 16-byte stride for each world-target record.",
    0x0044CBBC: "Address the embedded red deadline at record offset +0x08.",
    0x0047C2F4: "Read the target-marker record count from the bounded RFL section stream.",
    0x0047C330: "Read the record UID before class, transform, script, and tail fields.",
    0x0047C34F: "Read the target-marker position through the shared RFL vector conversion path.",
    0x0047C362: "Read the target-marker 3x3 orientation matrix.",
    0x0047C372: "Read the target-marker script string after its transform.",
    0x0047C37E: "Read the final version-gated target-marker tail byte with default true.",
    0x0047C383: "Create common world-object type 0x1B for the decoded RFL target marker.",
}

DATA = {
    0x006616F8: (
        "rf_hud_world_target_pulse_amplitude",
        "Exact world-target bracket sine expansion amplitude: 3.0 pixels.",
    ),
    0x006616FC: (
        "rf_hud_world_target_pulse_frequency",
        "Exact world-target bracket sine angular frequency: 7.0 radians per second.",
    ),
    0x006EEF88: (
        "rf_hud_world_target_count",
        "Current fixed target-registry count; additions are capped at 32.",
    ),
    0x006EEF90: (
        "rf_hud_world_target_object_uids",
        "Object UID field at record +0x00 in the 32-record, 16-byte-stride target registry.",
    ),
    0x006EEF94: (
        "rf_hud_world_target_trigger_uids",
        "Owning trigger UID field at target record +0x04.",
    ),
    0x006EEF98: (
        "rf_hud_world_target_red_deadlines",
        "Embedded millisecond red-state deadline at target record +0x08.",
    ),
    0x006EEF9C: (
        "rf_hud_world_target_occlusion_bytes",
        "Cached occlusion byte at target record +0x0C, refreshed once per three registry phases.",
    ),
    0x0090B79C: (
        "rf_trigger_runtime_list_head",
        "Head pointer of the runtime trigger intrusive list; this is not an RFL target-marker list.",
    ),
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
        function_results.append({
            "address": hex_ea(ea),
            "name": ida_funcs.get_func_name(ea),
            "comment": ida_funcs.get_func_cmt(function, True) or "",
        })

    instruction_results = []
    for ea, summary in sorted(INSTRUCTIONS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing expected instruction at %s" % hex_ea(ea))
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
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "database_saved": True,
        "verified_invariants": {
            "registry_capacity": 32,
            "record_stride_bytes": 16,
            "occlusion_phase_count": 3,
            "radius_scale": 0.6,
            "opposite_projection_factor": 2.0,
            "corner_segment_fraction": 0.2,
            "pulse_amplitude_pixels": 3.0,
            "pulse_angular_frequency": 7.0,
            "eligible_rgba": [32, 192, 32, 255],
            "blocked_rgba": [192, 32, 32, 128],
            "rfl_target_section": "0x00000F00",
            "rfl_target_object_type": "0x1B",
            "rfl_target_is_hud_registry": False,
        },
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_HUD_WORLD_TARGET_ANNOTATIONS functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
