"""Cross-verify RF's mode-3 action table and fragment-ray classifier."""

import hashlib
import json
import os
import struct
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
ACTION_TABLE_EA = 0x00663B40
SOURCE_COUNT = 2
MODE_COUNT = 8
CLASS_COUNT = 5
MODE3_EXPECTED = [[0, 1, 2, 2, 1], [0, 1, 2, 1, 1]]
FUNCTIONS = {
    "stage_3_classify": 0x0052CF80,
    "stage_5_policy": 0x0052D560,
    "face_class_get": 0x0052EE20,
    "face_operand_get": 0x0052EE40,
    "linear_ray_classify": 0x00531940,
    "retry_direction_build": 0x00531CD0,
    "spatial_ray_classify": 0x00531E20,
    "ray_query_begin": 0x00535B40,
    "ray_query_accumulate": 0x00535BF0,
    "segment_bounds_overlap": 0x00535F50,
    "ray_query_class_get": 0x00535F90,
}
LOOKUP_INSTRUCTIONS = (
    0x0052D6E7,
    0x0052D6F0,
    0x0052D6F3,
    0x0052D700,
    0x0052D705,
    0x0052D8A8,
    0x0052D8B3,
    0x0052D8B9,
    0x0052D8C6,
    0x0052D8CB,
)
RETRY_INSTRUCTIONS = (
    0x00531B9C,
    0x00531BB9,
    0x00531C3E,
    0x005321C8,
    0x005321EE,
)


def hex_ea(ea):
    return "0x%08X" % ea


def input_sha256():
    with open(ida_nalt.get_input_file_path(), "rb") as executable_file:
        return hashlib.sha256(executable_file.read()).hexdigest()


def instruction_record(ea):
    return {
        "address": hex_ea(ea),
        "bytes": ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)).hex(),
        "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        "comment": ida_bytes.get_cmt(ea, True) or "",
    }


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing function at %s" % hex_ea(ea))
    try:
        pseudocode = str(ida_hexrays.decompile(ea) or "")
    except Exception as error:
        pseudocode = "<decompile failed: %s>" % error
    return {
        "address": hex_ea(ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(ea),
        "comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode_sha256": hashlib.sha256(
            pseudocode.encode("utf-8")
        ).hexdigest(),
    }


def read_action_table():
    result = []
    for source in range(SOURCE_COUNT):
        source_modes = []
        for mode in range(MODE_COUNT):
            row_ea = ACTION_TABLE_EA + source * 0xA0 + mode * 0x14
            source_modes.append(
                [ida_bytes.get_dword(row_ea + face_class * 4)
                 for face_class in range(CLASS_COUNT)]
            )
        result.append(source_modes)
    return result


def read_double(ea):
    data = ida_bytes.get_bytes(ea, 8)
    return struct.unpack("<d", data)[0] if data and len(data) == 8 else None


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path as argv[1].")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    executable_sha256 = input_sha256()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    action_table = read_action_table()
    mode3_rows = [action_table[source][3] for source in range(SOURCE_COUNT)]
    if mode3_rows != MODE3_EXPECTED:
        raise RuntimeError("RF mode-3 action rows changed: %r" % mode3_rows)

    data_references = set()
    for ea in range(ACTION_TABLE_EA, ACTION_TABLE_EA + 0x140, 4):
        data_references.update(idautils.DataRefsTo(ea))
    report = {
        "input_path": ida_nalt.get_input_file_path(),
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "action_table": {
            "address": hex_ea(ACTION_TABLE_EA),
            "current_name": idc.get_name(ACTION_TABLE_EA),
            "dimensions": [SOURCE_COUNT, MODE_COUNT, CLASS_COUNT],
            "source_stride_bytes": 0xA0,
            "mode_stride_bytes": 0x14,
            "rows": action_table,
            "mode_3_rows": mode3_rows,
            "mode_3_expected": MODE3_EXPECTED,
            "data_references": [hex_ea(ea) for ea in sorted(data_references)],
        },
        "retry_constants": {
            "initial_direction_threshold": 0.97530001,
            "threshold_step_address": "0x0063FC98",
            "threshold_step": read_double(0x0063FC98),
            "maximum_total_attempts": 16,
        },
        "functions": {
            name: function_record(ea) for name, ea in sorted(FUNCTIONS.items())
        },
        "lookup_instructions": [
            instruction_record(ea) for ea in LOOKUP_INSTRUCTIONS
        ],
        "retry_instructions": [
            instruction_record(ea) for ea in RETRY_INSTRUCTIONS
        ],
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GEOMOD_MODE3_REGION mode3=%s functions=%d refs=%d sha256=%s"
        % (
            mode3_rows,
            len(FUNCTIONS),
            len(data_references),
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
