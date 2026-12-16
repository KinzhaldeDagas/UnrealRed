import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_ua
import idautils
import idc


COMMON_OBJECT_COLLISION_RADIUS_OFFSET = 0x180
PHYSICS_STATE_COLLISION_RADIUS_OFFSET = 0xF8
SETUP_COLLISION_RADIUS_OFFSET = 0x84
KNOWN_TARGETS = {
    "common_object_create": 0x004B7E00,
    "entity_create": 0x0042CB80,
    "physics_state_initialize_from_setup": 0x004D7580,
    "physics_state_copy_setup": 0x004D7A00,
    "projectile_create": 0x0050EBB0,
    "projectile_radius_target_selection": 0x0050DDA0,
    "projectile_common_object_penetration": 0x00511D90,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:150000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        while True:
            block = source.read(1024 * 1024)
            if not block:
                break
            digest.update(block)
    return digest.hexdigest()


def instruction_operands(ea):
    instruction = ida_ua.insn_t()
    if ida_ua.decode_insn(instruction, ea) <= 0:
        return []
    operands = []
    for index in range(8):
        operand = instruction.ops[index]
        if operand.type == ida_ua.o_void:
            break
        displacement = None
        if operand.type == ida_ua.o_displ:
            displacement = operand.addr & 0xFFFFFFFF
        operands.append({
            "index": index,
            "type": int(operand.type),
            "displacement": displacement,
            "value": int(idc.get_operand_value(ea, index)),
            "text": idc.print_operand(ea, index) or "",
        })
    return operands


def function_callers(function_ea):
    callers = []
    for reference in idautils.CodeRefsTo(function_ea, False):
        caller = ida_funcs.get_func(reference)
        callers.append({
            "reference": hex_ea(reference),
            "function_start": hex_ea(caller.start_ea) if caller else "",
            "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
            "instruction": idc.generate_disasm_line(reference, 0) or "",
        })
    return callers


def export_function(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {
            "address": hex_ea(function_ea),
            "function_name": "",
            "pseudocode": "",
            "callers": [],
            "radius_accesses": [],
        }

    radius_accesses = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        operands = instruction_operands(ea)
        matching = [
            operand for operand in operands
            if operand["displacement"] in {
                COMMON_OBJECT_COLLISION_RADIUS_OFFSET,
                PHYSICS_STATE_COLLISION_RADIUS_OFFSET,
                SETUP_COLLISION_RADIUS_OFFSET,
                0x78,
                0xAC,
            }
        ]
        if matching:
            radius_accesses.append({
                "address": hex_ea(ea),
                "instruction": idc.generate_disasm_line(ea, 0) or "",
                "operands": matching,
            })

    return {
        "address": hex_ea(function.start_ea),
        "function_name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "callers": function_callers(function.start_ea),
        "radius_accesses": radius_accesses,
    }


def find_common_radius_references():
    references = []
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        hits = []
        for ea in idautils.FuncItems(function.start_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            if any(
                operand["displacement"] ==
                    COMMON_OBJECT_COLLISION_RADIUS_OFFSET
                for operand in instruction_operands(ea)
            ):
                hits.append(hex_ea(ea))
        if hits:
            references.append({
                "address": hex_ea(function.start_ea),
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "hits": hits,
            })
    return references


def main():
    if len(idc.ARGV) < 3:
        raise RuntimeError("Expected report path and RF.exe path")

    report_path = os.path.abspath(idc.ARGV[1])
    executable_path = os.path.abspath(idc.ARGV[2])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    references = find_common_radius_references()
    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": executable_path,
        "input_sha256": sha256(executable_path),
        "common_object_collision_radius_offset": "0x180",
        "physics_state_collision_radius_offset": "0xF8",
        "creation_setup_collision_radius_offset": "0x84",
        "reference_function_count": len(references),
        "reference_functions": references,
        "known_targets": {
            name: export_function(ea)
            for name, ea in KNOWN_TARGETS.items()
        },
    }
    with open(report_path, "w", encoding="utf-8") as output:
        json.dump(report, output, indent=2, sort_keys=True)
    print("UNREALRED_IDA_PENETRATION_RADIUS_FUNCTIONS=%d" % len(references))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
