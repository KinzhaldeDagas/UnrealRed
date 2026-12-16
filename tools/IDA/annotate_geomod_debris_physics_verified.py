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
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

FUNCTIONS = {
    0x0040D4C0: (
        "rf_vector_divide",
        "Divides each component of a three-float vector by a scalar and writes the result to the supplied destination.",
    ),
    0x00418270: (
        "rf_physical_debris_list_init",
        "Initializes the shared physical-debris sentinel list used by extracted GeoMod solids and authored mesh debris.",
    ),
    0x004182C0: (
        "rf_physical_debris_expiry_health_update",
        "Marks physical debris for deferred deletion when its optional timer expires or health reaches zero.",
    ),
    0x00418350: (
        "rf_physical_debris_contact_response",
        "Type-3 contact callback: emits the transient material impact effect when present and otherwise returns response code 2 for rigid-body impulse resolution.",
    ),
    0x00418390: (
        "rf_physical_debris_contact_effect",
        "Selects a size-banded material effect and emits it at the physical-debris contact point.",
    ),
    0x00418470: (
        "rf_geomod_debris_update",
        "Updates enabled physical GeoMod debris, deletes pieces below the world floor, and dispatches configured first-contact bounce events or material audio.",
    ),
    0x00418AB0: (
        "rf_geomod_debris_object_create",
        "Creates a type-3 rigid body backed directly by the extracted solid, derives radius and health, registers flag-0x10 dynamic collision, and links the physical-debris list.",
    ),
    0x004190E0: (
        "rf_geomod_debris_object_destroy",
        "Destroys physical GeoMod debris; ownership bit 0x40000000 frees the extracted solid.",
    ),
    0x00419470: (
        "rf_geomod_debris_bounce_event_resolve",
        "Resolves either a shared bounce event or one of ten indexed event entries and its associated count.",
    ),
    0x004194F0: (
        "rf_physics_state_is_enabled",
        "Returns whether physics-state flag bit 0x80000000 is set at state offset 0x120; callers pass object +0x88.",
    ),
    0x00419580: (
        "rf_geomod_debris_spawn_config_init",
        "Initializes the 100-byte physical-debris spawn configuration and its position, orientation, motion, timer, material, flags, and event fields.",
    ),
    0x0041F060: (
        "rf_physics_state_deactivate",
        "Clears enabled bit 0x80000000, sets settled bits 0x18000000, and zeros linear velocity plus both angular-motion vectors.",
    ),
    0x0041C860: (
        "rf_vector_subtract_in_place",
        "Subtracts the supplied three-float vector from the receiver in place.",
    ),
    0x00483DB0: (
        "rf_geomod_debris_spawn",
        "Spawns zero-velocity, indefinite-lifetime type-3 debris with config flags 0x40000018; radius above 3 selects the large-debris bounce event.",
    ),
    0x00486950: (
        "rf_material_restitution_get",
        "Returns record elasticity/restitution for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x00486980: (
        "rf_material_friction_get",
        "Returns record friction for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x004869B0: (
        "rf_material_density_get",
        "Returns record density for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x004B4420: (
        "rf_physics_work_batch_append",
        "Appends one object pointer to a fixed-capacity 1024-entry physics work batch and returns -1 only when the batch is full.",
    ),
    0x004B7710: (
        "rf_object_environment_interaction_apply",
        "Examines the object's containing room or volume and applies configured environmental impulses, damage, and interaction effects before physics batching.",
    ),
    0x004B7BA0: (
        "rf_object_liquid_state_update",
        "Sets object flag 0x80000 only while the object's current position lies inside its containing liquid room; otherwise clears that flag.",
    ),
    0x004B7E00: (
        "rf_object_create",
        "Allocates a runtime object by type, copies common transform/material fields, initializes embedded physics state from the 152-byte setup, and links room ownership.",
    ),
    0x004B82E0: (
        "rf_object_allocate_by_type",
        "Allocates one runtime object from the type-specific heap or pool; type 3 uses the physical-debris pool only while its in-use count is below 50.",
    ),
    0x004B8C20: (
        "rf_physics_work_batch_execute",
        "Integrates the physics work batch, gathers world and pair contacts, solves responses, and repeats residual-time bodies for an initial pass plus at most ten retries.",
    ),
    0x004B8FB0: (
        "rf_object_physics_frame_update",
        "Runs type-specific movement, resets per-frame physics state, batches eligible objects, executes rigid-body physics, then updates per-type effects and attachment state.",
    ),
    0x004B9420: (
        "rf_object_move_one_type_dispatch",
        "Dispatches pre-physics movement by object type; type 3 runs debris lifetime/health handling followed by environmental interaction.",
    ),
    0x004B9590: (
        "rf_object_type_lists_update",
        "Updates per-type object lists after physics, including physical-debris bounce/contact effects and inactive-state handling.",
    ),
    0x004B9880: (
        "rf_object_physics_should_simulate",
        "Returns whether an enabled object should enter the current physics work batch after ownership, attachment, room, distance, and special-state gates.",
    ),
    0x004BC5B0: (
        "rf_object_contact_response_dispatch",
        "Dispatches collision-contact response by runtime object type; type 3 calls the physical-debris response callback.",
    ),
    0x004BDE40: (
        "rf_physical_debris_pool_allocate",
        "Allocates a 0x2B4-byte type-3 object from the fixed free list or optional heap spill and updates pool usage/high-water counters.",
    ),
    0x004BFDF0: (
        "rf_physics_pair_contacts_solve",
        "Walks generated object-pair contacts, removes invalid entries, and selects character, attached, type-3 solid, or generic rigid-body response.",
    ),
    0x004D2F10: (
        "rf_physical_debris_pair_contact_detect",
        "Sweeps one body's collision samples against a type-3 object's backing solid and writes reciprocal earliest-contact records when appropriate.",
    ),
    0x004D36F0: (
        "rf_physics_world_contacts_sweep",
        "Continuously sweeps body samples against dynamic solids and world faces, retaining up to 16 earliest-time contact candidates and publishing the aggregate contact.",
    ),
    0x004D52B0: (
        "rf_physics_body_commit_full_step",
        "Commits predicted position and orientation when the complete residual timestep is collision-free, then rebuilds bounds.",
    ),
    0x004D5390: (
        "rf_physics_body_resolve_world_contact",
        "Applies normal restitution and tangential friction impulses; ordinary impacts decay restitution by 0.8 and deactivate sufficiently settled bodies.",
    ),
    0x004D7580: (
        "rf_physics_state_initialize_from_setup",
        "Derives missing rigid-body mass, inertia, and collision radius from the 152-byte setup before copying it into embedded runtime physics state.",
    ),
    0x004D7A00: (
        "rf_physics_state_copy_setup",
        "Copies material coefficients, mass/inertia, transforms, motion, collision samples, and flags from object setup into runtime physics state.",
    ),
    0x004D7C90: (
        "rf_physics_state_frame_reset",
        "Loads the runtime frame delta, resets collision fraction/contact state, rolls current-contact bit 0x10000000 into previous-contact bit 0x08000000, and clears transient flags.",
    ),
    0x004D8640: (
        "rf_physics_body_integrate",
        "Predicts linear and angular motion for the residual timestep, applies enabled gravity and liquid-only velocity-dependent drag, caps angular speed at 15, and builds swept bounds.",
    ),
    0x004D9170: (
        "rf_physics_body_finalize_step",
        "Commits either the full predicted step or only the earliest collision-time fraction, dispatches contact response, and subtracts consumed residual time.",
    ),
    0x00526320: (
        "rf_dynamic_solid_collision_register",
        "Registers a moving solid with position and orientation pointers for dynamic collision sweeps.",
    ),
    0x005263D0: (
        "rf_dynamic_solid_collision_unregister",
        "Removes a moving solid from the dynamic collision registry.",
    ),
}

