"""Persist hash-locked RF trigger lifecycle and HUD-target evidence."""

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
MARKER = "UNREALRED VERIFIED [hud-trigger-lifecycle]"

FUNCTIONS = {
    0x00482D10: (
        "rf_rfl_triggers_section_load",
        "Loads RFL section 0x00060000 trigger records, maps authored booleans into runtime flags, and passes the decoded trigger descriptor to rf_trigger_runtime_create.",
    ),
    0x004BE850: (
        "rf_trigger_collision_pair_update",
        "Rejects duplicate physical occupants and tests a newly overlapping entity through rf_trigger_test_entity_activation with activation mode 0.",
    ),
    0x004DAE00: (
        "rf_player_use_interaction_dispatch",
        "Owns player Use interaction dispatch. Its trigger routes call rf_trigger_scan_entity with activation mode 1, proving explicit Use is distinct from overlap mode 0.",
    ),
    0x00504350: (
        "rf_trigger_global_lifecycle_update",
        "Walks every runtime trigger, expires reset deadlines to reactivate linked clutter presentation, clears same-tick flag 0x40, and advances other delayed trigger state.",
    ),
    0x00504660: (
        "rf_trigger_runtime_create",
        "Constructs runtime trigger state, including cooldown, activation count and limit, inventory-key index, flags, reset and inside deadlines, and attached/use-clutter UIDs.",
    ),
    0x00504B30: (
        "rf_trigger_test_entity_activation",
        "Runs eligibility and sphere/box containment, implements InsideTime deadline behavior, then commits activation. Activation mode is supplied by overlap or explicit Use callers.",
    ),
    0x005050C0: (
        "rf_trigger_weapon_point_activation",
        "Tests a weapon impact point against weapon-enabled trigger shape, commits it with no activating entity, and reverse-disables that trigger after success.",
    ),
    0x005051D0: (
        "rf_trigger_scan_entity",
        "Scans all non-auto runtime triggers for one entity and forwards the caller's activation mode to rf_trigger_test_entity_activation.",
    ),
    0x005052B0: (
        "rf_trigger_commit_flag8_triggers",
        "Walks runtime triggers and commits enabled flag-0x08 triggers with no entity while the global trigger system is active.",
    ),
    0x00505320: (
        "rf_trigger_set_forward_enabled",
        "Clears runtime flag 0x10, allowing forward eligibility again.",
    ),
    0x00505340: (
        "rf_trigger_set_reverse_disabled",
        "Sets runtime flag 0x10, causing the eligibility gate to reject further forward activation.",
    ),
    0x00505360: (
        "rf_trigger_commit_activation",
        "Checks an optional inventory key, dispatches links before incrementing count, applies exact finite/infinite exhaustion, arms cooldown, stamps activation time, and sets same-tick flag 0x40.",
    ),
    0x005054C0: (
        "rf_trigger_runtime_activate",
        "Dispatches linked objects. Switch clutter arms ResetTime, removes the HUD target on final finite activation, or arms its red deadline for reusable activations.",
    ),
    0x005059A0: (
        "rf_trigger_activation_eligible",
        "Rejects reverse-disabled, same-tick, exhausted, flag-0x08, and cooling-down triggers before source policy. Flag 0x01 requires activation mode 1; +0x304 independently requires use-clutter existence.",
    ),
    0x00505CC0: (
        "rf_trigger_is_auto",
        "Returns whether runtime trigger flag 0x04 is set; entity scans skip these triggers.",
    ),
}

