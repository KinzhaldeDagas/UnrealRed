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
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
KERNEL_START = 0x00517000
KERNEL_END = 0x00536500
ROOTS = {
    "boolean_stage_candidates": 0x0052B620,
    "face_bounds_overlap": 0x0052B900,
    "candidate_pair_append": 0x0052B9A0,
    "boolean_stage_split": 0x0052BE50,
    "split_candidate_pair": 0x0052BEE0,
    "candidate_pair_unlink": 0x0052CD70,
    "candidate_pair_refresh": 0x0052CDD0,
    "boolean_stage_classify": 0x0052CF80,
    "classify_fragments_parallel": 0x0052CFB0,
    "classify_fragments_serial": 0x0052D170,
    "boolean_stage_transfer": 0x0052D3D0,
    "boolean_stage_policy_rooms": 0x0052D560,
    "face_classification_get": 0x0052EE20,
    "face_operand_get": 0x0052EE40,
    "face_operand_set": 0x0052EE70,
    "face_copy_to_output": 0x00530FF0,
    "face_area": 0x005307A0,
    "face_clone": 0x00534840,
    "face_delete": 0x00530650,
    "face_generated_uv_project": 0x005564A0,
}
MAX_CALL_DEPTH = 2
MAX_DECOMPILE_CHARS = 300000


def hex_ea(ea):
    return "0x%08X" % ea


def input_sha256():
    with open(ida_nalt.get_input_file_path(), "rb") as executable_file:
        return hashlib.sha256(executable_file.read()).hexdigest()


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
            target_function = ida_funcs.get_func(target_ea)
            if target_function and target_function.start_ea != function.start_ea:
                callees.add(target_function.start_ea)
    return sorted(callees)


def collect_kernel_closure():
    selected = set(ROOTS.values())
    frontier = set(ROOTS.values())
    for _ in range(MAX_CALL_DEPTH):
        next_frontier = set()
        for function_ea in frontier:
            function = ida_funcs.get_func(function_ea)
            if not function:
                continue
            for callee_ea in direct_callees(function):
                if KERNEL_START <= callee_ea < KERNEL_END and callee_ea not in selected:
                    selected.add(callee_ea)
                    next_frontier.add(callee_ea)
        frontier = next_frontier
    return selected


def instruction_record(item_ea):
    operands = []
    for operand_index in range(8):
        operand_type = idc.get_operand_type(item_ea, operand_index)
        if operand_type == idc.o_void:
            break
        operands.append(
            {
                "index": operand_index,
                "type": operand_type,
                "value": idc.get_operand_value(item_ea, operand_index),
                "text": idc.print_operand(item_ea, operand_index),
            }
        )
    return {
        "address": hex_ea(item_ea),
        "bytes": ida_bytes.get_bytes(item_ea, ida_bytes.get_item_size(item_ea)).hex(),
        "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
        "operands": operands,
    }


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {"requested_address": hex_ea(ea), "missing": True}
    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append(
                {
                    "site": hex_ea(reference_ea),
                    "function": hex_ea(caller.start_ea),
                    "name": ida_funcs.get_func_name(caller.start_ea),
                }
            )
    callees = [
        {
            "address": hex_ea(callee_ea),
            "name": ida_funcs.get_func_name(callee_ea),
        }
        for callee_ea in direct_callees(function)
    ]
    pseudocode = decompile(function.start_ea)
    return {
        "requested_address": hex_ea(ea),
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "size": function.end_ea - function.start_ea,
        "callers": callers,
        "callees": callees,
        "pseudocode": pseudocode,
        "pseudocode_sha256": hashlib.sha256(pseudocode.encode("utf-8")).hexdigest(),
        "instructions": [
            instruction_record(item_ea) for item_ea in idautils.FuncItems(function.start_ea)
        ],
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    executable_sha256 = input_sha256()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    selected = collect_kernel_closure()
    report = {
        "input_path": ida_nalt.get_input_file_path(),
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "image_base": hex_ea(ida_nalt.get_imagebase()),
        "roots": {name: hex_ea(ea) for name, ea in sorted(ROOTS.items())},
        "max_call_depth": MAX_CALL_DEPTH,
        "functions": {
            hex_ea(ea): function_record(ea) for ea in sorted(selected)
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GEOMOD_MODE3_TOPOLOGY roots=%d functions=%d sha256=%s"
        % (len(ROOTS), len(selected), executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
