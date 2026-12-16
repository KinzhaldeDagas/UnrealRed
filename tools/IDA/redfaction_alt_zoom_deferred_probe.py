import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_ua
import idautils
import idc


TARGETS = {
    "player_action_input_dispatch": 0x004E1060,
    "player_alt_zoom_toggle": 0x004EB880,
    "player_alt_zoom_factor_update": 0x004EB430,
    "player_alt_zoom_factor_query": 0x004EAE70,
    "player_alt_zoom_reset": 0x004EBC00,
    "player_state_copy": 0x004953A0,
}

DEFERRED_ALT_ZOOM_OFFSET = 0x114C


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:250000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def is_destination(ea, operand):
    mnemonic = (idc.print_insn_mnem(ea) or "").lower()
    return operand == 0 and mnemonic in {
        "mov", "or", "and", "xor", "add", "sub", "inc", "dec", "bts", "btr", "btc"
    }


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return None
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": [
            {
                "call_site": hex_ea(ref),
                "function_start": hex_ea(ida_funcs.get_func(ref).start_ea),
                "function_name": ida_funcs.get_func_name(ida_funcs.get_func(ref).start_ea),
            }
            for ref in idautils.CodeRefsTo(function.start_ea, False)
            if ida_funcs.get_func(ref)
        ],
        "pseudocode": decompile(function.start_ea),
    }


def scan_exact_offset():
    records = []
    for segment in idautils.Segments():
        for ea in idautils.Heads(segment, idc.get_segm_end(segment)):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            for operand in range(8):
                operand_type = idc.get_operand_type(ea, operand)
                if operand_type == ida_ua.o_void:
                    break
                if operand_type not in (ida_ua.o_displ, ida_ua.o_mem):
                    continue
                if idc.get_operand_value(ea, operand) != DEFERRED_ALT_ZOOM_OFFSET:
                    continue
                function = ida_funcs.get_func(ea)
                records.append({
                    "address": hex_ea(ea),
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                    "operand": operand,
                    "destination": is_destination(ea, operand),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                    "pseudocode": decompile(function.start_ea) if function else "",
                })
    return records


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path")
    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    accesses = scan_exact_offset()
    report = {
        "idb_path": idc.get_idb_path(),
        "deferred_alt_zoom_offset": DEFERRED_ALT_ZOOM_OFFSET,
        "targets": {name: function_record(ea) for name, ea in TARGETS.items()},
        "exact_offset_accesses": accesses,
        "direct_destination_accesses": [row for row in accesses if row["destination"]],
    }
    with open(output_path, "w", encoding="utf-8") as output_file:
        json.dump(report, output_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_IDA_ALT_ZOOM_DEFERRED accesses=%d destinations=%d"
        % (len(accesses), len(report["direct_destination_accesses"]))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
