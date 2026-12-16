"""Verify saved RF penetration-radius annotations after a clean reopen."""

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
MARKER = "UNREALRED VERIFIED [weapon-penetration-radius]"
FUNCTIONS = {
    0x0042CB80: "rf_entity_create_runtime",
    0x004B7E00: "rf_object_create",
    0x004D7580: "rf_physics_state_initialize_from_setup",
    0x004D7A00: "rf_physics_state_copy_setup",
    0x0050DDA0: "rf_projectile_auto_acquire_target",
    0x0050EBB0: "rf_projectile_create_runtime",
    0x00511D90: "rf_projectile_apply_common_object_penetration",
}
INSTRUCTIONS = (
    0x0042CE97,
    0x004D77A4,
    0x004D791F,
    0x004D794C,
    0x004D7B53,
    0x004D7B59,
    0x0050DE83,
    0x0050ECEF,
    0x0050ED01,
    0x00511DF0,
    0x00511E3A,
)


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
    for ea, expected_name in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
        if actual_name != expected_name:
            raise RuntimeError(
                "Function name mismatch at %s: %s" % (hex_ea(ea), actual_name))
        if MARKER not in (comment or ""):
            raise RuntimeError("Function marker missing at %s" % hex_ea(ea))
        function_results.append({
            "address": hex_ea(ea),
            "name": actual_name,
            "comment": comment or "",
        })

    instruction_results = []
    for ea in INSTRUCTIONS:
        comment = ida_bytes.get_cmt(ea, True) or ""
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing instruction at %s" % hex_ea(ea))
        if MARKER not in comment:
            raise RuntimeError("Instruction marker missing at %s" % hex_ea(ea))
        instruction_results.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": comment,
        })

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "clean_reopen_verified": True,
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_WEAPON_PENETRATION_RADIUS_VERIFY functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
