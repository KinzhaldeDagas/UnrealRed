"""Clean-reopen verification for persisted RF world-target annotations."""

import hashlib
import json
import os
import struct
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [hud-world-targets]"
FUNCTION_NAMES = {
    0x00414680: "rf_level_build_clutter_hud_registries",
    0x00437B40: "rf_entity_is_carrying_body",
    0x0044C310: "rf_hud_world_target_registry_reset",
    0x0044C320: "rf_hud_world_target_brackets_render",
    0x0044CA20: "rf_hud_world_target_registry_add",
    0x0044CA90: "rf_hud_world_target_registry_remove",
    0x0044CB80: "rf_hud_world_target_arm_red_deadline",
    0x0044DAC0: "rf_hud_player_status_render",
    0x0047C2B0: "rf_rfl_target_markers_section_load",
    0x004F7780: "rf_world_object_create_base_record",
    0x005041A0: "rf_trigger_sphere_contains_entity",
    0x005054C0: "rf_trigger_runtime_activate",
    0x005059A0: "rf_trigger_activation_eligible",
    0x00505C80: "rf_trigger_find_by_uid",
    0x00505ED0: "rf_trigger_volume_contains_entity",
}
DATA_NAMES = {
    0x006616F8: "rf_hud_world_target_pulse_amplitude",
    0x006616FC: "rf_hud_world_target_pulse_frequency",
    0x006EEF88: "rf_hud_world_target_count",
    0x006EEF90: "rf_hud_world_target_object_uids",
    0x006EEF94: "rf_hud_world_target_trigger_uids",
    0x006EEF98: "rf_hud_world_target_red_deadlines",
    0x006EEF9C: "rf_hud_world_target_occlusion_bytes",
    0x0090B79C: "rf_trigger_runtime_list_head",
}
INSTRUCTION_ADDRESSES = [
    0x004146B6,
    0x00414727,
    0x0041473E,
    0x0044C356,
    0x0044C4DB,
    0x0044C6BB,
    0x0044C72C,
    0x0044C7CD,
    0x0044CA23,
    0x0047C383,
]


def hex_ea(ea):
    return "0x%08X" % ea


def read_float(ea):
    value_bytes = ida_bytes.get_bytes(ea, 4)
    return struct.unpack("<f", value_bytes)[0]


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

    data = []
    for ea, expected_name in sorted(DATA_NAMES.items()):
        actual_name = ida_name.get_name(ea)
        comment = ida_bytes.get_cmt(ea, True) or ""
        if actual_name != expected_name:
            failures.append("data name %s expected=%s actual=%s" % (hex_ea(ea), expected_name, actual_name))
        if MARKER not in comment:
            failures.append("data marker missing %s" % hex_ea(ea))
        data.append({"address": hex_ea(ea), "name": actual_name, "comment": comment})

    instructions = []
    for ea in INSTRUCTION_ADDRESSES:
        comment = ida_bytes.get_cmt(ea, True) or ""
        if MARKER not in comment:
            failures.append("instruction marker missing %s" % hex_ea(ea))
        instructions.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": comment,
        })

    scalar_values = {
        "pulse_amplitude": read_float(0x006616F8),
        "pulse_frequency": read_float(0x006616FC),
    }
    if abs(scalar_values["pulse_amplitude"] - 3.0) > 0.000001:
        failures.append("pulse amplitude changed")
    if abs(scalar_values["pulse_frequency"] - 7.0) > 0.000001:
        failures.append("pulse frequency changed")

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "clean_reopen_verified": len(failures) == 0,
        "failures": failures,
        "scalar_values": scalar_values,
        "functions": functions,
        "instructions": instructions,
        "data": data,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    if failures:
        raise RuntimeError("Clean-reopen verification failed: %s" % "; ".join(failures))
    print(
        "UNREALRED_HUD_WORLD_TARGET_REOPEN functions=%d instructions=%d data=%d sha256=%s"
        % (len(functions), len(instructions), len(data), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
