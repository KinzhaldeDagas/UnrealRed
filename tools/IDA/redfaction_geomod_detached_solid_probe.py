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
    "vector_default_construct": 0x004F2700,
    "solid_destroy": 0x00419510,
    "debris_spawn": 0x00483DB0,
    "debris_work_record_measure": 0x00483EC0,
    "debris_work_record_queue": 0x00483FE0,
    "debris_subdivide": 0x00484090,
    "operation_runtime_level_init": 0x004846A0,
    "operation_step": 0x00484920,
    "component_face_eligible": 0x00517CC0,
    "component_extract": 0x0051ADD0,
    "component_bounds_build": 0x0051B250,
    "world_components_classify": 0x0051B320,
    "split_components_classify": 0x0051B780,
    "component_recenter": 0x0051C040,
    "boolean_immediate_init": 0x0052E970,
    "face_interior_point": 0x00531470,
    "face_point_boundary_test": 0x005317F0,
    "point_segment_distance_squared": 0x00531890,
    "component_shell_validate": 0x005324F0,
    "face_point_inside_test": 0x005337E0,
    "face_query_begin": 0x00535B40,
    "face_query_test": 0x00535BF0,
    "face_query_bounds_test": 0x00535F50,
    "face_query_result": 0x00535F90,
    "face_query_context_init": 0x00536000,
    "solid_box_create": 0x00547F20,
    "solid_tree_toggle": 0x00555B80,
    "face_projection_axes_select": 0x00558BA0,
    "matrix_align_direction": 0x005597C0,
    "matrix_multiply_assign": 0x00559540,
    "matrix_axis_roll_apply": 0x00559730,
    "matrix_identity_init": 0x0055A710,
    "math_sqrt_wrapper": 0x0040CFF0,
    "math_cos_wrapper": 0x004108A0,
    "math_sin_wrapper": 0x004108E0,
    "math_cos_impl": 0x004108C0,
    "math_sin_impl": 0x00410900,
    "orientation_matrix_from_direction": 0x0055C050,
    "random_float_range": 0x005677D0,
}
GLOBALS = {
    "operation_phase": 0x0066282C,
    "operation_create_debris": 0x006FCCF8,
    "detached_bounds_count": 0x006FCCFC,
    "debris_work_active_head": 0x006FDD18,
    "debris_work_active_tail": 0x006FDD1C,
    "debris_work_records": 0x006FEF50,
    "debris_work_free_head": 0x006FF4D0,
    "debris_work_free_tail": 0x006FF4D4,
    "debris_split_center": 0x006FF82C,
    "debris_split_orientation": 0x006FF838,
    "debris_split_box": 0x006FF85C,
    "debris_split_piece_offset": 0x006FF868,
    "debris_split_recenter_offset": 0x006FF874,
    "debris_split_scratch_init_mask": 0x006FF880,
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
        "comment": ida_funcs.get_func_cmt(function, True),
        "size": function.end_ea - function.start_ea,
        "bytes_sha256": hashlib.sha256(
            ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea)
        ).hexdigest(),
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
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
            }
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
        "pseudocode": pseudocode,
    }


def global_record(address):
    segment = ida_segment.getseg(address)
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
        "comment": ida_bytes.get_cmt(address, True),
        "segment": ida_segment.get_segm_name(segment) if segment else "",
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
        "targets": {name: function_record(ea) for name, ea in sorted(TARGETS.items())},
        "globals": {name: global_record(ea) for name, ea in sorted(GLOBALS.items())},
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
        "UNREALRED_GEOMOD_DETACHED_SOLID targets=%d missing=%d globals=%d refs=%d sha256=%s"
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
