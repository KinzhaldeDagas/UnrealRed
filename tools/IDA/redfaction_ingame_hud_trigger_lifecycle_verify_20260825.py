"""Clean-reopen verification for persisted RF trigger lifecycle annotations."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [hud-trigger-lifecycle]"
FUNCTION_NAMES = {
    0x00482D10: "rf_rfl_triggers_section_load",
    0x004BE850: "rf_trigger_collision_pair_update",
    0x004DAE00: "rf_player_use_interaction_dispatch",
    0x00504350: "rf_trigger_global_lifecycle_update",
    0x00504660: "rf_trigger_runtime_create",
    0x00504B30: "rf_trigger_test_entity_activation",
    0x005050C0: "rf_trigger_weapon_point_activation",
    0x005051D0: "rf_trigger_scan_entity",
    0x005052B0: "rf_trigger_commit_flag8_triggers",
    0x00505320: "rf_trigger_set_forward_enabled",
    0x00505340: "rf_trigger_set_reverse_disabled",
    0x00505360: "rf_trigger_commit_activation",
    0x005054C0: "rf_trigger_runtime_activate",
    0x005059A0: "rf_trigger_activation_eligible",
    0x00505CC0: "rf_trigger_is_auto",
}
INSTRUCTION_ADDRESSES = [
    0x004830F5,
    0x004BE902,
    0x004DB063,
    0x00504429,
    0x005047B9,
    0x005047C5,
    0x005047DB,
    0x005047FF,
    0x00504846,
    0x0050489E,
    0x00504CE6,
    0x00505377,
    0x005053BE,
    0x005053C9,
    0x00505409,
    0x0050544B,
    0x00505675,
    0x0050569C,
    0x005056B7,
    0x005059C4,
    0x00505A15,
    0x00505B55,
    0x00505BF9,
]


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

    failures = []
    functions = []
    for ea, expected_name in sorted(FUNCTION_NAMES.items()):
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        if not function or function.start_ea != ea:
            failures.append("missing function %s" % hex_ea(ea))
        if actual_name != expected_name:
            failures.append("function name %s expected=%s actual=%s" % (hex_ea(ea), expected_name, actual_name))
        if MARKER not in (comment or ""):
            failures.append("function marker missing %s" % hex_ea(ea))
        functions.append({"address": hex_ea(ea), "name": actual_name, "comment": comment or ""})

    instructions = []
    for ea in INSTRUCTION_ADDRESSES:
        comment = ida_bytes.get_cmt(ea, True) or ""
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            failures.append("instruction missing %s" % hex_ea(ea))
        if MARKER not in comment:
            failures.append("instruction marker missing %s" % hex_ea(ea))
        instructions.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": comment,
        })

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "clean_reopen_verified": len(failures) == 0,
        "failures": failures,
        "functions": functions,
        "instructions": instructions,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    if failures:
        raise RuntimeError("Clean-reopen verification failed: %s" % "; ".join(failures))
    print(
        "UNREALRED_HUD_TRIGGER_LIFECYCLE_REOPEN functions=%d instructions=%d sha256=%s"
        % (len(functions), len(instructions), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
