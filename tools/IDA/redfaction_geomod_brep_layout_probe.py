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
    "reference_list_append_if_unindexed": 0x00517F90,
    "solid_face_list_remove": 0x00517FD0,
    "reference_list_remove": 0x0047A200,
    "object_index_get": 0x0051EAF0,
    "solid_face_allocate_link": 0x00519FF0,
    "solid_face_remove_destroy": 0x0051A090,
    "solid_vertex_copy_append": 0x0051A280,
    "face_edge_split_insert": 0x0051A7C0,
    "split_vertex_propagate": 0x0051AAA0,
    "solid_face_list_link": 0x0051EB60,
    "boolean_init": 0x0052E860,
    "face_allocate": 0x00530550,
    "face_pool_used_count": 0x00530610,
    "face_pool_free_count": 0x00530620,
    "corner_pool_used_count": 0x00530630,
    "corner_pool_free_count": 0x00530640,
    "face_destroy": 0x00530650,
    "corner_allocate": 0x00530710,
    "corner_release": 0x00530720,
    "corner_pool_allocate_raw": 0x005362C0,
    "corner_pool_release_raw": 0x005363B0,
    "face_point_classify": 0x00530740,
    "face_area": 0x005307A0,
    "face_finalize": 0x005308E0,
    "face_corner_append": 0x00530E20,
    "face_corner_move": 0x00530EE0,
    "face_copy_to_output": 0x00530FF0,
    "face_split_between_vertices": 0x00534120,
    "face_reverse": 0x005346B0,
    "face_clone_reversed": 0x00534840,
    "secondary_intrusive_list_remove": 0x005360C0,
    "face_pool_allocate_raw": 0x00536140,
    "face_pool_release_raw": 0x00536230,
    "spatial_node_pool_used_count": 0x00556E40,
    "spatial_node_pool_free_count": 0x00556E50,
    "vertex_pool_used_count": 0x00557F50,
    "vertex_pool_free_count": 0x00557F60,
    "vertex_copy_allocate": 0x00557F70,
    "vertex_pool_allocate_raw": 0x00557FF0,
}
MAX_DECOMPILE_CHARS = 300000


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


def displacement_accesses(function):
    accesses = []
    for item_ea in idautils.FuncItems(function.start_ea):
        for operand_index in range(8):
            operand_type = idc.get_operand_type(item_ea, operand_index)
            if operand_type == idc.o_void:
                break
            if operand_type not in (idc.o_displ, idc.o_phrase):
                continue
            value = idc.get_operand_value(item_ea, operand_index)
            if value > 0x1000:
                continue
            accesses.append(
                {
                    "address": hex_ea(item_ea),
                    "operand": operand_index,
                    "displacement": value,
                    "text": ida_lines.tag_remove(
                        idc.generate_disasm_line(item_ea, 0) or ""
                    ),
                }
            )
    return accesses


def function_record(requested_ea):
    function = ida_funcs.get_func(requested_ea)
    if not function:
        return {"requested_address": hex_ea(requested_ea), "missing": True}
    pseudocode = decompile(function.start_ea)
    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append(
                {
                    "site": hex_ea(reference_ea),
                    "function": hex_ea(caller.start_ea),
                    "name": ida_funcs.get_func_name(caller.start_ea),
                }
            )
    return {
        "requested_address": hex_ea(requested_ea),
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "size": function.end_ea - function.start_ea,
        "bytes_sha256": hashlib.sha256(
            ida_bytes.get_bytes(
                function.start_ea,
                function.end_ea - function.start_ea,
            )
        ).hexdigest(),
        "pseudocode_sha256": hashlib.sha256(
            pseudocode.encode("utf-8")
        ).hexdigest(),
        "callers": callers,
        "callees": [
            {
                "address": hex_ea(callee_ea),
                "name": ida_funcs.get_func_name(callee_ea),
            }
            for callee_ea in direct_callees(function)
        ],
        "displacement_accesses": displacement_accesses(function),
        "pseudocode": pseudocode,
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
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    missing_count = sum(
        1 for record in report["targets"].values() if record.get("missing")
    )
    print(
        "UNREALRED_GEOMOD_BREP_LAYOUT targets=%d missing=%d sha256=%s"
        % (len(TARGETS), missing_count, executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