GLOBALS = {
    0x00662E18: "rf_physics_gravity_acceleration",
    0x00663EC8: "rf_frame_delta_seconds",
    0x006FFE98: "rf_material_physics_records",
    0x007C8538: "rf_physical_debris_object_pool",
    0x007D0C78: "rf_physical_debris_pool_in_use_count",
}

INSTRUCTION_COMMENTS = {
    0x00418B87: "Type-3 GeoMod debris starts with physics flags 0x8000003F: enabled plus gravity, drag, collision, and contact-processing bits 0 through 5.",
    0x00483E1D: "GeoMod's extracted-solid spawn path uses config flags 0x40000018; bit 0x10 registers the backing solid for dynamic collision.",
    0x004B838A: "Hard type-3 rigid-body allocation limit is 50 in-use pool objects. This limits physical debris actors, not GeoMod Boolean cuts or detached-shell discovery.",
    0x004B8ED4: "Retry index starts at zero for the initial solve, so this test permits at most ten additional residual-time passes after the first.",
    0x004D3BD9: "Dynamic-solid contact scratch retains no more than 16 earliest-time candidates for one body pass.",
    0x004D4078: "World-face contact scratch shares the same 16-candidate cap before aggregate contact publication.",
    0x004D558B: "Ordinary world impacts multiply the body's current restitution scalar by 0.8 before evaluating sleep thresholds.",
    0x004D55EC: "Deactivate when restitution is below 0.05, or when linear speed squared is below 0.25 and angular speed squared is below 0.5.",
    0x004D874E: "Quadratic linear drag requires object flag 0x80000, which rf_object_liquid_state_update sets only while the object is inside a liquid room.",
    0x004D87EE: "When physics-state flag bit 0 is set, subtract the mutable gravity acceleration from the first linear-acceleration evaluation.",
}


