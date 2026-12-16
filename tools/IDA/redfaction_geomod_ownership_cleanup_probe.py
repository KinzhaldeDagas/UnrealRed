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
    "room_face_attach": 0x00515E70,
    "room_face_list_append": 0x00517E40,
    "room_face_detach": 0x00517EC0,
    "spatial_node_face_list_append": 0x0051EA20,
    "solid_face_allocate_link": 0x00519FF0,
    "solid_face_adopt_link": 0x0051A020,
    "solid_face_remove_destroy": 0x0051A090,
    "component_extract": 0x0051ADD0,
    "face_spatial_links_replace_after_split": 0x005251A0,
    "face_spatial_links_remove": 0x00525460,
    "boolean_stage_0_merge": 0x0052AFC0,
    "boolean_advance": 0x0052ADC0,
    "boolean_stage_5_policy_rooms": 0x0052D560,
    "boolean_stage_6_cleanup": 0x0052E750,
    "boolean_stage_7_finish": 0x0052E7E0,
    "boolean_init": 0x0052E860,
    "boolean_apply_policy": 0x0052E9D0,
    "boolean_mode6_face_policy_apply": 0x0052EC40,
    "boolean_workspace_face_append": 0x0052EF60,
    "face_destroy": 0x00530650,
    "face_copy_to_output": 0x00530FF0,
    "face_split_between_vertices": 0x00534120,
    "face_spatial_link_list_clear": 0x00535B10,
    "face_primary_uv_rebase": 0x005357B0,
    "face_lightmap_generate": 0x00539280,
    "face_plane_reverse": 0x00536080,
    "spatial_node_face_list_remove": 0x005360C0,
    "spatial_node_pool_used_count": 0x00556E40,
    "spatial_node_pool_free_count": 0x00556E50,
    "spatial_node_allocate": 0x00556E80,
    "spatial_tree_destroy_recursive": 0x00556EC0,
    "spatial_node_finalize_bounds": 0x00556FB0,
    "spatial_tree_build_recursive": 0x00557050,
    "spatial_node_pool_allocate_raw": 0x00557970,
    "spatial_node_pool_release_raw": 0x00557A60,
}
GLOBALS = {
    "boolean_stage": 0x00663C80,
    "allocation_gate": 0x0092DE28,
    "boolean_initial_face_used_telemetry": 0x00D4B7CC,
    "boolean_initial_vertex_used_telemetry": 0x00D4B7E0,
    "boolean_initial_corner_used_telemetry": 0x00D4B888,
    "boolean_initial_spatial_node_used_telemetry": 0x00D4B8D8,
    "face_pool_descriptor": 0x01166C70,
    "corner_pool_descriptor": 0x00D65610,
    "vertex_pool_descriptor": 0x015D7EC0,
    "spatial_node_pool_descriptor": 0x015A7160,
}
MAX_DECOMPILE_CHARS = 400000


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:MAX_DECOMPILE_CHARS] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def direct_callees(function):
    callees = set()
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target = ida_funcs.get_func(target_ea)
            if target and target.start_ea != function.start_ea:
                callees.add(target.start_ea)
    return sorted(callees)


def function_record(requested_ea):
    function = ida_funcs.get_func(requested_ea)
    if not function:
        return {"requested_address": hex_ea(requested_ea), "missing": True}
    pseudocode = decompile(function.start_ea)
    return {
        "requested_address": hex_ea(requested_ea),
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "size": function.end_ea - function.start_ea,
        "bytes_sha256": hashlib.sha256(
            ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea)
        ).hexdigest(),
        "pseudocode_sha256": hashlib.sha256(pseudocode.encode("utf-8")).hexdigest(),
        "callers": [
            {
                "site": hex_ea(reference_ea),
                "function": hex_ea(ida_funcs.get_func(reference_ea).start_ea),
                "name": ida_funcs.get_func_name(ida_funcs.get_func(reference_ea).start_ea),
            }
            for reference_ea in idautils.CodeRefsTo(function.start_ea, False)
            if ida_funcs.get_func(reference_ea)
        ],
        "callees": [
            {"address": hex_ea(callee_ea), "name": ida_funcs.get_func_name(callee_ea)}
            for callee_ea in direct_callees(function)
        ],
        "pseudocode": pseudocode,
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
        "UNREALRED_GEOMOD_OWNERSHIP_CLEANUP targets=%d missing=%d globals=%d refs=%d sha256=%s"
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
