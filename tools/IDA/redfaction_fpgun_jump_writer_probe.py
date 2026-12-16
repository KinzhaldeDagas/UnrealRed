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
    "entity_landing_resolution": 0x00420D00,
    "entity_jump_launch": 0x00435F80,
    "fpgun_frame_update": 0x004E7A10,
    "fpgun_dispatch_action": 0x004E6070,
    "fpgun_shutdown_assets": 0x004EAD50,
}

RETAIL_DEATH_CALLBACK = 0x0041FDC0

FIELD_OFFSETS = {
    "player_jump_request_byte": 0xB0,
    "entity_runtime_flags": 0x810,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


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


def is_destination(ea, operand):
    mnemonic = (idc.print_insn_mnem(ea) or "").lower()
    return operand == 0 and mnemonic in {
        "mov", "or", "and", "xor", "add", "sub", "inc", "dec", "bts", "btr", "btc"
    }


def scan_fields():
    records = {}
    for segment in idautils.Segments():
        for ea in idautils.Heads(segment, idc.get_segm_end(segment)):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            matches = []
            for operand in range(8):
                operand_type = idc.get_operand_type(ea, operand)
                if operand_type == ida_ua.o_void:
                    break
                if operand_type not in (ida_ua.o_displ, ida_ua.o_mem):
                    continue
                value = idc.get_operand_value(ea, operand)
                for label, offset in FIELD_OFFSETS.items():
                    if value == offset:
                        matches.append({
                            "field": label,
                            "operand": operand,
                            "destination": is_destination(ea, operand),
                        })
            if not matches:
                continue
            function = ida_funcs.get_func(ea)
            if not function:
                continue
            record = records.setdefault(function.start_ea, {
                "start": hex_ea(function.start_ea),
                "end": hex_ea(function.end_ea),
                "name": ida_funcs.get_func_name(function.start_ea),
                "hits": [],
            })
            record["hits"].append({
                "address": hex_ea(ea),
                "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                "matches": matches,
            })
    output = []
    for ea, record in sorted(records.items()):
        record["pseudocode"] = decompile(ea)
        output.append(record)
    return output


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path")
    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    report = {
        "idb_path": idc.get_idb_path(),
        "targets": {name: function_record(ea) for name, ea in TARGETS.items()},
        "field_offsets": FIELD_OFFSETS,
        "field_accesses": scan_fields(),
        "retail_death_callback": {
            "address": hex_ea(RETAIL_DEATH_CALLBACK),
            "bytes": ida_bytes.get_bytes(RETAIL_DEATH_CALLBACK, 4).hex(),
            "instruction": ida_lines.tag_remove(
                idc.generate_disasm_line(RETAIL_DEATH_CALLBACK, 0) or ""
            ),
            "containing_function": hex_ea(
                ida_funcs.get_func(RETAIL_DEATH_CALLBACK).start_ea
            ),
        },
    }
    with open(output_path, "w", encoding="utf-8") as output_file:
        json.dump(report, output_file, indent=2, sort_keys=True)
    print("UNREALRED_IDA_FPGUN_JUMP_WRITERS accesses=%d" % len(report["field_accesses"]))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
