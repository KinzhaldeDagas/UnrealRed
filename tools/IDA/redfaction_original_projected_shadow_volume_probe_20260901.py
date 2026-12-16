"""Read-only RF.i64 evidence probe for the projected-shadow source volume."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_idp
import ida_lines
import ida_loader
import ida_nalt
import idautils
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
PROJECTED_SHADOW_BUILDER = 0x00512FD0


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def instruction_record(ea):
    size = ida_bytes.get_item_size(ea)
    return {
        "address": hex_ea(ea),
        "bytes": (ida_bytes.get_bytes(ea, size) or b"").hex(),
        "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected output JSON path")

    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)

    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    function = ida_funcs.get_func(PROJECTED_SHADOW_BUILDER)
    if not function or function.start_ea != PROJECTED_SHADOW_BUILDER:
        raise RuntimeError("Projected-shadow builder is not a recognized function")

    function_bytes = ida_bytes.get_bytes(
        function.start_ea,
        function.end_ea - function.start_ea,
    ) or b""
    pseudocode = str(ida_hexrays.decompile(PROJECTED_SHADOW_BUILDER))
    required_fragments = [
        "* 3.0 +",
        "* 2.5",
        " < 8",
    ]
    missing_fragments = [
        fragment for fragment in required_fragments if fragment not in pseudocode
    ]
    if missing_fragments:
        raise RuntimeError(
            "Required projected-shadow evidence is absent: %s"
            % ", ".join(missing_fragments)
        )

    disassembly = [
        instruction_record(ea)
        for ea in idautils.FuncItems(function.start_ea)
    ]
    multiplier_instructions = [
        record
        for record in disassembly
        if "3.0" in record["text"] or "2.5" in record["text"]
    ]

    report = {
        "database_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "function": {
            "start": hex_ea(function.start_ea),
            "end": hex_ea(function.end_ea),
            "name": ida_funcs.get_func_name(function.start_ea),
            "body_sha256": hashlib.sha256(function_bytes).hexdigest(),
            "repeatable_comment": ida_funcs.get_func_cmt(function, True) or "",
            "pseudocode": pseudocode,
            "multiplier_instructions": multiplier_instructions,
        },
        "verified_contract": {
            "source_root_upward_extent_radii": 3.0,
            "source_root_downward_extent_radii": 2.5,
            "per_frame_projector_cap": 8,
        },
    }

    with open(output_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_IDA_ORIGINAL_PROJECTED_SHADOW_VOLUME "
        "builder=%s up=3.0 down=2.5 cap=8"
        % hex_ea(function.start_ea)
    )
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