def hex_ea(ea):
    return "0x%08X" % ea


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    function_results = []
    for ea, (name, comment) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        named = bool(ida_name.set_name(ea, name, ida_name.SN_FORCE))
        commented = bool(function and ida_funcs.set_func_cmt(function, comment, True))
        function_results.append(
            {
                "address": hex_ea(ea),
                "name": name,
                "function_start": hex_ea(function.start_ea) if function else "",
                "named": named,
                "commented": commented,
                "code_refs": [hex_ea(ref) for ref in idautils.CodeRefsTo(ea, False)],
            }
        )

    global_results = []
    for ea, name in sorted(GLOBALS.items()):
        named = bool(
            ida_name.set_name(ea, name, ida_name.SN_FORCE | ida_name.SN_PUBLIC)
        )
        global_results.append(
            {
                "address": hex_ea(ea),
                "name": name,
                "named": named,
                "resolved": idc.get_name_ea_simple(name) == ea,
            }
        )

    instruction_results = []
    for ea, comment in sorted(INSTRUCTION_COMMENTS.items()):
        instruction_results.append(
            {
                "address": hex_ea(ea),
                "commented": bool(ida_bytes.set_cmt(ea, comment, True)),
                "comment": comment,
            }
        )

    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "functions": function_results,
        "globals": global_results,
        "instruction_comments": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    ida_loader.save_database()
    failed = sum(
        1
        for entry in function_results
        if not entry["function_start"] or not entry["named"] or not entry["commented"]
    )
    failed += sum(
        1 for entry in global_results if not entry["named"] or not entry["resolved"]
    )
    failed += sum(1 for entry in instruction_results if not entry["commented"])
    print(
        "UNREALRED_GEOMOD_DEBRIS_PHYSICS_ANNOTATE functions=%d globals=%d instructions=%d failed=%d"
        % (
            len(function_results),
            len(global_results),
            len(instruction_results),
            failed,
        )
    )
    if failed:
        raise RuntimeError("One or more debris-physics annotations failed.")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
