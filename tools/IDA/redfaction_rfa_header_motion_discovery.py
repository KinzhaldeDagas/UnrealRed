"""Read-only RF.i64 discovery probe for RFA header-motion fields.

The database is marked DBFL_TEMP before results are emitted so IDA removes its
temporary unpacked sidecars and does not repack the source .i64 on qexit.
"""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_loader
import ida_nalt
import ida_segment
import idautils
import idc


RFA_FUNCTION_WINDOW = (0x005B9800, 0x005BC000)
HEADER_ACCESSOR_WINDOW = (0x005BB300, 0x005BB510)
RFA_SIGNATURE = 0x46564D56
UNDEFINED_HEADER_ACCESSORS = {
    "total_translation_rate": 0x005BB3C0,
    "total_rotation_for_seconds": 0x005BB430,
    "register_preloaded_animation_buffer": 0x005BB4C0,
}
EPHEMERAL_FUNCTION_RANGES = {
    "total_translation_rate": (0x005BB3C0, 0x005BB422),
    "total_rotation_for_seconds": (0x005BB430, 0x005BB4B2),
    "register_preloaded_animation_buffer": (0x005BB4C0, 0x005BB50C),
}
SUPPORT_TARGETS = {
    "rfa_registry_entry_to_buffer": 0x005BA510,
    "rfa_runtime_track_weight": 0x005BA560,
    "rfa_runtime_rotation_sample": 0x005BA660,
    "rfa_runtime_position_sample": 0x005BA970,
    "rfa_runtime_morph_sample": 0x005BAC50,
    "rfa_start_tick": 0x005BB380,
    "rfa_end_tick": 0x005BB3A0,
    "rfa_file_load": 0x005BB510,
    "character_pose_evaluate": 0x00585FD0,
    "character_animation_advance": 0x00586890,
    "quaternion_interpolate": 0x00583D20,
    "quaternion_normalize": 0x005832E0,
}
TIME_CONSTANTS = {
    "ticks_per_frame": 0x00641668,
    "frames_per_second": 0x00631128,
}


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        while True:
            chunk = source.read(1024 * 1024)
            if not chunk:
                break
            digest.update(chunk)
    return digest.hexdigest()


def clean_line(value):
    return ida_lines.tag_remove(value or "")


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:500000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return None
    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        callers.append(
            {
                "call_site": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea) if caller else None,
                "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else None,
            }
        )
    callees = []
    for item_ea in idautils.FuncItems(function.start_ea):
        if idc.print_insn_mnem(item_ea).casefold() != "call":
            continue
        target_ea = idc.get_operand_value(item_ea, 0)
        target = ida_funcs.get_func(target_ea)
        callees.append(
            {
                "call_site": hex_ea(item_ea),
                "function_start": hex_ea(target.start_ea) if target else hex_ea(target_ea),
                "function_name": ida_funcs.get_func_name(target.start_ea) if target else None,
            }
        )
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": callers,
        "callees": callees,
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "bytes": (ida_bytes.get_bytes(item_ea, ida_bytes.get_item_size(item_ea)) or b"").hex(),
                "text": clean_line(idc.generate_disasm_line(item_ea, 0)),
                "operands": [
                    {
                        "text": idc.print_operand(item_ea, operand_index),
                        "type": idc.get_operand_type(item_ea, operand_index),
                        "value": hex_ea(idc.get_operand_value(item_ea, operand_index)),
                    }
                    for operand_index in range(3)
                    if idc.get_operand_type(item_ea, operand_index)
                ],
            }
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
    }


def linear_disassembly(start_ea, end_ea):
    records = []
    item_ea = ida_bytes.next_head(start_ea - 1, end_ea)
    while item_ea != idc.BADADDR and item_ea < end_ea:
        records.append(
            {
                "address": hex_ea(item_ea),
                "bytes": (ida_bytes.get_bytes(item_ea, ida_bytes.get_item_size(item_ea)) or b"").hex(),
                "function_start": (
                    hex_ea(ida_funcs.get_func(item_ea).start_ea)
                    if ida_funcs.get_func(item_ea)
                    else None
                ),
                "text": clean_line(idc.generate_disasm_line(item_ea, 0)),
            }
        )
        item_ea = ida_bytes.next_head(item_ea, end_ea)
    return records


