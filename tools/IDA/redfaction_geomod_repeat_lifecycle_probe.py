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
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "execution_queue_clear": 0x00449EA0,
    "execution_queue_node_remove_destroy": 0x00449EE0,
    "execution_queue_global_init": 0x00449E40,
    "execution_queue_level_init": 0x00449F90,
    "execution_queue_update": 0x00449FF0,
    "execution_queue_append": 0x0044A0D0,
    "execution_queue_count_get": 0x0044A360,
    "operation_runtime_level_init": 0x004846A0,
    "operation_begin": 0x00484780,
    "operation_step": 0x00484920,
    "operation_admit": 0x00484E60,
    "boolean_advance": 0x0052ADC0,
    "boolean_is_active": 0x0052ADA0,
    "boolean_workspace_destroy_faces": 0x0052ACE0,
    "boolean_stage_0_merge": 0x0052AFC0,
    "boolean_stage_1_candidates": 0x0052B620,
    "boolean_stage_2_split": 0x0052BE50,
    "candidate_pair_append": 0x0052B9A0,
    "candidate_pair_remove": 0x0052CD70,
    "candidate_pairs_refresh_after_face_split": 0x0052CDD0,
    "fragments_classify_spatial": 0x0052CFB0,
    "boolean_stage_5_policy_rooms": 0x0052D560,
    "boolean_stage_6_cleanup": 0x0052E750,
    "boolean_stage_7_finish": 0x0052E7E0,
    "boolean_init": 0x0052E860,
    "temporary_spatial_tree_release": 0x0052EB00,
    "face_destroy": 0x00530650,
    "face_pool_allocate_raw": 0x00536140,
    "face_pool_release_raw": 0x00536230,
    "corner_pool_allocate_raw": 0x005362C0,
    "corner_pool_release_raw": 0x005363B0,
    "boolean_completion_notify": 0x0054ADF0,
    "spatial_tree_destroy_recursive": 0x00556EC0,
    "spatial_tree_merge": 0x00557750,
    "spatial_node_pool_allocate_raw": 0x00557970,
    "spatial_node_pool_release_raw": 0x00557A60,
    "pool_capacity_guard_constant": 0x00557FE0,
    "vertex_pool_allocate_raw": 0x00557FF0,
    "vertex_pool_release_raw": 0x005580E0,
    "vertex_destroy": 0x00557FC0,
}

GLOBALS = {
    "allocation_enabled": 0x0092DE28,
    "boolean_stage": 0x00663C80,
    "boolean_generate_missing_lightmaps": 0x00663CA4,
    "network_history_count": 0x006EDDB8,
    "execution_queue_count": 0x006EDE48,
    "execution_queue_head": 0x006EDE58,
    "execution_queue_tail": 0x006EDE5C,
    "saved_operation_count": 0x006FCCF4,
    "candidate_pair_list_sentinel": 0x00D4B878,
    "candidate_pair_list_tail": 0x00D4B880,
    "candidate_pair_list_head": 0x00D4B884,
    "candidate_pair_count": 0x00D4B8EC,
    "primary_affected_room": 0x00D4B900,
    "temporary_cutter_spatial_root": 0x00D4B90C,
    "classification_attempt_count": 0x00D65604,
    "classification_retry_count": 0x00D65608,
}

EXPECTED_GLOBAL_NAMES = {
    0x0066282C: "rf_geomod_operation_phase",
    0x00663C80: "rf_geomod_boolean_stage",
    0x006EDE48: "rf_geomod_execution_queue_count",
    0x006EDE50: "rf_geomod_execution_active",
    0x00D4B884: "rf_geomod_candidate_pair_list_head",
}

MAX_DECOMPILE_CHARS = 500000


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:MAX_DECOMPILE_CHARS] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(requested_ea):
    function = ida_funcs.get_func(requested_ea)
    if not function:
        return {"requested_address": hex_ea(requested_ea), "missing": True}

    function_bytes = ida_bytes.get_bytes(
        function.start_ea, function.end_ea - function.start_ea
    ) or b""
    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        callers.append(
            {
                "site": hex_ea(reference_ea),
                "function": hex_ea(caller.start_ea) if caller else "",
                "name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
            }
        )

    callees = {}
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                entry = callees.setdefault(
                    callee.start_ea,
                    {
                        "address": hex_ea(callee.start_ea),
                        "name": ida_funcs.get_func_name(callee.start_ea),
                        "sites": [],
                    },
                )
                entry["sites"].append(hex_ea(item_ea))

    return {
        "requested_address": hex_ea(requested_ea),
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "comment": ida_funcs.get_func_cmt(function, True) or "",
        "size": function.end_ea - function.start_ea,
        "bytes_sha256": hashlib.sha256(function_bytes).hexdigest(),
        "callers": callers,
        "callees": [callees[ea] for ea in sorted(callees)],
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": ida_lines.tag_remove(
                    idc.generate_disasm_line(item_ea, 0) or ""
                ),
            }
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
    }


def global_record(address):
    references = []
    for xref in idautils.XrefsTo(address, 0):
        function = ida_funcs.get_func(xref.frm)
        references.append(
            {
                "site": hex_ea(xref.frm),
                "xref_type": xref.type,
                "function": hex_ea(function.start_ea) if function else "",
                "name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "disassembly": ida_lines.tag_remove(
                    idc.generate_disasm_line(xref.frm, 0) or ""
                ),
            }
        )
    expected_name = EXPECTED_GLOBAL_NAMES.get(address, "")
    resolved_address = (
        idc.get_name_ea_simple(expected_name) if expected_name else idc.BADADDR
    )
    return {
        "address": hex_ea(address),
        "ida_name": idc.get_name(address),
        "expected_name": expected_name,
        "expected_name_resolves": bool(
            expected_name and resolved_address == address
        ),
        "initial_bytes": (ida_bytes.get_bytes(address, 16) or b"").hex(),
        "references": references,
    }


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

    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "image_base": hex_ea(ida_nalt.get_imagebase()),
        "targets": {
            name: function_record(ea) for name, ea in sorted(TARGETS.items())
        },
        "globals": {
            name: global_record(ea) for name, ea in sorted(GLOBALS.items())
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    missing_count = sum(
        1 for record in report["targets"].values() if record.get("missing")
    )
    reference_count = sum(
        len(record["references"]) for record in report["globals"].values()
    )
    print(
        "UNREALRED_GEOMOD_REPEAT_LIFECYCLE targets=%d missing=%d globals=%d refs=%d sha256=%s"
        % (
            len(TARGETS),
            missing_count,
            len(GLOBALS),
            reference_count,
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