INSTRUCTIONS = {
    0x004830F5: "Map the first decoded trigger boolean to runtime flag 0x01: explicit activation mode 1 is required.",
    0x004831AA: "Create one runtime trigger from the fully decoded RFL descriptor.",
    0x004BE902: "Physical overlap supplies activation mode 0.",
    0x004DB063: "Player Use supplies activation mode 1 before scanning triggers.",
    0x004DB5B8: "The fallback player Use route also supplies activation mode 1.",
    0x005043B6: "Disarm an elapsed linked-clutter reset deadline before restoring presentation.",
    0x00504429: "Clear runtime flag 0x40 every global update; this is same-tick suppression, not the authored cooldown.",
    0x005047A2: "Initialize runtime cooldown deadline +0x298 in the armed-zero state.",
    0x005047B9: "Copy authored ButtonActiveTime milliseconds into runtime +0x29C.",
    0x005047C5: "Initialize current activation count +0x2A0 to zero.",
    0x005047DB: "Copy the authored uint16 reset-count conversion into exact runtime activation limit +0x2A4.",
    0x005047ED: "Initialize last activation timestamp +0x2A8 to -1.0.",
    0x005047FF: "Copy the independently resolved inventory-key index into runtime +0x2AC.",
    0x00504822: "Copy decoded trigger flags into runtime +0x2B0.",
    0x00504846: "Copy authored ResetTime seconds into runtime +0x2F0.",
    0x00504852: "Initialize the linked-clutter reset deadline at runtime +0x2F4.",
    0x0050489E: "Copy authored InsideTime seconds into runtime +0x2F8.",
    0x005048AA: "Initialize the inside-delay deadline at runtime +0x2FC.",
    0x005048C1: "Copy the attached object UID into runtime +0x300.",
    0x005048D3: "Copy the separate use-clutter UID into runtime +0x304.",
    0x00504BF8: "Run the common eligibility gate before containment, inside delay, or commit.",
    0x00504CE6: "Arm InsideTime once on entry; repeated tests wait for this deadline instead of restarting it.",
    0x00505066: "Commit a contained entity trigger after source, shape, and delay checks pass.",
    0x00505193: "Commit an accepted weapon-point activation with no activating entity.",
    0x00505219: "Entity scans forward the caller-provided overlap/use activation mode.",
    0x00505309: "Commit a flag-0x08 trigger without entity ownership.",
    0x0050532C: "Clear reverse-disable flag 0x10.",
    0x0050534C: "Set reverse-disable flag 0x10.",
    0x00505377: "Inventory enforcement is enabled only when runtime key index +0x2AC is not -1.",
    0x005053A1: "Read the activating player's inventory byte at key-index offset +0x50.",
    0x005053BE: "Dispatch linked objects before incrementing current activation count.",
    0x005053C9: "Increment current activation count +0x2A0 exactly once after dispatch.",
    0x005053FE: "Compare incremented count against the exact finite limit +0x2A4.",
    0x00505409: "Runtime limit -1 is the infinite sentinel and never exhausts.",
    0x00505424: "Deferred-delete an exhausted finite trigger unless flag 0x08 preserves it.",
    0x0050544B: "Arm the authored ButtonActiveTime cooldown deadline at runtime +0x298.",
    0x00505459: "Stamp the accepted activation time after count and cooldown state are committed.",
    0x005054A1: "Set same-tick suppression flag 0x40 after an accepted commit.",
    0x0050563C: "Switch-clutter dispatch reads authored ResetTime seconds from +0x2F0.",
    0x0050566D: "Arm the linked-clutter reset deadline when ResetTime is nonnegative.",
    0x00505675: "Project current count plus one because link dispatch precedes count increment.",
    0x0050568C: "Treat activation limit -1 as reusable for HUD target state.",
    0x0050569C: "Remove the switch HUD target when the projected activation reaches its finite limit.",
    0x005056B7: "Otherwise arm the switch HUD target's red deadline for exact ButtonActiveTime milliseconds.",
    0x005059AF: "Reject reverse-disabled flag 0x10.",
    0x005059C4: "Reject same-tick flag 0x40.",
    0x005059DC: "Reject when current activation count has reached the finite limit.",
    0x005059E7: "Activation limit -1 bypasses exhaustion.",
    0x00505A15: "Reject until the ButtonActiveTime cooldown deadline has elapsed.",
    0x00505B55: "Runtime flag 0x01 requires caller activation mode 1; this is explicit Use, not an inventory key.",
    0x00505BF9: "The use-clutter UID at +0x304 is a separate existence requirement.",
    0x00505CCC: "Runtime flag 0x04 identifies auto triggers.",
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

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")
    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "database_saved": True,
        "verified_invariants": {
            "rfl_trigger_section": "0x00060000",
            "explicit_use_flag": "0x01",
            "auto_flag": "0x04",
            "preserve_flag": "0x08",
            "reverse_disabled_flag": "0x10",
            "same_tick_flag": "0x40",
            "infinite_activation_limit": -1,
            "dispatch_precedes_count_increment": True,
            "inventory_key_is_distinct_from_explicit_use": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_HUD_TRIGGER_LIFECYCLE_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
