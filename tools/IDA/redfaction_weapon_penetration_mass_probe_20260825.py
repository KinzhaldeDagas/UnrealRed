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


COMMON_OBJECT_MASS_OFFSET = 0x180
NEIGHBOR_OFFSETS = set(range(0x170, 0x194, 4))
KNOWN_TARGETS = {
    "projectile_penetration": 0x00511D90,
    "projectile_contact": 0x0050C340,
    "contact_visitor": 0x004905B0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:100000] if result else ""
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


def operand_displacement(operand):
    if operand.type != ida_ua.o_displ:
        return None
    return operand.addr & 0xFFFFFFFF


def instruction_operands(ea):
    instruction = ida_ua.insn_t()
    if ida_ua.decode_insn(instruction, ea) <= 0:
        return []
    operands = []
    for index in range(8):
        operand = instruction.ops[index]
        if operand.type == ida_ua.o_void:
            break
        operands.append({
            "index": index,
            "type": int(operand.type),
            "displacement": operand_displacement(operand),
            "value": int(idc.get_operand_value(ea, index)),
            "text": idc.print_operand(ea, index) or "",
        })
    return operands


def function_callers(function_ea):
    callers = []
    seen = set()
    for reference in idautils.CodeRefsTo(function_ea, False):
        caller = ida_funcs.get_func(reference)
        caller_ea = caller.start_ea if caller else idc.BADADDR
        key = (reference, caller_ea)
        if key in seen:
            continue
        seen.add(key)
        callers.append({
            "reference": hex_ea(reference),
            "function_start": hex_ea(caller_ea) if caller else "",
            "function_name": ida_funcs.get_func_name(caller_ea) if caller else "",
            "instruction": idc.generate_disasm_line(reference, 0) or "",
        })
    return callers


def export_function(function_ea, hit_addresses=None):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {
            "address": hex_ea(function_ea),
            "function_start": "",
            "function_name": "",
            "pseudocode": "",
            "callers": [],
            "hits": [],
            "neighbor_accesses": [],
        }

    hits = set(hit_addresses or [])
    neighbor_accesses = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        operands = instruction_operands(ea)
        matching = [
            operand for operand in operands
            if operand["displacement"] in NEIGHBOR_OFFSETS
        ]
        if matching:
            neighbor_accesses.append({
                "address": hex_ea(ea),
                "instruction": idc.generate_disasm_line(ea, 0) or "",
                "operands": matching,
            })

    return {
        "address": hex_ea(function_ea),
        "function_start": hex_ea(function.start_ea),
        "function_name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "callers": function_callers(function.start_ea),
        "hits": [hex_ea(ea) for ea in sorted(hits)],
        "neighbor_accesses": neighbor_accesses,
    }


def find_mass_references():
    hits_by_function = {}
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        for ea in idautils.FuncItems(function.start_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            operands = instruction_operands(ea)
            if any(
                operand["displacement"] == COMMON_OBJECT_MASS_OFFSET
                for operand in operands
            ):
                hits_by_function.setdefault(function.start_ea, []).append(ea)

    return [
        export_function(function_ea, hit_addresses)
        for function_ea, hit_addresses in sorted(hits_by_function.items())
    ]


def main():
    if len(idc.ARGV) < 3:
        raise RuntimeError("Expected report path and RF.exe path")

    report_path = os.path.abspath(idc.ARGV[1])
    executable_path = os.path.abspath(idc.ARGV[2])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    references = find_mass_references()
    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": executable_path,
        "input_sha256": sha256(executable_path),
        "common_object_mass_offset": "0x180",
        "reference_function_count": len(references),
        "reference_functions": references,
        "known_targets": {
            name: export_function(ea)
            for name, ea in KNOWN_TARGETS.items()
        },
    }
    with open(report_path, "w", encoding="utf-8") as output:
        json.dump(report, output, indent=2, sort_keys=True)
    print("UNREALRED_IDA_PENETRATION_MASS_FUNCTIONS=%d" % len(references))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
