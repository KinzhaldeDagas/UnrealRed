"""Persist the verified retail material/pass-alpha RGB8 boundary into RF.i64."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_idp
import ida_loader
import ida_nalt
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [material-alpha-byte-20260903]"
FUNCTIONS = {
    0x00567830: {
        "name": "rf_round_nonnegative_float_to_int",
        "end": 0x00567843,
        "body_sha256": "757bae15adaf20255f2713dd6e3b6e21b967a5f403b0087bed70b6878aea35a0",
        "comment": (
            MARKER
            + ": Converts every nonnegative material-pass alpha to its retail byte "
              "by adding 0.5 and truncating toward zero. Mesh submission supplies "
              "values already bounded to the representable 0..255 interval."
        ),
    },
    0x005D78B0: {
        "name": "rf_d3d8_submit_mesh_faces",
        "end": 0x005D8CAB,
        "body_sha256": "0830ad6ab23c439cf872da3fc4e9f77f3d15b5d56a9e7aa9821ec51d35bd6eba",
        "comment": (
            MARKER
            + ": Evaluates the clamped material alpha once per face, then rounds "
              "each effective pass alpha to RGB8. Type 0 and type 2 use "
              "round(alpha*255); type 1 independently rounds alpha*255*(1-crossfade) "
              "and alpha*255*crossfade. The specular pass uses round(alpha*255), "
              "while reflection uses round(reflection_amount*alpha*255)."
        ),
    },
}

INSTRUCTIONS = {
    0x00567836: (
        "dc05b80f6300",
        "Adds 0.5 before the shared truncation helper, implementing nearest-integer rounding for nonnegative alpha.",
    ),
    0x0056783C: (
        "e8bfe60900",
        "Truncates the biased nonnegative value toward zero to complete byte rounding.",
    ),
    0x005D817A: (
        "e8f115ffff",
        "Evaluates and clamps the face material alpha once before dispatching its base and auxiliary passes.",
    ),
    0x005D8291: (
        "e89af5f8ff",
        "Rounds the type-0 base-pass alpha*255 to the submitted render-color alpha byte.",
    ),
    0x005D84B2: (
        "e879f3f8ff",
        "Rounds the type-1 slot-0 pass alpha*255*(1-crossfade) independently.",
    ),
    0x005D874D: (
        "e8def0f8ff",
        "Rounds the type-1 slot-1 pass alpha*255*crossfade independently.",
    ),
    0x005D8A21: (
        "e80aeef8ff",
        "Rounds the untextured type-2 base-pass alpha*255 to the submitted render-color alpha byte.",
    ),
    0x005D8B4E: (
        "e8ddecf8ff",
        "Rounds the separate specular pass's common material alpha*255.",
    ),
    0x005D8C3E: (
        "e8edebf8ff",
        "Rounds reflection_amount*material_alpha*255 for the separate reflection pass.",
    ),
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_hash(start, end):
    return hashlib.sha256(ida_bytes.get_bytes(start, end - start) or b"").hexdigest()


def patched_addresses():
    result = []

    def visitor(ea, _file_position, _original_value, _patched_value):
        result.append("0x%08X" % ea)
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return result


def merge_verified_comment(existing, required):
    if required in (existing or ""):
        return existing or ""
    return (existing + "\n" if existing else "") + required


def main():
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch")
    if patched_addresses():
        raise RuntimeError("RF.i64 contains patched bytes")

    function_report = []
    for ea, update in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea or function.end_ea != update["end"]:
            raise RuntimeError("Function boundary mismatch at 0x%08X" % ea)
        if ida_funcs.get_func_name(ea) != update["name"]:
            raise RuntimeError("Function name mismatch at 0x%08X" % ea)
        if body_hash(ea, update["end"]) != update["body_sha256"]:
            raise RuntimeError("Function body mismatch at 0x%08X" % ea)
        before_comment = ida_funcs.get_func_cmt(function, True) or ""
        merged_comment = merge_verified_comment(before_comment, update["comment"])
        if merged_comment != before_comment and not ida_funcs.set_func_cmt(
                function, merged_comment, True):
            raise RuntimeError("Failed to update function comment at 0x%08X" % ea)
        function_report.append(
            {
                "address": "0x%08X" % ea,
                "name": ida_funcs.get_func_name(ea),
                "body_sha256": body_hash(ea, update["end"]),
                "before_comment": before_comment,
                "comment": ida_funcs.get_func_cmt(function, True) or "",
            }
        )

    instruction_report = []
    for ea, (expected_bytes, summary) in sorted(INSTRUCTIONS.items()):
        actual = ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b""
        if actual.hex() != expected_bytes:
            raise RuntimeError("Instruction bytes mismatch at 0x%08X" % ea)
        required_comment = MARKER + ": " + summary
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        merged_comment = merge_verified_comment(before_comment, required_comment)
        if merged_comment != before_comment and not ida_bytes.set_cmt(
                ea, merged_comment, True):
            raise RuntimeError("Failed to update instruction comment at 0x%08X" % ea)
        instruction_report.append(
            {
                "address": "0x%08X" % ea,
                "bytes": expected_bytes,
                "before_comment": before_comment,
                "comment": ida_bytes.get_cmt(ea, True) or "",
            }
        )

    for ea, update in FUNCTIONS.items():
        function = ida_funcs.get_func(ea)
        if update["comment"] not in (ida_funcs.get_func_cmt(function, True) or ""):
            raise RuntimeError("Function comment readback failed at 0x%08X" % ea)
    for ea, (_, summary) in INSTRUCTIONS.items():
        if (MARKER + ": " + summary) not in (ida_bytes.get_cmt(ea, True) or ""):
            raise RuntimeError("Instruction comment readback failed at 0x%08X" % ea)
    if patched_addresses():
        raise RuntimeError("Database gained patched bytes")
    if not ida_loader.save_database(None, 0):
        raise RuntimeError("IDA save failed")

    report = {
        "database": idc.get_idb_path(),
        "database_saved": True,
        "input_sha256": input_sha,
        "failure_count": 0,
        "patched_bytes_before": [],
        "patched_bytes_after": patched_addresses(),
        "functions": function_report,
        "instructions": instruction_report,
    }
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_MATERIAL_ALPHA_BYTE_ANNOTATED functions=%d instructions=%d failures=0"
        % (len(FUNCTIONS), len(INSTRUCTIONS))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
