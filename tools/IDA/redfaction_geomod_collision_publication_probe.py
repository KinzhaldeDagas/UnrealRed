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
    "execution_queue_update": 0x00449FF0,
    "operation_begin": 0x00484780,
    "operation_step": 0x00484920,
    "driller_contact_geomod_caller": 0x0042B710,
    "world_frame_geomod_update": 0x004F2590,
    "boolean_advance": 0x0052ADC0,
    "boolean_stage_5_policy_rooms": 0x0052D560,
    "boolean_completion_notify": 0x0054ADF0,
    "room_face_attach": 0x00515E70,
    "room_collision_finalize": 0x00515F80,
    "solid_finalize_bounds": 0x00519E60,
    "pointer_array_match_count": 0x00521210,
    "face_spatial_links_remove": 0x00525460,
    "room_relation_face_bounds_attach": 0x00557D00,
    "room_spatial_tree_build_from_faces": 0x00557450,
    "room_spatial_tree_rebuild": 0x005578E0,
    "spatial_tree_merge": 0x00557750,
    "spatial_node_build_or_insert": 0x00556F10,
    "spatial_node_contains_bounds": 0x00557610,
    "room_relation_construct": 0x00557C80,
    "pointer_array_append": 0x00556340,
    "aabb_overlap": 0x0056ACB0,
    "swept_contact_query": 0x0052F8D0,
    "swept_contact_query_cached": 0x0052FF30,
    "contact_candidate_test": 0x0052F1B0,
    "face_contact_test": 0x0052EF90,
    "segment_intersects_aabb": 0x0056C450,
    "face_list_iterator_next": 0x0047A1E0,
    "room_list_iterator_next": 0x00496170,
    "face_is_liquid": 0x0041CB90,
    "segment_bounds_build": 0x005B11F0,
    "query_object_filter_a": 0x00483900,
    "query_object_filter_b": 0x004838C0,
    "world_solid_resolve": 0x00486DE0,
    "collision_face_cache_build": 0x005300D0,
    "collision_face_cache_append": 0x005302B0,
    "collision_face_cache_filter": 0x00530320,
    "collision_face_cache_clear": 0x005304F0,
}

GLOBALS = {
    "world_solid": 0x006FC420,
    "operation_phase": 0x0066282C,
    "boolean_stage": 0x00663C80,
    "execution_active": 0x006EDE50,
    "primary_affected_room": 0x00D4B900,
    "temporary_cutter_spatial_root": 0x00D4B90C,
    "spatial_tree_merge_count": 0x015A7158,
    "collision_cached_face_array": 0x00D54560,
    "collision_cached_face_count": 0x00D5556C,
    "collision_cache_bypass": 0x00D55570,
    "collision_query_serial": 0x00D55568,
    "collision_query_best_fraction": 0x00D5557C,
}

MAX_DECOMPILE_CHARS = 600000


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
    data_references = {}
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
        for target_ea in idautils.DataRefsFrom(item_ea):
            entry = data_references.setdefault(
                target_ea,
                {
                    "address": hex_ea(target_ea),
                    "name": idc.get_name(target_ea),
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
        "data_references": [
            data_references[ea] for ea in sorted(data_references)
        ],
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
    return {
        "address": hex_ea(address),
        "ida_name": idc.get_name(address),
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
        "UNREALRED_GEOMOD_COLLISION_PUBLICATION targets=%d missing=%d globals=%d refs=%d sha256=%s"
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
