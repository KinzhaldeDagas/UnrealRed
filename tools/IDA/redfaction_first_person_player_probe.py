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
    "entity_table_parser": 0x00423760,
    "entity_frame_update": 0x004275B0,
    "entity_update_eye_transform": 0x00420870,
    "dash_build_entity_render_reference": 0x00421889,
    "steam_entity_render": 0x00421480,
    "entity_eye_frame_update": 0x004283B0,
    "entity_render_or_gameplay_frame": 0x00431FD0,
    "entity_mesh_eye_tag_setup": 0x0042F6C0,
    "entity_mesh_setup_candidate": 0x0042CB80,
    "camera_get_pos": 0x0040D760,
    "camera_get_orient": 0x0040D780,
    "camera_enter_freelook": 0x0040DCF0,
    "camera_enter_first_person": 0x0040DDF0,
    "camera_enter_fixed": 0x0040DF70,
    "player_do_frame": 0x004A2700,
    "player_render": 0x004A2B30,
    "player_render_held_corpse": 0x004A2B90,
    "player_create_entity": 0x004A4130,
    "steam_player_visibility_predicate": 0x004A8380,
    "steam_player_render": 0x004A8390,
    "first_person_camera_command": 0x00458590,
    "player_eye_input_accumulate": 0x004D4E30,
    "player_eye_input_integrate": 0x004D6250,
    "player_eye_delta_update": 0x004D66C0,
    "player_vehicle_eye_transform": 0x004D8D00,
    "player_eye_control_candidate": 0x004DAE00,
}

STRING_FRAGMENTS = (
    "First person camera",
    "$Min Relative Eye PHB:",
    "$Max Relative Eye PHB:",
    "$Camera Shake:",
    "mouselook",
    "linked_eye",
    "from_eye",
)

# EntityInfo eye fields seen in Dash Faction's pinned retail structure map.
# These displacement hits are supporting leads only; each consumer still has to
# be established from its surrounding function and data flow.
EYE_FIELD_DISPLACEMENTS = {
    0x6C: "EntityInfo.min_rel_eye_phb",
    0x78: "EntityInfo.max_rel_eye_phb",
    0x9C: "EntityInfo.local_eye_offset",
    0xA8: "EntityInfo.local_crouch_eye_offset",
    0x7D4: "Entity.eye_pos",
    0x7E0: "Entity.eye_orient",
    0x87C: "Entity.control_data.eye_phb",
    0x888: "Entity.control_data.delta_eye_phb",
    0x894: "Entity.control_data.automobile_eye_phb",
}

EXACT_WINDOWS = {
    "entity_render_local_player_branch": (0x00421840, 0x004218D0),
    "gameplay_render_player_call": (0x00432820, 0x00432920),
}

GLOBAL_TARGETS = {
    # Steam executable counterpart used throughout entity/player code. The
    # surrounding uses establish this as the local player's entity pointer.
    "local_player_entity": 0x00681E38,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:400000] if result else ""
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
        if ida_bytes.is_code(ida_bytes.get_flags(ea))
    ]


def function_record(function_ea, include_body=True):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return None

    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append({
                "call_site": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea),
                "function_name": ida_funcs.get_func_name(caller.start_ea),
            })

    callees = []
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                callees.append({
                    "call_site": hex_ea(ea),
                    "function_start": hex_ea(callee.start_ea),
                    "function_name": ida_funcs.get_func_name(callee.start_ea),
                })

    record = {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": callers,
        "callees": callees,
    }
    if include_body:
        record["pseudocode"] = decompile(function.start_ea)
        record["disassembly"] = disassembly(function.start_ea)
    return record


