"""Persist RF common-object penetration-radius evidence into RF.i64."""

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
MARKER = "UNREALRED VERIFIED [weapon-penetration-radius]"

FUNCTIONS = {
    0x0042CB80: (
        "rf_entity_create_runtime",
        "Builds an entity object setup with EntityInfo+0x68 as physical mass while leaving setup+0x84 collision radius for the common VMesh/physics derivation path.",
    ),
    0x004B7E00: (
        "rf_object_create",
        "Allocates the common object and initializes its embedded physics state at object+0x88 from the 152-byte setup; collision radius ultimately resides at common object+0x180.",
    ),
    0x004D7580: (
        "rf_physics_state_initialize_from_setup",
        "Keeps setup+0x14 physical mass distinct from setup+0x84 collision radius, deriving missing values from geometry or collision spheres before the runtime copy.",
    ),
    0x004D7A00: (
        "rf_physics_state_copy_setup",
        "Copies setup+0x14 to physics-state mass +0x10 and setup+0x84 to physics-state collision radius +0xF8; object state begins at +0x88, making the latter common object+0x180.",
    ),
    0x0050DDA0: (
        "rf_projectile_auto_acquire_target",
        "Filters live entities by common-object collision radius +0x180, including the decoded 0.5-unit minimum, proving this field is geometric radius rather than physical mass.",
    ),
    0x0050EBB0: (
        "rf_projectile_create_runtime",
        "Copies WeaponInfo+0xBC physical mass to setup+0x14 and WeaponInfo+0xAC collision radius to setup+0x84 before common-object creation.",
    ),
    0x00511D90: (
        "rf_projectile_apply_common_object_penetration",
        "Scales piercing damage, subtracts 0.2 times target common-object collision radius +0x180, and on positive power advances from contact by that same radius along normalized travel.",
    ),
}

INSTRUCTIONS = {
    0x0042CE97: "Read EntityInfo+0x68 as setup physical mass; this is not common-object collision radius.",
    0x004D77A4: "Initialize the geometry-derived setup collision radius at +0x84 to zero.",
    0x004D791F: "Retain the largest geometry sample extent as setup collision radius +0x84.",
    0x004D794C: "Store the square-rooted geometry extent as setup collision radius +0x84.",
    0x004D7B53: "Read collision radius from object setup +0x84.",
    0x004D7B59: "Write collision radius to embedded physics state +0xF8, equivalent to common object +0x180.",
    0x0050DE83: "Read entity common-object collision radius +0x180 for automatic-target eligibility and ranking.",
    0x0050ECEF: "Read WeaponInfo+0xBC physical mass for projectile setup +0x14.",
    0x0050ED01: "Read WeaponInfo+0xAC collision radius for projectile setup +0x84.",
    0x00511DF0: "Charge piercing power by 0.2 times target common-object collision radius +0x180.",
    0x00511E3A: "Advance a surviving piercing projectile by target collision radius +0x180 from the contact point.",
}


def append_comment(existing, addition):
    tagged = "%s %s" % (MARKER, addition)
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
        comment, changed = append_comment(
            ida_funcs.get_func_cmt(function, True), summary)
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

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")
    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "database_saved": True,
        "verified_invariants": {
            "common_object_collision_radius_offset": "0x180",
            "embedded_physics_state_offset": "0x88",
            "physics_state_collision_radius_offset": "0xF8",
            "setup_collision_radius_offset": "0x84",
            "setup_mass_offset": "0x14",
            "penetration_power_radius_factor": 0.2,
            "surviving_projectile_advance": "target collision radius",
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_PENETRATION_RADIUS_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
