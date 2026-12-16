import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

FUNCTIONS = {
    0x0040CFF0: (
        "rf_sqrt_float",
        "Returns single-precision square root through the x87 __CIsqrt helper; the inherited decorated log label is incorrect.",
    ),
    0x004108A0: (
        "rf_cos_float",
        "Returns single-precision cosine through the x87 __CIcos helper; the inherited decorated log label is incorrect.",
    ),
    0x004108E0: (
        "rf_sin_float",
        "Returns single-precision sine through the x87 __CIsin helper; the inherited decorated log label is incorrect.",
    ),
    0x00419510: (
        "rf_solid_destroy",
        "Destroys a solid and deletes its allocation when ownership flag bit 0 is set.",
    ),
    0x00483DB0: (
        "rf_geomod_debris_spawn",
        "Creates final physical debris from an extracted solid; radius above 3 selects the large-debris bounce event.",
    ),
    0x00483EC0: (
        "rf_geomod_debris_work_measure",
        "Measures one extracted solid into a 44-byte work record: major-axis unit vector, maximum AABB extent, and maximum/minimum aspect ratio.",
    ),
    0x00483FE0: (
        "rf_geomod_debris_work_enqueue_fifo",
        "Appends a 44-byte record to the active debris tail. The apparent aspect-priority insertion block is unreachable in retail.",
    ),
    0x00484090: (
        "rf_geomod_debris_subdivide",
        "Drains extracted solids in FIFO order, applying at most ten thin-slab mode-1 Boolean splits across the complete call before spawning final debris.",
    ),
    0x004846A0: (
        "rf_geomod_operation_runtime_level_init",
        "Resets operation state, links 32 fixed 44-byte debris work records into the free list, and clears saved-operation history for the level.",
    ),
    0x00484920: (
        "rf_geomod_operation_step",
        "Advances terrain Boolean, extracts validated detached shells, optionally subdivides physical debris, and performs post-cut updates. Debris exhaustion cannot roll back committed terrain.",
    ),
    0x00517CC0: (
        "rf_geomod_terrain_component_face_eligible",
        "Accepts terrain connectivity faces only when metadata bits 0x8 and 0x4 are clear and the signed field at Face+0x34 is nonpositive.",
    ),
    0x0051ADD0: (
        "rf_geomod_component_extract",
        "Copies one labeled component into a new solid, preserves face/material data, selects room ownership, and removes or boundary-duplicates its source faces.",
    ),
    0x0051B250: (
        "rf_geomod_component_bounds_build",
        "Unions face AABBs for one component label, or all labels for -1, then expands both bounds by epsilon 0.0001.",
    ),
    0x0051B320: (
        "rf_geomod_terrain_components_classify",
        "Flood-fills eligible world faces through reciprocal vertex incidence, preserves the largest component as terrain, and retains only smaller shells that pass closed-orientation validation.",
    ),
    0x0051B780: (
        "rf_geomod_debris_split_components_classify",
        "Flood-fills every face after a debris slab split. Unlike terrain classification, it has no eligibility filter, largest-component preservation, or shell validator.",
    ),
    0x0051C040: (
        "rf_geomod_component_recenter",
        "Recenters an extracted solid and rebuilds its bounds, face geometry, material projections, and bounding radius.",
    ),
    0x0052E970: (
        "rf_geomod_boolean_run_synchronous",
        "Initializes one Boolean and advances it synchronously until inactive; retail does not inspect the initializer return value.",
    ),
    0x00531470: (
        "rf_geomod_face_centroid",
        "Returns the arithmetic mean of the ordered face-corner positions.",
    ),
    0x005317F0: (
        "rf_geomod_face_hit_near_boundary",
        "Returns true when a projected hit lies within squared distance 1e-8 of any face boundary edge, making the ray seed ambiguous.",
    ),
    0x00531890: (
        "rf_geomod_point_to_face_edge_distance_squared",
        "Computes squared distance from a point to a face edge's supporting line, with a degenerate-edge endpoint fallback.",
    ),
    0x005324F0: (
        "rf_geomod_component_shell_validate",
        "For each candidate seed face, casts from centroid plus normal times the component L1 extent back along negative normal; an unambiguous class-1 nearest hit accepts the shell.",
    ),
    0x005337E0: (
        "rf_geomod_face_contains_projected_point",
        "Projects a point onto the face's dominant-axis 2D plane and applies odd-even polygon parity to the ordered boundary loop.",
    ),
    0x00535B40: (
        "rf_geomod_face_ray_query_begin",
        "Initializes a finite face-ray query with start, direction, end, owner, nearest-hit state, and classification flags.",
    ),
    0x00535BF0: (
        "rf_geomod_face_ray_query_accumulate",
        "Prunes by segment bounds, intersects a finite polygon, updates the nearest orientation class, and requests a new seed when a positive hit is near an edge.",
    ),
    0x00535F50: (
        "rf_geomod_face_query_segment_bounds_overlap",
        "Tests the current finite query segment against one face's epsilon-expanded AABB.",
    ),
    0x00535F90: (
        "rf_geomod_face_ray_query_class_get",
        "Returns nearest-hit class 1 or 2, coplanar class 3 or 4, and class 2 when no face was hit.",
    ),
    0x00536000: (
        "rf_geomod_face_ray_query_init",
        "Constructs the reusable 60-byte face-ray query context and its hit-position vector.",
    ),
    0x00547F20: (
        "rf_solid_gridded_box_create",
        "Creates a closed box solid with optional subdivisions on each axis, finalizes bounds, and assigns generated planar UVs and room ownership.",
    ),
    0x00555B80: (
        "rf_solid_reverse_all_faces",
        "Reverses every face winding in a solid and rebuilds each face's derived plane geometry.",
    ),
    0x00558BA0: (
        "rf_face_projection_axes_select",
        "Selects the dominant face-normal axis and signed 2D coordinate axes used by projected polygon tests and material mapping.",
    ),
    0x00559540: (
        "rf_vector_rotate_by_matrix3",
        "Replaces a row vector with its product against a row-major 3x3 orientation matrix.",
    ),
    0x00559730: (
        "rf_random_unit_vector_in_local_cone",
        "Samples uniform azimuth and local z in [minimum_dot, 1], then returns the corresponding unit vector around local positive Z.",
    ),
    0x005597C0: (
        "rf_random_unit_vector_in_cone",
        "Builds a basis whose positive Z follows the supplied direction, samples a local cone by minimum dot, and rotates the sample into world space.",
    ),
    0x0055A710: (
        "rf_matrix3_construct",
        "Runs the no-op default constructor for each of the three vector rows in a 3x3 matrix object.",
    ),
    0x005677D0: (
        "rf_random_float_range",
        "Maps RF's unit random sample linearly into the inclusive floating-point interval supplied by the caller.",
    ),
}