def string_xrefs():
    records = []
    for item in idautils.Strings():
        value = str(item)
        lower = value.casefold()
        if ".rfa" not in lower and "mvf" not in lower and "animation" not in lower:
            continue
        xrefs = []
        for reference in idautils.XrefsTo(item.ea, False):
            function = ida_funcs.get_func(reference.frm)
            xrefs.append(
                {
                    "from": hex_ea(reference.frm),
                    "function_start": hex_ea(function.start_ea) if function else None,
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else None,
                }
            )
        records.append({"address": hex_ea(item.ea), "value": value, "xrefs": xrefs})
    return records


def signature_uses():
    records = []
    for function_ea in idautils.Functions():
        for item_ea in idautils.FuncItems(function_ea):
            for operand_index in range(3):
                operand_type = idc.get_operand_type(item_ea, operand_index)
                if operand_type and idc.get_operand_value(item_ea, operand_index) == RFA_SIGNATURE:
                    records.append(
                        {
                            "address": hex_ea(item_ea),
                            "function_start": hex_ea(function_ea),
                            "function_name": ida_funcs.get_func_name(function_ea),
                            "operand": operand_index,
                            "text": clean_line(idc.generate_disasm_line(item_ea, 0)),
                        }
                    )
    return records


def read_double(address):
    raw = ida_bytes.get_bytes(address, 8)
    if raw is None or len(raw) != 8:
        raise RuntimeError("Unable to read double at %s" % hex_ea(address))
    import struct

    return struct.unpack("<d", raw)[0]


def undefined_accessor_record(address):
    xrefs = []
    caller_functions = {}
    for reference in idautils.XrefsTo(address, False):
        caller = ida_funcs.get_func(reference.frm)
        xrefs.append(
            {
                "from": hex_ea(reference.frm),
                "type": reference.type,
                "function_start": hex_ea(caller.start_ea) if caller else None,
                "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else None,
                "text": clean_line(idc.generate_disasm_line(reference.frm, 0)),
            }
        )
        if caller:
            caller_functions[caller.start_ea] = function_record(caller.start_ea)
    return {
        "address": hex_ea(address),
        "xrefs": xrefs,
        "caller_functions": [caller_functions[key] for key in sorted(caller_functions)],
    }


def materialize_ephemeral_functions():
    records = {}
    for name, (start_ea, end_ea) in EPHEMERAL_FUNCTION_RANGES.items():
        existing = ida_funcs.get_func(start_ea)
        added = False
        if not existing:
            added = bool(ida_funcs.add_func(start_ea, end_ea))
        current = ida_funcs.get_func(start_ea)
        records[name] = {
            "start": hex_ea(start_ea),
            "requested_end": hex_ea(end_ea),
            "added_to_temporary_database": added,
            "resolved_function_start": hex_ea(current.start_ea) if current else None,
            "resolved_function_end": hex_ea(current.end_ea) if current else None,
        }
    ida_auto.auto_wait()
    return records


def all_operand_references(addresses):
    address_set = set(addresses)
    records = {hex_ea(address): [] for address in addresses}
    for segment_ea in idautils.Segments():
        segment = ida_segment.getseg(segment_ea)
        if not segment:
            continue
        for item_ea in idautils.Heads(segment.start_ea, segment.end_ea):
            for operand_index in range(3):
                operand_type = idc.get_operand_type(item_ea, operand_index)
                if not operand_type:
                    continue
                operand_value = idc.get_operand_value(item_ea, operand_index)
                if operand_value not in address_set:
                    continue
                function = ida_funcs.get_func(item_ea)
                records[hex_ea(operand_value)].append(
                    {
                        "address": hex_ea(item_ea),
                        "function_start": hex_ea(function.start_ea) if function else None,
                        "function_name": ida_funcs.get_func_name(function.start_ea) if function else None,
                        "operand": operand_index,
                        "operand_type": operand_type,
                        "text": clean_line(idc.generate_disasm_line(item_ea, 0)),
                    }
                )
    return records


