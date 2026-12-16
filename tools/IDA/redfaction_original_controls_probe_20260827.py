"""Read-only RF retail controls probe for the canonical RF.i64 database."""

import hashlib
import json

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
OUTPUT_PATH = "/Volumes/Samsung SSD 970 EVO Plus/UnrealRed/reversed/ida/rf_original_controls_probe_20260827_continued_v2.json"

TARGETS = {
    "player_control_axis_sample": 0x00441580,
    "player_control_action_sample": 0x00441B60,
    "player_hud_control_sample": 0x0044A9E0,
    "entity_weapon_holstered_for_actions": 0x00436710,
    "entity_weapon_draw": 0x00436750,
    "entity_weapon_holster": 0x00436800,
    "control_config_add_binding": 0x004516A0,
    "control_config_initialize_defaults": 0x00451750,
    "control_config_resolve_binding_label": 0x0044B800,
    "control_key_name": 0x004525C0,
    "control_mouse_name": 0x00452600,
    "control_binding_name_format": 0x004526E0,
    "entity_table_parse_class": 0x00423760,
    "player_input_accumulate": 0x004D4E30,
    "player_input_integrate": 0x004D6250,
    "player_perform_use": 0x004DC460,
    "player_use_action": 0x004DF040,
    "player_action_input_blocked": 0x004E0700,
    "player_jump_admission": 0x004E0840,
    "entity_jump_launch": 0x00435F80,
    "entity_crouch_start": 0x00436100,
    "entity_crouch_stop": 0x004361B0,
    "player_dispatch_action_input": 0x004E1060,
    "multiplayer_chat_open": 0x0045B470,
    "multiplayer_team_chat_admission": 0x00492030,
    "quick_save_dispatch": 0x004F6F10,
    "quick_load_dispatch": 0x004F6F30,
    "quick_save_admission": 0x004F6F50,
    "settings_construct_and_default_controls": 0x004EEE80,
}

STRING_FRAGMENTS = (
    "Fire Primary",
    "Alternate Fire",
    "Holster Weapon",
    "Next Weapon",
    "Previous Weapon",
    "Message Log",
    "Run Forward",
    "Run Backwards",
    "Slide Left",
    "Slide Right",
    "Slide Up",
    "Slide Down",
    "Multiplayer Stats",
    "Quick Save",
    "Quick Load",
    "$Max Rot Vel:",
    "$Rot Acceleration:",
)


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        if not ida_hexrays.init_hexrays_plugin():
            return "<Hex-Rays unavailable>"
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:500000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {"start": hex_ea(function_ea), "missing": True}

    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        callers.append({
            "call_site": hex_ea(reference_ea),
            "function_start": hex_ea(caller.start_ea) if caller else "",
            "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
        })

    disassembly = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        disassembly.append({
            "address": hex_ea(ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        })

    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": callers,
        "pseudocode": decompile(function.start_ea),
        "disassembly": disassembly,
    }


def matching_string_references():
    expected = tuple(fragment.lower() for fragment in STRING_FRAGMENTS)
    records = []
    referenced_functions = set()
    for string in idautils.Strings():
        value = str(string)
        if not any(fragment in value.lower() for fragment in expected):
            continue

        references = []
        for reference_ea in sorted(set(idautils.DataRefsTo(string.ea))):
            function = ida_funcs.get_func(reference_ea)
            if function:
                referenced_functions.add(function.start_ea)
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
    return records, referenced_functions


def read_c_string(ea):
    value = ida_bytes.get_strlit_contents(ea, -1, idc.STRTYPE_C)
    return value.decode("latin-1") if value else ""


def mouse_binding_names():
    names = []
    for index in range(5):
        string_object = ida_bytes.get_dword(0x006EFE80 + index * 4)
        string_address = ida_bytes.get_dword(string_object) if string_object else 0
        names.append({
            "id": index,
            "string_object": hex_ea(string_object),
            "string_address": hex_ea(string_address),
            "name": read_c_string(string_address),
        })
    return names


def functions_in_range(start_ea, end_ea):
    return {
        hex_ea(ea): function_record(ea)
        for ea in idautils.Functions(start_ea, end_ea)
    }


def data_references_to(ea):
    records = []
    for reference_ea in sorted(set(idautils.DataRefsTo(ea))):
        function = ida_funcs.get_func(reference_ea)
        records.append({
            "address": hex_ea(reference_ea),
            "function_start": hex_ea(function.start_ea) if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
            "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
        })
    return records


def main():
    ida_auto.auto_wait()
    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as source:
        input_sha256 = hashlib.sha256(source.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s" %
            (EXPECTED_SHA256, input_sha256))

    string_references, referenced_functions = matching_string_references()
    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "database_path": idc.get_idb_path(),
        "functions": {
            label: function_record(ea)
            for label, ea in TARGETS.items()
        },
        "action_strings": string_references,
        "action_string_functions": {
            hex_ea(ea): function_record(ea)
            for ea in sorted(referenced_functions)
        },
        "mouse_binding_names": mouse_binding_names(),
        "mouse_binding_table_references": data_references_to(0x006EFE80),
        "control_runtime_functions": functions_in_range(0x00451D60, 0x004525C0),
    }
    with open(OUTPUT_PATH, "w", encoding="utf-8") as output:
        json.dump(report, output, indent=2, ensure_ascii=True)
    print("Wrote %s" % OUTPUT_PATH)
    idc.qexit(0)


if __name__ == "__main__":
    main()
