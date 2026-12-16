"""Verify persisted RF VPP streaming annotations after a clean RF.i64 reopen."""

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
MARKER = "UNREALRED VERIFIED [vpp-streaming]"

FUNCTIONS = {
    0x004F0650: "rf_mount_user_maps_and_active_mod_vpps",
    0x0057C4D0: "rf_path_copy_basename_after_backslash",
    0x0057C880: "rf_enumerate_files_sorted",
    0x0059E770: "rf_vpackfile_set_loading_user_maps",
    0x0059E780: "rf_vpackfile_init",
    0x0059E910: "rf_vpackfile_add_to_lookup_table",
    0x0059E9D0: "rf_vpackfile_process_header",
    0x0059EA30: "rf_vpackfile_add_entries",
    0x0059EBC0: "rf_vpackfile_calc_file_name_checksum",
    0x0059EC20: "rf_vpackfile_setup_file_offsets",
    0x0059EC90: "rf_vpackfile_init_file_list",
    0x0059ED10: "rf_vpackfile_load_internal",
    0x0059EE90: "rf_vpackfile_add",
    0x0059F170: "rf_vpackfile_find",
}

INSTRUCTIONS = (
    0x004F06C8,
    0x004F0787,
    0x004F09C6,
    0x0057C4DC,
    0x0057CA77,
    0x0059E989,
    0x0059E995,
    0x0059EA05,
    0x0059EA0E,
    0x0059EA12,
    0x0059EB26,
    0x0059EB6C,
    0x0059ECA2,
    0x0059EFA4,
)

DATA = {
    0x01C0D2D0: "rf_vpackfile_entries",
    0x01C5C470: "rf_vpackfiles",
    0x01C67470: "rf_vpackfile_lookup_table",
    0x01C8FBB8: "rf_vpackfile_entry_count",
    0x01C8FBBC: "rf_vpackfile_count",
    0x01C8FBC0: "rf_vpackfile_initialized",
    0x01C8FBC4: "rf_vpackfile_loading_user_maps",
}


def require_marker(comment, kind, ea):
    if MARKER not in (comment or ""):
        raise RuntimeError("Missing %s marker at 0x%08X" % (kind, ea))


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
        if not function or function.start_ea != ea:
            raise RuntimeError("Missing function at 0x%08X" % ea)
        actual_name = ida_funcs.get_func_name(ea)
        if actual_name != expected_name:
            raise RuntimeError("Unexpected name at 0x%08X: %s" % (ea, actual_name))
        require_marker(ida_funcs.get_func_cmt(function, True), "function", ea)
        function_results.append({"address": "0x%08X" % ea, "name": actual_name})

    instruction_results = []
    for ea in INSTRUCTIONS:
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing instruction at 0x%08X" % ea)
        require_marker(ida_bytes.get_cmt(ea, True), "instruction", ea)
        instruction_results.append({"address": "0x%08X" % ea})

    data_results = []
    for ea, expected_name in sorted(DATA.items()):
        actual_name = ida_name.get_name(ea)
        if actual_name != expected_name:
            raise RuntimeError("Unexpected name at 0x%08X: %s" % (ea, actual_name))
        require_marker(ida_bytes.get_cmt(ea, True), "data", ea)
        data_results.append({"address": "0x%08X" % ea, "name": actual_name})

    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "clean_reopen_verified": True,
        "functions": function_results,
        "instructions": instruction_results,
        "data": data_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_VPP_STREAMING_VERIFY functions=%d instructions=%d data=%d sha256=%s"
        % (len(function_results), len(instruction_results), len(data_results), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