def matching_string_references():
    records = []
    expected = tuple(fragment.lower() for fragment in STRING_FRAGMENTS)
    for string in idautils.Strings():
        value = str(string)
        if not any(fragment in value.lower() for fragment in expected):
            continue

        references = []
        for reference_ea in sorted(set(idautils.DataRefsTo(string.ea))):
            function = ida_funcs.get_func(reference_ea)
            references.append({
                "address": hex_ea(reference_ea),
                "function_start": hex_ea(function.start_ea) if function else "",
                "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
            })
        records.append({
            "value": value,
            "address": hex_ea(string.ea),
            "references": references,
        })
    return records


def displacement_hits():
    records = []
    seen = set()
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for function_ea in idautils.Functions(segment_start, segment_end):
            function = ida_funcs.get_func(function_ea)
            if not function:
                continue
            for ea in idautils.FuncItems(function.start_ea):
                if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                    continue
                for operand_index in range(2):
                    if idc.get_operand_type(ea, operand_index) != idc.o_displ:
                        continue
                    displacement = idc.get_operand_value(ea, operand_index)
                    if displacement not in EYE_FIELD_DISPLACEMENTS:
                        continue
                    key = (ea, displacement)
                    if key in seen:
                        continue
                    seen.add(key)
                    records.append({
                        "address": hex_ea(ea),
                        "function_start": hex_ea(function.start_ea),
                        "function_name": ida_funcs.get_func_name(function.start_ea),
                        "displacement": hex(displacement),
                        "candidate_field": EYE_FIELD_DISPLACEMENTS[displacement],
                        "instruction": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
                    })
    return records


def exact_instruction_windows():
    records = {}
    for label, (start_ea, end_ea) in EXACT_WINDOWS.items():
        instructions = []
        ea = start_ea
        while ea < end_ea:
            size = ida_bytes.get_item_size(ea)
            if size <= 0:
                size = 1
            instructions.append({
                "address": hex_ea(ea),
                "bytes": ida_bytes.get_bytes(ea, min(size, end_ea - ea)).hex(),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
            })
            next_ea = ida_bytes.next_head(ea, end_ea)
            ea = next_ea if next_ea != idc.BADADDR and next_ea > ea else ea + size
        records[label] = instructions
    return records


def global_references():
    records = {}
    for label, address in GLOBAL_TARGETS.items():
        references = []
        for reference in idautils.XrefsTo(address, 0):
            function = ida_funcs.get_func(reference.frm)
            references.append({
                "address": hex_ea(reference.frm),
                "function_start": hex_ea(function.start_ea) if function else "",
                "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference.frm, 0) or ""),
            })
        records[label] = {
            "address": hex_ea(address),
            "references": references,
        }
    return records


def referenced_function_records(target_records, string_records, displacement_records):
    starts = set()
    for record in target_records.values():
        if not record:
            continue
        for edge in record["callers"] + record["callees"]:
            starts.add(int(edge["function_start"], 16))
    for string_record in string_records:
        for reference in string_record["references"]:
            if reference["function_start"]:
                starts.add(int(reference["function_start"], 16))
    for hit in displacement_records:
        starts.add(int(hit["function_start"], 16))

    target_starts = {
        ida_funcs.get_func(address).start_ea
        for address in TARGETS.values()
        if ida_funcs.get_func(address)
    }
    starts.difference_update(target_starts)
    return {
        hex_ea(start): function_record(start, include_body=False)
        for start in sorted(starts)
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    targets = {
        label: function_record(address)
        for label, address in TARGETS.items()
    }
    strings = matching_string_references()
    displacements = displacement_hits()
    report = {
        "idb_path": idc.get_idb_path(),
        "targets": targets,
        "string_references": strings,
        "eye_field_displacement_hits": displacements,
        "exact_instruction_windows": exact_instruction_windows(),
        "global_references": global_references(),
        "referenced_functions": referenced_function_records(targets, strings, displacements),
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_FIRST_PERSON targets=%d strings=%d displacement_hits=%d" % (
        len(report["targets"]),
        len(report["string_references"]),
        len(report["eye_field_displacement_hits"]),
    ))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