GLOBALS = {
    0x006FCCF8: "rf_geomod_create_physical_debris",
    0x006FCCFC: "rf_geomod_detached_bounds_count",
    0x006FDD18: "rf_geomod_debris_work_active_head",
    0x006FDD1C: "rf_geomod_debris_work_active_tail",
    0x006FEF50: "rf_geomod_debris_work_records",
    0x006FF4D0: "rf_geomod_debris_work_free_head",
    0x006FF4D4: "rf_geomod_debris_work_free_tail",
    0x006FF82C: "rf_geomod_debris_split_offset",
    0x006FF838: "rf_geomod_debris_split_orientation",
    0x006FF85C: "rf_geomod_debris_split_jittered_axis",
    0x006FF874: "rf_geomod_debris_recenter_delta",
    0x006FF880: "rf_geomod_debris_split_scratch_init_mask",
}

INSTRUCTION_COMMENTS = {
    0x00484001: "LEA of the stack local is always non-null, so retail always jumps to tail append; the aspect-priority insertion block below is unreachable.",
    0x00484295: "Ten-split budget is initialized once before the active FIFO loop, so this is ten Boolean attempts across the entire subdivision call, not per piece.",
    0x00484318: "Samples the slab normal in a unit-vector cone around the measured major axis with minimum dot 0.95, then builds the slab orientation from that result.",
    0x004844C5: "If all 32 work records are busy, this detached child is destroyed as physical debris only; terrain topology was already committed.",
    0x00484B32: "This 32-entry cap stores detached AABBs only for the subsequent world-object interaction pass; it does not cap extraction or future GeoMod cuts.",
    0x00484BF2: "An empty debris work free list destroys this extracted physical copy. The world Boolean and terrain shell extraction have already committed.",
    0x00532688: "A near-edge ray hit is ambiguous. Reject only this seed and continue with the next component face.",
    0x005326A6: "Only nearest-hit class 1 accepts the smaller component as a consistently closed and outward-oriented shell.",
    0x00535EF8: "Return retry for a positive-distance polygon hit within 1e-4 of an edge; callers choose another ray seed.",
}


def hex_ea(ea):
    return "0x%08X" % ea


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    function_results = []
    for ea, (name, comment) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        named = bool(ida_name.set_name(ea, name, ida_name.SN_FORCE))
        commented = bool(function and ida_funcs.set_func_cmt(function, comment, True))
        function_results.append(
            {
                "address": hex_ea(ea),
                "name": name,
                "function_start": hex_ea(function.start_ea) if function else "",
                "named": named,
                "commented": commented,
                "code_refs": [hex_ea(ref) for ref in idautils.CodeRefsTo(ea, False)],
            }
        )

    global_results = []
    for ea, name in sorted(GLOBALS.items()):
        named = bool(
            ida_name.set_name(ea, name, ida_name.SN_FORCE | ida_name.SN_PUBLIC)
        )
        global_results.append(
            {
                "address": hex_ea(ea),
                "name": name,
                "named": named,
                "resolved": idc.get_name_ea_simple(name) == ea,
            }
        )

    instruction_results = []
    for ea, comment in sorted(INSTRUCTION_COMMENTS.items()):
        instruction_results.append(
            {
                "address": hex_ea(ea),
                "commented": bool(ida_bytes.set_cmt(ea, comment, True)),
                "comment": comment,
            }
        )

    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "functions": function_results,
        "globals": global_results,
        "instruction_comments": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    ida_loader.save_database()
    failed = sum(
        1
        for entry in function_results
        if not entry["function_start"] or not entry["named"] or not entry["commented"]
    )
    failed += sum(
        1 for entry in global_results if not entry["named"] or not entry["resolved"]
    )
    failed += sum(1 for entry in instruction_results if not entry["commented"])
    print(
        "UNREALRED_GEOMOD_DETACHED_SOLID_ANNOTATE functions=%d globals=%d instructions=%d failed=%d"
        % (
            len(function_results),
            len(global_results),
            len(instruction_results),
            failed,
        )
    )
    if failed:
        raise RuntimeError("One or more detached-solid annotations failed.")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
