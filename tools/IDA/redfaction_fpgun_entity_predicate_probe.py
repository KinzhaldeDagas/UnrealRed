import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


TARGETS = {
    "entity_is_dead": 0x00433F60,
    "entity_linked_type_one": 0x00436A80,
    "entity_reload_blocker": 0x00436710,
    "entity_fire_blocker_exception": 0x00437E30,
    "entity_reload_in_progress": 0x00431740,
    "entity_resolve_handle": 0x00433EE0,
    "entity_type": 0x004B7C30,
    "player_weapon_input": 0x004DF6C0,
    "weapon_reload_entry": 0x00431790,
    "fpgun_reload_request": 0x004E6FE0,
    "fpgun_fire_request": 0x004E6E30,
    "fpgun_weapon_action_blocker": 0x004E6DD0,
    "fpgun_custom_busy": 0x004EBFC0,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:240000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    if not function:
        return []
    return [
        {
            "address": hex_ea(ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        }
        for ea in idautils.FuncItems(function.start_ea)
        if ida_bytes.is_code(ida_bytes.get_flags(ea))
    ]


def callers(target_ea):
    result = []
    for reference_ea in idautils.CodeRefsTo(target_ea, False):
        function = ida_funcs.get_func(reference_ea)
        if not function:
            continue
        result.append(
            {
                "call_site": hex_ea(reference_ea),
                "instruction": ida_lines.tag_remove(
                    idc.generate_disasm_line(reference_ea, 0) or ""
                ),
                "function_start": hex_ea(function.start_ea),
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "caller_pseudocode": decompile(function.start_ea),
            }
        )
    return result


def callees(function):
    if not function:
        return []
    result = []
    seen = set()
    for reference_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(reference_ea, False):
            target_function = ida_funcs.get_func(target_ea)
            if not target_function or target_function.start_ea in seen:
                continue
            seen.add(target_function.start_ea)
            result.append(
                {
                    "call_site": hex_ea(reference_ea),
                    "function_start": hex_ea(target_function.start_ea),
                    "function_name": ida_funcs.get_func_name(target_function.start_ea),
                    "pseudocode": decompile(target_function.start_ea),
                }
            )
    return result


def direct_displacements(function):
    if not function:
        return []
    result = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        operands = []
        for operand_index in range(3):
            operand_type = idc.get_operand_type(ea, operand_index)
            if operand_type in (idc.o_displ, idc.o_phrase):
                operands.append(
                    {
                        "index": operand_index,
                        "type": operand_type,
                        "text": idc.print_operand(ea, operand_index),
                        "value": idc.get_operand_value(ea, operand_index),
                    }
                )
        if operands:
            result.append(
                {
                    "address": hex_ea(ea),
                    "instruction": ida_lines.tag_remove(
                        idc.generate_disasm_line(ea, 0) or ""
                    ),
                    "operands": operands,
                }
            )
    return result


def function_record(target_ea):
    function = ida_funcs.get_func(target_ea)
    if not function:
        return None
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "comment": idc.get_func_cmt(function.start_ea, True) or "",
        "pseudocode": decompile(function.start_ea),
        "disassembly": disassembly(function),
        "direct_displacements": direct_displacements(function),
        "callers": callers(function.start_ea),
        "callees": callees(function),
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    records = {label: function_record(ea) for label, ea in TARGETS.items()}
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "targets": records,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    for label, record in records.items():
        print(
            "UNREALRED_IDA_FPGUN_ENTITY_PREDICATE=%s address=%s callers=%d callees=%d"
            % (
                label,
                record["start"] if record else "",
                len(record["callers"]) if record else 0,
                len(record["callees"]) if record else 0,
            )
        )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
