"""Persist hash-locked RF auto-trigger ownership and player-Use evidence."""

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
MARKER = "UNREALRED VERIFIED [auto-trigger-use-ownership]"

FUNCTIONS = {
    0x00434010: (
        "rf_entity_is_nonplayer_sentient_or_runtime_enabled",
        "Rejects null/player-associated entities, then accepts runtime owner flag 0x10000 or exact authored EntityInfo flag 0x10 ('sentient'). Auto-trigger linked-entity admission consumes this predicate without broadening its meaning.",
    ),
    0x0040DA80: (
        "rf_player_entity_mutual_use_target_test",
        "Accepts a linked entity only when its dedicated admission passes, center distance is at most both collision radii plus 2.5 RF units, and player/target forward vectors each face the other with dot threshold 0.3.",
    ),
    0x0040DB70: (
        "rf_entity_auto_trigger_use_candidate",
        "Accepts only a nonplayer sentient/runtime-enabled entity that is alive and whose opaque runtime state at +0x1F8 is exactly 1 or 2; no semantic label is inferred for those state values.",
    ),
    0x0047C6C0: (
        "rf_rfl_level_load",
        "Loads and resolves RFL records. Its post-load auto-trigger branch replaces saved link IDs with live entity UIDs and writes the owning trigger UID to entity +0x838; it does not activate the trigger at level startup.",
    ),
    0x004BFBE0: (
        "rf_trigger_collision_pair_filter",
        "Rejects every flag-0x04 auto trigger before evaluating collision-source policy, proving auto triggers do not participate in trigger collision pairs.",
    ),
    0x004DAE00: (
        "rf_player_use_interaction_dispatch",
        "Player Use runs the ordinary non-auto trigger scan first and then the dedicated auto-trigger linked-entity scan in both primary and fallback routes.",
    ),
    0x00504B30: (
        "rf_trigger_test_entity_activation",
        "The common test can bypass shape containment for an auto trigger, but ordinary entity scans and collision pairs exclude auto triggers; the dedicated Use path applies linked-entity targeting before commit.",
    ),
    0x005051D0: (
        "rf_trigger_scan_entity",
        "Scans ordinary triggers for overlap or explicit Use and skips every flag-0x04 auto trigger before calling the common shape/inside-time test.",
    ),
    0x00505720: (
        "rf_trigger_scan_auto_linked_entities_for_player_use",
        "Standalone/server-only player-Use scan. It checks auto flag and shared eligibility in mode 1, resolves each link only as an entity, applies mutual Use targeting, commits the first match with the player entity UID, and returns.",
    ),
    0x005059A0: (
        "rf_trigger_activation_eligible",
        "Shared trigger eligibility gate used by the dedicated auto scan with activation mode 1; cooldown, exhaustion, disabled/reverse, key/use-clutter, and other authored policy remain common.",
    ),
    0x00505CC0: (
        "rf_trigger_is_auto",
        "Tests runtime trigger flag 0x04. This serialized flag, not the trigger class string, selects dedicated auto-trigger ownership.",
    ),
}

INSTRUCTIONS = {
    0x0040DA8A: "Require the linked entity to pass dedicated alive/sentient/state admission before range or facing tests.",
    0x0040DAC5: "Add the exact 2.5 RF-unit allowance to player radius plus linked-entity radius.",
    0x0040DB11: "Require the normalized player-to-target direction to meet the player's forward dot threshold 0.3.",
    0x0040DB50: "Require the opposite direction to meet the linked entity's forward dot threshold 0.3, producing mutual facing.",
    0x0040DB81: "Require the exact nonplayer sentient/runtime-enabled entity predicate.",
    0x0040DB98: "Reject a dead linked entity.",
    0x0040DBAF: "Admit opaque linked-entity runtime state +0x1F8 value 1.",
    0x0040DBBB: "Admit opaque linked-entity runtime state +0x1F8 value 2; no broader state semantics are inferred.",
    0x0047D5E8: "Test auto ownership only after a saved link record has resolved during post-load fixup.",
    0x0047D602: "Resolve the fixed-up linked UID strictly through the entity resolver.",
    0x0047D628: "Write the auto trigger UID into linked entity +0x838 as an ownership back-reference; this is not startup activation.",
    0x004BFBE8: "Reject an auto trigger before any collision-pair source classification.",
    0x004DB069: "Player Use tries the ordinary non-auto trigger scan first.",
    0x004DB083: "The primary player Use route tries the dedicated auto-trigger linked-entity scan only after ordinary scan failure.",
    0x004DB5BE: "The fallback player Use route also tries the ordinary non-auto scan first with mode 1.",
    0x004DB5D1: "The fallback player Use route then tries the same dedicated auto-trigger scan.",
    0x00504C0C: "The common trigger test identifies auto ownership before shape selection.",
    0x00504C1C: "An auto record bypasses sphere/box containment here; collision and ordinary scans exclude it before this branch.",
    0x005051FD: "The ordinary entity scan tests flag 0x04 and skips auto triggers.",
    0x00505726: "Begin by rejecting multiplayer clients; standalone and server authority may run the auto Use scan.",
    0x0050576C: "Require serialized runtime auto flag 0x04; class text is not consulted.",
    0x0050577D: "Force shared trigger eligibility mode 1, the explicit player Use mode.",
    0x005057D2: "Resolve each auto-trigger link only as an entity, not clutter/event/general object fallback.",
    0x005057EB: "Apply live linked-entity range and mutual-facing Use targeting.",
    0x0050580A: "Commit the first matching auto trigger with the activating player's entity UID and return success.",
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
            "auto_runtime_flag": "0x04",
            "serialized_flag_is_authoritative": True,
            "collision_pair_excluded": True,
            "ordinary_entity_scan_excluded": True,
            "player_use_mode": 1,
            "multiplayer_client_rejected": True,
            "linked_resolution_type": "entity_only",
            "range_padding_rf_units": 2.5,
            "mutual_facing_dot_threshold": 0.3,
            "post_load_behavior": "entity_trigger_uid_back_reference_only",
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_AUTO_TRIGGER_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
