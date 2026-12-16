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
    0x00484920: (
        "rf_geomod_operation_step",
        "Phase 2 classifies terrain components, extracts each accepted component from the world solid, and recenters the extracted copy before any interaction-AABB or physical-debris capacity check. Presentation failure cannot roll back terrain mutation.",
    ),
    0x0051ADD0: (
        "rf_geomod_component_extract",
        "Copies the labeled component with its face/material data into a new solid while mutating the source world solid: exclusive faces are unlinked and destroyed; shared boundaries are reverse-cloned and relinked. This is geometry extraction, not a model swap.",
    ),
}

INSTRUCTION_COMMENTS = {
    0x00484AE6: "Phase-2 terrain classification runs before any detached-copy presentation policy.",
    0x00484B1E: "Authoritative terrain mutation point: extract label i from rf_world_solid before every capacity or physical-debris check.",
    0x00484B2D: "Recenter and rebuild the exact extracted solid after its source faces have already been removed or boundary-duplicated.",
    0x00484B32: "The 32-entry detached-AABB cap is only for the later world-object interaction pass; extraction has already committed.",
    0x00484BE2: "Physical-debris creation is an optional post-extraction gate and does not control whether terrain may be cut again.",
    0x00484BF2: "Work-record exhaustion destroys only the extracted presentation copy; the world-solid mutation remains committed.",
    0x00484C24: "Pool-exhaustion cleanup deletes the detached copy and loops to the next extracted label; there is no world rollback edge.",
    0x00484CF9: "When physical debris is disabled, RF deletes only the detached copy after terrain extraction.",
    0x00484D26: "Debris subdivision runs after the complete accepted-component extraction loop, never as terrain admission.",
    0x0051B111: "A component boundary shared with retained terrain is cloned with reversed winding rather than replaced by a prefab model.",
    0x0051B137: "Relink the retained/source boundary face between its old room owner and the selected component room.",
    0x0051B14E: "Relink the reverse-cloned boundary counterpart so both resulting solids retain exact face ownership.",
    0x0051B159: "Exclusive component face removal begins by unlinking the original world face from spatial leaves.",
    0x0051B16B: "Remove the exclusive component face from the source solid's intrusive face list.",
    0x0051B174: "Destroy the removed source face after its exact face/material copy has been emitted to the detached solid.",
    0x0051B18A: "Finalize the extracted solid bounds after all labeled source faces have been processed.",
    0x0051B1F4: "Finalize the mutated source world-solid bounds after empty ownership records are removed.",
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
                "function_start": hex_ea(function.start_ea) if function else "",
                "name": name,
                "named": named,
                "commented": commented,
                "code_refs": [hex_ea(ref) for ref in idautils.CodeRefsTo(ea, False)],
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
    failed += sum(1 for entry in instruction_results if not entry["commented"])
    print(
        "UNREALRED_GEOMOD_EXTRACTION_COMMIT_ANNOTATE functions=%d instructions=%d failed=%d sha256=%s"
        % (
            len(function_results),
            len(instruction_results),
            failed,
            executable_sha256,
        )
    )
    if failed:
        raise RuntimeError("One or more extraction-commit annotations failed.")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
