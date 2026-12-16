"""Persist hash-locked RF linked switch-clutter skin/reset evidence."""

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
MARKER = "UNREALRED VERIFIED [switch-clutter-reset]"

FUNCTIONS = {
    0x00414520: (
        "rf_clutter_class_registry_shutdown",
        "Destroys all 450 clutter class slots, including every ordered named-skin record and its positional texture-name array.",
    ),
    0x00415190: (
        "rf_clutter_runtime_create",
        "Creates runtime type-4 clutter, stores its 232-byte class definition at +0x294, and initializes active skin index +0x2BC to -1.",
    ),
    0x00415D20: (
        "rf_clutter_find_by_uid",
        "Resolves a common object UID and returns it only when runtime object type +0x24 is clutter type 4.",
    ),
    0x00415DF0: (
        "rf_clutter_apply_named_skin",
        "Finds a class skin name case-insensitively, applies its loaded skin handle to matching render instances, applies positional texture names to the live model, and returns the ordered skin index or -1.",
    ),
    0x00415EF0: (
        "rf_clutter_toggle_first_two_skins",
        "Requires at least two authored class skins, maps active index 0 to 1 and every nonzero index to 0, then applies that exact named skin.",
    ),
    0x004170B0: (
        "rf_clutter_skin_record_at_index",
        "Returns ordered 108-byte clutter skin record index from the class skin vector.",
    ),
    0x0041B9C0: (
        "rf_render_instances_set_skin_handle_for_uid",
        "Walks live render instances for one object UID and replaces their resolved skin handle and skin descriptor.",
    ),
    0x004829E0: (
        "rf_rfl_clutter_section_load",
        "Loads RFL clutter records, creates each type-4 object, applies an optional authored skin by name, and stores the returned skin index at object +0x2BC.",
    ),
    0x004BD0D0: (
        "rf_model_apply_skin_texture_names",
        "Loads each ordered skin texture name and replaces the corresponding live model material texture slot up to the model material count.",
    ),
    0x00504350: (
        "rf_trigger_global_lifecycle_update",
        "When linked-clutter reset deadline +0x2F4 elapses, disarms it and toggles every linked clutter UID through rf_clutter_toggle_first_two_skins.",
    ),
    0x005054C0: (
        "rf_trigger_runtime_activate",
        "Dispatches links in authored order; every clutter link toggles its first two skins and a nonnegative ResetTime arms the shared linked-clutter reset deadline.",
    ),
}

INSTRUCTIONS = {
    0x0041560E: "Initialize runtime clutter active skin index +0x2BC to -1 before optional RFL skin application.",
    0x00415E15: "Bound named-skin lookup by the exact ordered class skin count.",
    0x00415E3C: "Match the requested skin name case-insensitively.",
    0x00415E8A: "Apply the preloaded skin handle for the matched ordered skin record.",
    0x00415ED5: "Apply the matched skin's positional texture names to the live model material slots.",
    0x00415F1F: "A linked clutter toggle is a no-op unless the class owns at least two skins.",
    0x00415F29: "Read active skin index +0x2BC; zero selects slot one and every nonzero value selects slot zero.",
    0x00415F35: "Store active skin slot one when the previous slot was zero.",
    0x00415F44: "Store active skin slot zero when the previous slot was nonzero, including -1 and slots above one.",
    0x00415F67: "Select the exact ordered class skin record using the newly stored active index.",
    0x00415F78: "Apply the selected record through the common named-skin path.",
    0x00482CA8: "Apply an optional RFL clutter skin name after object creation.",
    0x00504416: "Reset expiry toggles each linked clutter UID through the same routine used by activation.",
    0x00505613: "Trigger activation toggles linked clutter immediately.",
    0x0050566D: "A nonnegative authored ResetTime arms the shared linked-clutter reset deadline, including zero seconds.",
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
            ida_funcs.get_func_cmt(function, True),
            summary)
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
            "clutter_runtime_type": 4,
            "initial_skin_index": -1,
            "minimum_toggle_skin_count": 2,
            "zero_slot_toggles_to": 1,
            "nonzero_slot_toggles_to": 0,
            "reset_time_arms_when_nonnegative": True,
            "activation_and_reset_share_toggle_routine": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_SWITCH_CLUTTER_RESET_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
