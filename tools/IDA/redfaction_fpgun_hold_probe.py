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
    "control_input_dispatch": 0x004414D0,
    "control_input_collect": 0x00441520,
    "control_input_decode": 0x00441580,
    "player_fpgun_data_copy": 0x00495A00,
    "local_player_frame": 0x004DC030,
    "fpgun_play_action": 0x004E6070,
    "fpgun_state_resident": 0x004E62A0,
    "fpgun_state_update": 0x004E73F0,
    "fpgun_select_state": 0x004E75D0,
    "fpgun_set_next_state": 0x004E7820,
    "fpgun_process": 0x004E7A10,
    "fpgun_zooming": 0x004E8860,
    "fpgun_accelerated_playback": 0x004E8930,
    "fpgun_sway_eligible": 0x004E8980,
    "fpgun_action_active": 0x004EBC30,
    "fpgun_busy_predicate": 0x004EBFC0,
    "fpgun_reset_idle_action": 0x004EBD20,
    "fpgun_initialize": 0x004EC010,
    "weapon_special_ids_initialize": 0x0050D2E0,
}

STATE_NAME_TABLE = 0x00662F74
STATE_NAME_COUNT = 3
ACTION_NAME_TABLE = 0x00662F80
ACTION_NAME_COUNT = 12

# Player::fpgun_data begins at +0xF80. These relative offsets catch helpers
# that receive PlayerFpgunData* instead of Player*.
FPGUN_RELATIVE_OFFSETS = {
    "old_camera_position": 0x44,
    "old_camera_orientation": 0x50,
    "orientation": 0x74,
    "position": 0x98,
    "goal_sway_x": 0xA4,
    "current_sway_x": 0xA8,
    "goal_sway_y": 0xAC,
    "current_sway_y": 0xB0,
    "pivot_tag": 0xB4,
}

PLAYER_ABSOLUTE_OFFSETS = {
    "fpgun_data_base": 0xF80,
    "goal_sway_x": 0x1024,
    "current_sway_x": 0x1028,
    "goal_sway_y": 0x102C,
    "current_sway_y": 0x1030,
    "transition_total": 0x10D8,
    "transition_elapsed": 0x10DC,
    "current_state": 0x10E0,
    "next_state": 0x10E4,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:200000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return []
    return [
        {
            "address": hex_ea(ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        }
        for ea in idautils.FuncItems(function.start_ea)
    ]


def function_record(function_ea, include_disassembly=False):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return None
    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append(
                {
                    "call_site": hex_ea(reference_ea),
                    "function_start": hex_ea(caller.start_ea),
                    "function_name": ida_funcs.get_func_name(caller.start_ea),
                }
            )
    callees = []
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                callees.append(
                    {
                        "call_site": hex_ea(ea),
                        "function_start": hex_ea(callee.start_ea),
                        "function_name": ida_funcs.get_func_name(callee.start_ea),
                    }
                )
    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "pseudocode": decompile(function.start_ea),
        "disassembly": disassembly(function.start_ea) if include_disassembly else [],
        "callers": callers,
        "callees": callees,
    }


def operand_is_written(ea, operand_index):
    if operand_index != 0:
        return False
    mnemonic = (idc.print_insn_mnem(ea) or "").lower()
    return mnemonic in {
        "mov",
        "movzx",
        "movsx",
        "lea",
        "add",
        "sub",
        "adc",
        "sbb",
        "and",
        "or",
        "xor",
        "inc",
        "dec",
        "neg",
        "not",
        "shl",
        "shr",
        "sal",
        "sar",
        "rol",
        "ror",
        "fst",
        "fstp",
        "fist",
        "fistp",
        "pop",
    } or mnemonic.startswith("set")


def scan_displacements(offsets):
    functions = {}
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            matched = []
            for operand_index in range(8):
                operand_type = idc.get_operand_type(ea, operand_index)
                if operand_type == 0:
                    break
                if operand_type not in (ida_ua.o_mem, ida_ua.o_displ):
                    continue
                value = idc.get_operand_value(ea, operand_index)
                for label, offset in offsets.items():
                    if value == offset:
                        matched.append((label, operand_index))
            if not matched:
                continue
            function = ida_funcs.get_func(ea)
            if not function:
                continue
            record = functions.setdefault(
                function.start_ea,
                {
                    "start": hex_ea(function.start_ea),
                    "end": hex_ea(function.end_ea),
                    "name": ida_funcs.get_func_name(function.start_ea),
                    "hits": [],
                },
            )
            record["hits"].append(
                {
                    "address": hex_ea(ea),
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                    "fields": [
                        {
                            "name": label,
                            "operand": operand_index,
                            "destination": operand_is_written(ea, operand_index),
                        }
                        for label, operand_index in matched
                    ],
                }
            )

    results = []
    for function_ea, record in sorted(functions.items()):
        field_names = {
            field["name"]
            for hit in record["hits"]
            for field in hit["fields"]
        }
        destination_fields = {
            field["name"]
            for hit in record["hits"]
            for field in hit["fields"]
            if field["destination"]
        }
        record["field_names"] = sorted(field_names)
        record["destination_fields"] = sorted(destination_fields)
        record["pseudocode"] = decompile(function_ea)
        results.append(record)
    return results


def sway_string_references():
    records = []
    for string in idautils.Strings():
        value = str(string)
        if "sway" not in value.lower() and "weapon move" not in value.lower():
            continue
        references = []
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            references.append(
                {
                    "address": hex_ea(reference_ea),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                    "pseudocode": decompile(function.start_ea) if function else "",
                }
            )
        records.append({"address": hex_ea(string.ea), "value": value, "references": references})
    return records


def pointer_string_table(table_ea, count):
    records = []
    for index in range(count):
        entry_ea = table_ea + index * 4
        string_ea = ida_bytes.get_dword(entry_ea)
        value = idc.get_strlit_contents(string_ea)
        if isinstance(value, bytes):
            value = value.decode("latin-1", errors="replace")
        records.append(
            {
                "index": index,
                "entry_address": hex_ea(entry_ea),
                "string_address": hex_ea(string_ea),
                "value": value or "",
            }
        )
    return records


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": {
            label: function_record(address, include_disassembly=True)
            for label, address in TARGETS.items()
        },
        "fpgun_relative_offset_accesses": scan_displacements(FPGUN_RELATIVE_OFFSETS),
        "player_absolute_offset_accesses": scan_displacements(PLAYER_ABSOLUTE_OFFSETS),
        "sway_strings": sway_string_references(),
        "semantic_slots": {
            "states": pointer_string_table(STATE_NAME_TABLE, STATE_NAME_COUNT),
            "actions": pointer_string_table(ACTION_NAME_TABLE, ACTION_NAME_COUNT),
        },
        "decoded_layout": {
            "player_fpgun_data_offset": "0xF80",
            "player_fpgun_data_size": "0x104",
            "transition_seconds_seen_in_set_next_state": 0.2,
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    relative_writers = [
        record
        for record in report["fpgun_relative_offset_accesses"]
        if "goal_sway_x" in record["destination_fields"]
        or "goal_sway_y" in record["destination_fields"]
    ]
    print(
        "UNREALRED_IDA_FPGUN_HOLD targets=%d relative_functions=%d relative_goal_writers=%d absolute_functions=%d"
        % (
            len(report["targets"]),
            len(report["fpgun_relative_offset_accesses"]),
            len(relative_writers),
            len(report["player_absolute_offset_accesses"]),
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
