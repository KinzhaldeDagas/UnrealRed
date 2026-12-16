"""Clean-reopen verification for persisted RF auto-trigger annotations."""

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
MARKER = "UNREALRED VERIFIED [auto-trigger-use-ownership]"
FUNCTION_NAMES = {
    0x00434010: "rf_entity_is_nonplayer_sentient_or_runtime_enabled",
    0x0040DA80: "rf_player_entity_mutual_use_target_test",
    0x0040DB70: "rf_entity_auto_trigger_use_candidate",
    0x0047C6C0: "rf_rfl_level_load",
    0x004BFBE0: "rf_trigger_collision_pair_filter",
    0x004DAE00: "rf_player_use_interaction_dispatch",
    0x00504B30: "rf_trigger_test_entity_activation",
    0x005051D0: "rf_trigger_scan_entity",
    0x00505720: "rf_trigger_scan_auto_linked_entities_for_player_use",
    0x005059A0: "rf_trigger_activation_eligible",
    0x00505CC0: "rf_trigger_is_auto",
}
INSTRUCTION_ADDRESSES = [
    0x0040DA8A,
    0x0040DAC5,
    0x0040DB11,
    0x0040DB50,
    0x0040DB81,
    0x0040DB98,
    0x0040DBAF,
    0x0040DBBB,
    0x0047D5E8,
    0x0047D602,
    0x0047D628,
    0x004BFBE8,
    0x004DB069,
    0x004DB083,
    0x004DB5BE,
    0x004DB5D1,
    0x00504C0C,
    0x00504C1C,
    0x005051FD,
    0x00505726,
    0x0050576C,
    0x0050577D,
    0x005057D2,
    0x005057EB,
    0x0050580A,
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
            failures.append(
                "function name %s expected=%s actual=%s"
                % (hex_ea(ea), expected_name, actual_name)
            )
        if MARKER not in (comment or ""):
            failures.append("function marker missing %s" % hex_ea(ea))
        functions.append({
            "address": hex_ea(ea),
            "name": actual_name,
            "comment": comment or "",
        })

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
        raise RuntimeError(
            "Clean-reopen verification failed: %s" % "; ".join(failures)
        )
    print(
        "UNREALRED_AUTO_TRIGGER_REOPEN functions=%d instructions=%d sha256=%s"
        % (len(functions), len(instructions), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
