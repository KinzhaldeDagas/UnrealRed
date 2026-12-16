"""Hash-locked RF ambient-sound loader and runtime admission probe."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_name
import ida_nalt
import ida_segment
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

DIRECT_TARGETS = {
    "replicator_is_armed": 0x0040D0F0,
    "ambient_record_create": 0x00475830,
    "ambient_records_update": 0x00475A50,
    "ambient_find_by_uid": 0x00475C60,
    "ambient_disable_by_uid": 0x00475CA0,
    "ambient_enable_by_uid": 0x00475CE0,
    "rfl_ambient_section_load": 0x0047E990,
    "positioned_voice_update": 0x005684D0,
    "ambient_sound_register": 0x00568780,
    "ambient_voice_start": 0x005687C0,
    "ambient_voice_set_gain": 0x00568880,
    "ambient_voice_set_position": 0x005688D0,
    "listener_and_instances_update": 0x00568D20,
    "sound_level_shutdown": 0x00569140,
    "replicator_arm_milliseconds": 0x0055EF80,
    "replicator_reset": 0x0055F020,
    "replicator_has_elapsed": 0x0055F040,
}

AMBIENT_POOL_BASE = 0x01808968
AMBIENT_POOL_SLOT_COUNT = 25
AMBIENT_POOL_STRIDE = 24


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:250000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    if not function:
        return []
    result = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        result.append({
            "address": hex_ea(ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
            "operands": [
                {
                    "type": idc.get_operand_type(ea, index),
                    "value": hex_ea(idc.get_operand_value(ea, index)),
                }
                for index in range(4)
                if idc.get_operand_type(ea, index) != 0
            ],
        })
    return result


def function_references(target_ea, incoming):
    result = []
    seen = set()
    if incoming:
        references = idautils.CodeRefsTo(target_ea, False)
    else:
        references = [
            reference
            for ea in idautils.FuncItems(target_ea)
            for reference in idautils.CodeRefsFrom(ea, False)
        ]
    for reference_ea in references:
        function = ida_funcs.get_func(reference_ea)
        if not function or function.start_ea in seen:
            continue
        seen.add(function.start_ea)
        result.append({
            "reference": hex_ea(reference_ea),
            "function_start": hex_ea(function.start_ea),
            "function_name": ida_funcs.get_func_name(function.start_ea),
        })
    return result


def data_references(function):
    result = []
    seen = set()
    for ea in idautils.FuncItems(function.start_ea):
        for reference_ea in idautils.DataRefsFrom(ea):
            if reference_ea in seen:
                continue
            seen.add(reference_ea)
            segment = ida_segment.getseg(reference_ea)
            result.append({
                "address": hex_ea(reference_ea),
                "name": ida_name.get_name(reference_ea) or "",
                "segment": ida_segment.get_segm_name(segment) if segment else "",
            })
    return result


def data_xrefs(ea):
    result = []
    for xref in idautils.XrefsTo(ea, 0):
        function = ida_funcs.get_func(xref.frm)
        result.append({
            "reference": hex_ea(xref.frm),
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "instruction": ida_lines.tag_remove(idc.generate_disasm_line(xref.frm, 0) or ""),
        })
    return result


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % executable_sha256)

    targets = {}
    for label, address in DIRECT_TARGETS.items():
        function = ida_funcs.get_func(address)
        if not function or function.start_ea != address:
            raise RuntimeError("Missing expected function at %s" % hex_ea(address))
        targets[label] = {
            "address": hex_ea(address),
            "name": ida_funcs.get_func_name(address),
            "comment": ida_funcs.get_func_cmt(function, True) or "",
            "prototype": idc.get_type(address) or "",
            "pseudocode": decompile(address),
            "disassembly": disassembly(function),
            "callers": function_references(address, True),
            "callees": function_references(address, False),
            "data_references": data_references(function),
        }

    neighborhood = []
    for function_ea in idautils.Functions(0x00568000, 0x00569200):
        function = ida_funcs.get_func(function_ea)
        neighborhood.append({
            "address": hex_ea(function_ea),
            "name": ida_funcs.get_func_name(function_ea),
            "comment": ida_funcs.get_func_cmt(function, True) or "",
            "prototype": idc.get_type(function_ea) or "",
            "pseudocode": decompile(function_ea),
            "callers": function_references(function_ea, True),
        })

    ambient_owner_neighborhood = []
    for function_ea in idautils.Functions(0x00475700, 0x00475E00):
        function = ida_funcs.get_func(function_ea)
        ambient_owner_neighborhood.append({
            "address": hex_ea(function_ea),
            "name": ida_funcs.get_func_name(function_ea),
            "comment": ida_funcs.get_func_cmt(function, True) or "",
            "prototype": idc.get_type(function_ea) or "",
            "pseudocode": decompile(function_ea),
            "disassembly": disassembly(function),
            "callers": function_references(function_ea, True),
            "callees": function_references(function_ea, False),
            "data_references": data_references(function),
        })

    pool_xrefs = {}
    for offset in range(0, AMBIENT_POOL_STRIDE, 4):
        address = AMBIENT_POOL_BASE + offset
        refs = data_xrefs(address)
        if refs:
            pool_xrefs[hex_ea(address)] = refs

    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "rfl_section_type": "0x00000500",
        "ambient_pool": {
            "base": hex_ea(AMBIENT_POOL_BASE),
            "slot_count": AMBIENT_POOL_SLOT_COUNT,
            "stride": AMBIENT_POOL_STRIDE,
            "first_slot_xrefs": pool_xrefs,
        },
        "targets": targets,
        "ambient_owner_neighborhood": ambient_owner_neighborhood,
        "sound_runtime_neighborhood": neighborhood,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_AMBIENT_AUDIO_PROBE targets=%d owner_neighborhood=%d sound_neighborhood=%d sha256=%s"
        % (
            len(targets),
            len(ambient_owner_neighborhood),
            len(neighborhood),
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
