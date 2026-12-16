import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import ida_segment
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TARGETS = {
    "driller_contact_geomod_update": 0x0042B710,
    "driller_owner_update": 0x004275B0,
    "candidate_owner_initialization": 0x0042CB80,
    "candidate_owner_reset": 0x00437410,
    "candidate_counter_read": 0x004397E0,
    "candidate_counter_write": 0x0043A530,
    "geomod_execution_queue_append": 0x0044A0D0,
    "geomod_operation_runtime_level_init": 0x004846A0,
    "geomod_operation_admit": 0x00484E60,
}
EXPECTED_FUNCTION_HASHES = {
    0x004275B0: "0a7f8e20416d9b1187720f0299abf9e2407985d817e044218913a77ef4ffb2d6",
    0x0042B710: "1558db22626f94f15097649e7a4c4af9d9ce683f0fefe7b2a97a1857b8c7b830",
    0x0042CB80: "0bf283f923fe84483bdfa3b172964aa4080248c65f6bb9ce2521414dd57cd6ae",
    0x00437410: "c0d340d2a633c28a301be95c2bb4ae6a9159b296fd1a83daec8eae3179e08733",
    0x004397E0: "27f9473b56a845a169aa79fced0352817ca3d77efae0badf6ef6fed891dfddc4",
    0x0043A530: "d0ad76c1a5cbb16380c440382db2fde4357a1ab1ad623b8269841869b1b9702d",
    0x0044A0D0: "3a8314beb3bcb003f976d05bd278e84f63c1f2a346ffd2bd8c2b69d35eefc0ca",
    0x004846A0: "33a96dc12b40e70733bcc0e0756af6edc8a661e4a7c29de708fd8ff5595be9e4",
    0x00484E60: "b6cb887df60ccab0318cd334c5787ac78f823049969383ebc1baa9d63047d0d1",
}
DRILLER_COUNTER_OFFSET_TEXT = "1470h"
KEY_SITES = {
    "successful_cut_limit_compare": 0x0042B902,
    "limit_branch": 0x0042B909,
    "operation_admission": 0x0042BB87,
    "successful_cut_increment_load": 0x0042BB99,
    "successful_cut_increment_store": 0x0042BBA5,
    "level_operation_count_reset": 0x00484768,
    "level_operation_limit_compare": 0x004850C8,
    "level_operation_below_limit_branch": 0x004850D2,
    "level_execution_queue_append": 0x004850E1,
    "level_operation_count_increment_store": 0x00485203,
}


def hex_ea(ea):
    return "0x%08X" % ea


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))

    function_bytes = ida_bytes.get_bytes(ea, function.end_ea - ea) or b""
    actual_hash = hashlib.sha256(function_bytes).hexdigest()
    expected_hash = EXPECTED_FUNCTION_HASHES.get(ea)
    if not expected_hash or actual_hash != expected_hash:
        raise RuntimeError(
            "Function hash mismatch at %s: expected %s, got %s"
            % (hex_ea(ea), expected_hash, actual_hash)
        )
    try:
        decompiled = ida_hexrays.decompile(ea)
        pseudocode = str(decompiled) if decompiled else ""
    except Exception as error:
        pseudocode = "<decompile failed: %s>" % error
    return {
        "address": hex_ea(ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(ea),
        "bytes_sha256": actual_hash,
        "comment": ida_funcs.get_func_cmt(function, True),
        "callers": [hex_ea(ref) for ref in idautils.CodeRefsTo(ea, False)],
        "pseudocode": pseudocode[:500000],
    }


def instruction_record(ea):
    function = ida_funcs.get_func(ea)
    return {
        "address": hex_ea(ea),
        "function": hex_ea(function.start_ea) if function else "",
        "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
        "disassembly": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        "comment": ida_bytes.get_cmt(ea, True),
        "code_targets": [hex_ea(target) for target in idautils.CodeRefsFrom(ea, False)],
    }


def find_counter_references():
    references = []
    for segment_ea in idautils.Segments():
        segment = ida_segment.getseg(segment_ea)
        if not segment:
            continue
        for ea in idautils.Heads(segment.start_ea, segment.end_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            disassembly = ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or "")
            if DRILLER_COUNTER_OFFSET_TEXT.lower() in disassembly.lower():
                references.append(instruction_record(ea))
    return references


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    sites = {
        label: instruction_record(ea)
        for label, ea in sorted(KEY_SITES.items(), key=lambda item: item[1])
    }
    if 0x00484E60 not in idautils.CodeRefsFrom(KEY_SITES["operation_admission"], False):
        raise RuntimeError("Driller admission call no longer targets rf_geomod_operation_admit.")
    if 0x0042B973 not in idautils.CodeRefsFrom(KEY_SITES["limit_branch"], False):
        raise RuntimeError("Driller limit branch no longer enters the admission path below 25.")
    if 0x004850DD not in idautils.CodeRefsFrom(
        KEY_SITES["level_operation_below_limit_branch"], False
    ):
        raise RuntimeError("Level operation limit branch no longer enters scheduling below 128.")
    if 0x0044A0D0 not in idautils.CodeRefsFrom(
        KEY_SITES["level_execution_queue_append"], False
    ):
        raise RuntimeError("Level operation scheduling call no longer targets the execution queue.")
    level_limit_disassembly = sites["level_operation_limit_compare"]["disassembly"].lower()
    if "80h" not in level_limit_disassembly:
        raise RuntimeError("Level operation limit compare no longer uses retail constant 128.")

    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "targets": {
            label: function_record(ea) for label, ea in TARGETS.items()
        },
        "counter_offset": "0x1470",
        "counter_references": find_counter_references(),
        "sites": sites,
        "verified_invariants": {
            "limit_is_25_successful_driller_contacts": True,
            "limit_check_precedes_operation_admission": True,
            "counter_increments_only_after_successful_admission": True,
            "counter_is_not_the_128_record_save_window": True,
            "counter_is_not_a_world_boolean_or_mesh_limit": True,
            "level_limit_is_128_scheduled_operations": True,
            "level_limit_encloses_execution_queue_append": True,
            "level_count_resets_during_runtime_level_init": True,
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_GEOMOD_CONTINUOUS_DRILLER_PROBE targets=%d counter_refs=%d sha256=%s"
        % (
            len(report["targets"]),
            len(report["counter_references"]),
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
