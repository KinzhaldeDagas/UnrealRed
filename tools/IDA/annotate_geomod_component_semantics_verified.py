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
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

FUNCTIONS = {
    0x0040CDF0: (
        "rf_vector_copy",
        "Copies one three-float RF vector into another and returns the caller-provided result object.",
    ),
    0x0040D090: (
        "rf_vector_multiply_scalar",
        "Multiplies a three-float RF vector by one scalar and writes the caller-provided result object.",
    ),
    0x0040D570: (
        "rf_vector_negate",
        "Negates all three components of an RF vector and writes the caller-provided result object.",
    ),
    0x00517CC0: (
        "rf_geomod_terrain_component_face_eligible",
        "Accepts a terrain-connectivity face only when Face+0x28 flag bits 0x08 and 0x04 are clear and the signed portal marker at Face+0x34 is nonpositive.",
    ),
    0x00517D50: (
        "rf_geomod_face_flags_eligible",
        "Accepts a face-metadata block when flag bits 0x08 and 0x04 are both clear; unlike 0x00517CC0, this helper does not test the portal marker.",
    ),
    0x00517D80: (
        "rf_geomod_face_metadata_init",
        "Initializes the 24-byte Face+0x28 metadata block: flags 0x100, zero scratch, -1 indices, portal marker 0, lightmap id -1, and trailing zero.",
    ),
    0x0051B320: (
        "rf_geomod_terrain_components_classify",
        "Labels eligible world faces through shared-vertex incident-face arrays, swaps the first strictly largest label to the final slot, always retains that group as terrain, and shell-validates only smaller groups for extraction.",
    ),
    0x005324F0: (
        "rf_geomod_component_shell_validate",
        "For each candidate seed face, casts from centroid plus face normal times the epsilon-expanded component AABB L1 size back along the negated normal for L1 size plus one RF unit; only an unambiguous nearest-hit class 1 accepts the smaller shell.",
    ),
    0x00547340: (
        "rf_level_geometry_serialize",
        "Serializes level geometry, including each face's lightmap id at Face+0x36 separately from its signed portal marker at Face+0x34 and masked flags at Face+0x28.",
    ),
}

COMMENT_ONLY_FUNCTIONS = {
    0x00550950: (
        "Builds lightmap-facing geometry by matching Face+0x36 against the active lightmap descriptor while separately filtering the signed portal marker at Face+0x34. This cross-verifies that the two halfwords have different semantics."
    ),
}

INSTRUCTION_COMMENTS = {
    0x00517CDE: "Sign-extend Face+0x34's low word. Serialization and lightmap consumers identify this as the portal marker; values <= 0 remain terrain-component eligible.",
    0x0051B564: "Mark this shared vertex visited globally for the classification pass.",
    0x0051B56E: "Traverse the vertex's complete incident-face array; RF connectivity is shared-vertex based, not reciprocal-edge based.",
    0x0051B601: "A component replaces the retained candidate only when its face count is strictly greater, so the first discovered component wins ties.",
    0x0051B647: "Move the first-largest label to the final component slot before admission processing.",
    0x0051B682: "Swap the previous final label to the retained label during largest-component relabeling.",
    0x0051B698: "Swap the retained largest label to the final label; the following loop always removes this label from extraction candidates.",
    0x0051B6C1: "The final label is the retained largest terrain group and is rejected from detached extraction without running the shell validator.",
    0x0051B6D9: "Only a smaller component reaches RF's outside-to-face shell validator.",
    0x005325B7: "Scale the seed face normal by the epsilon-expanded component AABB L1 size.",
    0x005325D7: "Add the scaled face normal to the face centroid to place the ray origin outside the candidate shell.",
    0x005325EE: "Negate the seed face normal for the outside-to-inside ray direction.",
    0x00532608: "Extend the finite ray by exactly 1.0 RF unit beyond the component AABB L1 size.",
    0x00532688: "A positive hit within squared supporting-line distance 1e-8 of an edge invalidates only this seed; validation retries the next component face.",
    0x005326A6: "Only query class 1 accepts the smaller component shell.",
    0x00533888: "Begin RF's asymmetric odd-even crossing test in the signed dominant-axis projection.",
    0x00535EF8: "Return the near-edge retry signal for a positive-distance polygon hit.",
    0x00547B76: "Serialize signed Face+0x36 as the lightmap descriptor/id halfword.",
    0x00547BA9: "Serialize signed Face+0x34 as the portal-marker halfword before writing masked face flags.",
    0x00551709: "Filter the signed Face+0x34 portal marker independently of lightmap-id matching.",
    0x00551749: "Read signed Face+0x36 for lightmap descriptor/id matching.",
}


def hex_ea(ea):
    return "0x%08X" % ea


def require_function(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing function at %s" % hex_ea(ea))
    return function


def set_function_comment(function, comment):
    if ida_funcs.get_func_cmt(function, True) != comment:
        if not ida_funcs.set_func_cmt(function, comment, True):
            raise RuntimeError("Failed to comment %s" % hex_ea(function.start_ea))
    if ida_funcs.get_func_cmt(function, True) != comment:
        raise RuntimeError("Function comment did not persist at %s" % hex_ea(function.start_ea))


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
        function = require_function(ea)
        if ida_funcs.get_func_name(ea) != name:
            if not ida_name.set_name(
                ea, name, ida_name.SN_FORCE | ida_name.SN_NOWARN
            ):
                raise RuntimeError("Failed to name %s as %s" % (hex_ea(ea), name))
        if ida_funcs.get_func_name(ea) != name:
            raise RuntimeError("Function name did not persist at %s" % hex_ea(ea))
        set_function_comment(function, comment)
        function_results.append(
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "comment": ida_funcs.get_func_cmt(function, True),
            }
        )

    comment_only_results = []
    for ea, comment in sorted(COMMENT_ONLY_FUNCTIONS.items()):
        function = require_function(ea)
        set_function_comment(function, comment)
        comment_only_results.append(
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "comment": ida_funcs.get_func_cmt(function, True),
            }
        )

    instruction_results = []
    for ea, comment in sorted(INSTRUCTION_COMMENTS.items()):
        if ida_bytes.get_cmt(ea, True) != comment:
            if not ida_bytes.set_cmt(ea, comment, True):
                raise RuntimeError("Failed to comment instruction %s" % hex_ea(ea))
        if ida_bytes.get_cmt(ea, True) != comment:
            raise RuntimeError("Instruction comment did not persist at %s" % hex_ea(ea))
        instruction_results.append(
            {
                "address": hex_ea(ea),
                "comment": ida_bytes.get_cmt(ea, True),
            }
        )

    ida_loader.save_database()
    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "functions": function_results,
        "comment_only_functions": comment_only_results,
        "instruction_comments": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_GEOMOD_COMPONENT_ANNOTATIONS functions=%d comment_only=%d instructions=%d sha256=%s"
        % (
            len(function_results),
            len(comment_only_results),
            len(instruction_results),
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