def raw_pointer_occurrences(addresses):
    import struct

    records = {hex_ea(address): [] for address in addresses}
    for segment_ea in idautils.Segments():
        segment = ida_segment.getseg(segment_ea)
        if not segment:
            continue
        raw = ida_bytes.get_bytes(segment.start_ea, segment.end_ea - segment.start_ea)
        if not raw:
            continue
        for address in addresses:
            needle = struct.pack("<I", address)
            cursor = 0
            while True:
                offset = raw.find(needle, cursor)
                if offset < 0:
                    break
                occurrence_ea = segment.start_ea + offset
                records[hex_ea(address)].append(
                    {
                        "address": hex_ea(occurrence_ea),
                        "segment": ida_segment.get_segm_name(segment),
                        "is_head": ida_bytes.is_head(ida_bytes.get_full_flags(occurrence_ea)),
                        "is_code": ida_bytes.is_code(ida_bytes.get_full_flags(occurrence_ea)),
                    }
                )
                cursor = offset + 1
    return records


def raw_relative_branch_occurrences(addresses):
    import struct

    address_set = set(addresses)
    records = {hex_ea(address): [] for address in addresses}
    for segment_ea in idautils.Segments():
        segment = ida_segment.getseg(segment_ea)
        if not segment or not (segment.perm & ida_segment.SEGPERM_EXEC):
            continue
        raw = ida_bytes.get_bytes(segment.start_ea, segment.end_ea - segment.start_ea)
        if not raw:
            continue
        for offset in range(max(len(raw) - 4, 0)):
            opcode = raw[offset]
            if opcode not in (0xE8, 0xE9):
                continue
            displacement = struct.unpack_from("<i", raw, offset + 1)[0]
            branch_ea = segment.start_ea + offset
            target_ea = (branch_ea + 5 + displacement) & 0xFFFFFFFF
            if target_ea not in address_set:
                continue
            records[hex_ea(target_ea)].append(
                {
                    "address": hex_ea(branch_ea),
                    "opcode": "call_rel32" if opcode == 0xE8 else "jump_rel32",
                    "is_head": ida_bytes.is_head(ida_bytes.get_full_flags(branch_ea)),
                    "text": clean_line(idc.generate_disasm_line(branch_ea, 0)),
                }
            )
    return records


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected output report path")
    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)

    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)
    ephemeral_definitions = materialize_ephemeral_functions()

    idb_path = idc.get_idb_path()
    window_functions = []
    for function_ea in idautils.Functions(*RFA_FUNCTION_WINDOW):
        window_functions.append(function_record(function_ea))

    report = {
        "probe_kind": "read_only_rfa_header_motion_dataflow",
        "idb_path": idb_path,
        "idb_sha256": sha256_file(idb_path),
        "input_path": ida_nalt.get_input_file_path(),
        "input_md5": ida_nalt.retrieve_input_file_md5().hex(),
        "function_window": [hex_ea(value) for value in RFA_FUNCTION_WINDOW],
        "header_accessor_window": [hex_ea(value) for value in HEADER_ACCESSOR_WINDOW],
        "header_accessor_disassembly": linear_disassembly(*HEADER_ACCESSOR_WINDOW),
        "undefined_header_accessors": {
            name: undefined_accessor_record(address)
            for name, address in UNDEFINED_HEADER_ACCESSORS.items()
        },
        "ephemeral_function_definitions": ephemeral_definitions,
        "materialized_header_accessor_functions": {
            name: function_record(address)
            for name, address in UNDEFINED_HEADER_ACCESSORS.items()
        },
        "support_targets": {
            name: function_record(address) for name, address in SUPPORT_TARGETS.items()
        },
        "whole_image_operand_references": all_operand_references(
            list(UNDEFINED_HEADER_ACCESSORS.values())
        ),
        "whole_image_raw_pointer_occurrences": raw_pointer_occurrences(
            list(UNDEFINED_HEADER_ACCESSORS.values())
        ),
        "whole_image_raw_relative_branch_occurrences": raw_relative_branch_occurrences(
            list(UNDEFINED_HEADER_ACCESSORS.values())
        ),
        "time_constants": {
            name: {"address": hex_ea(address), "double": read_double(address)}
            for name, address in TIME_CONSTANTS.items()
        },
        "verified_header_layout": {
            "signature": "+0x00 uint32 (not validated by sub_5BB510)",
            "version": "+0x04 uint32 (read by morph sampler)",
            "position_reduction": "+0x08 float (no runtime read found)",
            "rotation_reduction": "+0x0C float (no runtime read found)",
            "start_tick": "+0x10 uint32",
            "end_tick": "+0x14 uint32",
            "bone_count": "+0x18 uint32 (not read by retail samplers)",
            "morph_vertex_count": "+0x1C uint32",
            "morph_key_count": "+0x20 uint32",
            "ramp_in_ticks": "+0x24 uint32",
            "ramp_out_ticks": "+0x28 uint32",
            "total_rotation": "+0x2C float[4]",
            "total_translation": "+0x3C float[3]",
            "morph_vertex_offset": "+0x48 uint32",
            "morph_key_offset": "+0x4C uint32",
            "bone_track_offsets": "+0x50 uint32[bone_count]",
        },
        "verified_loader_contract": {
            "function": "sub_5BB510 at 0x005BB510",
            "registry_entry_buffer": "+0x78",
            "registry_entry_byte_count": "+0x68",
            "behavior": "reads the complete .rfa byte stream into one allocation without parsing, rebasing, signature validation, version validation, or reduction-field conversion",
            "lazy_accessor": "sub_5BA510 at 0x005BA510 loads on first use and returns registry_entry+0x78",
        },
        "verified_runtime_buffer_consumers": {
            "0x005BA560": ["+0x10", "+0x14", "+0x24", "+0x28", "+0x50+4*bone"],
            "0x005BA660": ["+0x50+4*bone", "rotation track payload"],
            "0x005BA970": ["+0x50+4*bone", "position track payload"],
            "0x005BAC50": ["+0x04", "+0x1C", "+0x20", "+0x48", "+0x4C", "morph payload"],
            "0x005BB350": ["+0x1C"],
            "0x005BB380": ["+0x10"],
            "0x005BB3A0": ["+0x14"],
            "0x005BB3C0": ["+0x10", "+0x14", "+0x3C"],
            "0x005BB430": ["+0x10", "+0x14", "+0x2C"],
        },
        "verified_total_translation_helper": {
            "function": "0x005BB3C0 (temporarily materialized only for decompilation)",
            "formula": "out = header.total_translation * (4800.0 / (end_tick - start_tick))",
            "meaning": "clip-average translation rate in source units per second; it does not accept a sample time",
            "guards": "none for zero duration",
            "whole_image_callers": 0,
        },
        "verified_total_rotation_helper": {
            "function": "0x005BB430 (temporarily materialized only for decompilation)",
            "formula": "out = Normalize(RFQuatInterpolate(Identity, header.total_rotation, seconds * 4800.0 / (end_tick - start_tick)))",
            "alpha_wrapping": "rf_quaternion_interpolate adds 1 while alpha<0 and subtracts 1 while alpha>1; exact alpha 0 and 1 remain endpoints",
            "guards": "none for zero duration",
            "whole_image_callers": 0,
        },
        "verified_runtime_time_contract": {
            "advance_function": "0x00586890",
            "delta_ticks": "trunc(delta_seconds * 30.0 * 160.0)",
            "cyclic": "weighted normalized phase wraps while phase>=1, then each cyclic record samples start+floor((end-start)*phase), a half-open interval",
            "ordinary": "adds delta ticks; at time>=end an ordinary record retires at end, while the designated hold-last record freezes at exact end",
            "pose_function": "0x00585FD0 samples only per-bone tracks at each record's integer tick and never calls either header-total helper",
        },
        "verified_negative_findings": {
            "position_reduction": "No +0x08 read exists in the complete sub_5BA510 direct-consumer set; position keys are consumed as stored floats.",
            "rotation_reduction": "No +0x0C read exists in the complete sub_5BA510 direct-consumer set; packed quaternion keys are consumed directly.",
            "total_helper_references": "Whole-image decoded-operand, raw rel32 call/jump, and raw-dword scans find no references to 0x005BB3C0 or 0x005BB430.",
            "root_ownership": "The parentless-bone branch of 0x00585FD0 contains no header-total read or call. The totals are neither root-only nor all-bone runtime motion in this executable; they are unused helper inputs.",
            "computed_call_caveat": "A deliberately computed indirect target cannot be disproved statically, but neither helper address occurs as code operand or mapped data pointer and no dispatch table owns it.",
        },
        "signature_uses": signature_uses(),
        "strings": string_xrefs(),
        "functions": window_functions,
    }
    with open(output_path, "w", encoding="utf-8") as output_file:
        json.dump(report, output_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_IDA_RFA_HEADER_MOTION functions=%d signature_uses=%d strings=%d"
        % (len(window_functions), len(report["signature_uses"]), len(report["strings"]))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
