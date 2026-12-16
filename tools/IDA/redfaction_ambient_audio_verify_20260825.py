"""Clean-reopen verifier for the RF ambient-audio IDA annotations."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [ambient-audio]"

FUNCTION_NAMES = {
    0x0040D0F0: "rf_replicator_is_armed",
    0x004756C0: "rf_ambient_sound_system_construct",
    0x00475710: "rf_ambient_sounds_destroy_all",
    0x00475750: "rf_ambient_sound_destroy",
    0x00475800: "rf_ambient_sound_level_reset",
    0x00475830: "rf_ambient_sound_create",
    0x004759D0: "rf_ambient_sounds_initialize_frontend_slots",
    0x00475A50: "rf_ambient_sounds_update",
    0x00475C60: "rf_ambient_sound_find_by_uid",
    0x00475CA0: "rf_ambient_sound_disable_by_uid",
    0x00475CE0: "rf_ambient_sound_enable_by_uid",
    0x00475D70: "rf_ambient_sound_record_construct",
    0x0047E990: "rf_rfl_ambient_sounds_section_load",
    0x005684D0: "rf_positioned_voice_update",
    0x00568780: "rf_ambient_sound_resource_register",
    0x005687C0: "rf_ambient_voice_reserve_frontend_slot",
    0x00568880: "rf_ambient_voice_set_source_gain",
    0x005688D0: "rf_ambient_voice_set_position",
    0x00568D20: "rf_sound_update_listener_and_instances",
    0x00569100: "rf_ambient_voice_slot_reset",
    0x00569140: "rf_gamesound_initialize_level_state",
    0x0055EF80: "rf_replicator_arm_milliseconds",
    0x0055F020: "rf_replicator_reset",
    0x0055F040: "rf_replicator_has_elapsed",
}

INSTRUCTION_ADDRESSES = [
    0x004759FB,
    0x00475A2C,
    0x00475AA8,
    0x00475AE0,
    0x0047EA4C,
    0x0047EA5C,
    0x0047EA6C,
    0x0047EA7F,
    0x0047EA92,
    0x0047EAA1,
    0x0047EAB0,
    0x0056880F,
    0x00568E0B,
    0x00568E75,
    0x00568EE2,
]

DATA_NAMES = {
    0x006FB1FC: "rf_ambient_sound_record_count",
    0x006FB208: "rf_ambient_sound_list_head",
    0x006FB20C: "rf_ambient_sound_list_tail",
    0x0180895C: "rf_ambient_voice_channel_group",
    0x01808968: "rf_ambient_voice_pool",
}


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
            failures.append("Missing function at %s" % hex_ea(ea))
        if actual_name != expected_name:
            failures.append(
                "Function %s is %s, expected %s"
                % (hex_ea(ea), actual_name, expected_name)
            )
        if MARKER not in (comment or ""):
            failures.append("Function marker missing at %s" % hex_ea(ea))
        functions.append({
            "address": hex_ea(ea),
            "name": actual_name,
            "has_marker": MARKER in (comment or ""),
        })

    instructions = []
    for ea in INSTRUCTION_ADDRESSES:
        comment = ida_bytes.get_cmt(ea, True) or ""
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            failures.append("Missing instruction at %s" % hex_ea(ea))
        if MARKER not in comment:
            failures.append("Instruction marker missing at %s" % hex_ea(ea))
        instructions.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "has_marker": MARKER in comment,
        })

    data = []
    for ea, expected_name in sorted(DATA_NAMES.items()):
        actual_name = ida_name.get_name(ea) or ""
        comment = ida_bytes.get_cmt(ea, True) or ""
        if actual_name != expected_name:
            failures.append(
                "Data %s is %s, expected %s"
                % (hex_ea(ea), actual_name, expected_name)
            )
        if MARKER not in comment:
            failures.append("Data marker missing at %s" % hex_ea(ea))
        data.append({
            "address": hex_ea(ea),
            "name": actual_name,
            "has_marker": MARKER in comment,
        })

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "clean_reopen_verified": not failures,
        "failures": failures,
        "functions": functions,
        "instructions": instructions,
        "data": data,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    if failures:
        raise RuntimeError("Ambient-audio verification failures: %s" % failures)
    print(
        "UNREALRED_AMBIENT_AUDIO_REOPEN_VERIFY functions=%d instructions=%d data=%d sha256=%s"
        % (len(functions), len(instructions), len(data), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
