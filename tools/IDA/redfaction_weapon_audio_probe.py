import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import idautils
import idc


TARGETS = {
    "sounds_table_row_parser": 0x00446960,
    "direct_sound_parser": 0x00446750,
    "player_lock_finish": 0x004E71A0,
    "player_lock_begin": 0x004EB690,
    "player_lock_update": 0x004EAF20,
    "weapon_parser": 0x00508990,
    "projectile_create": 0x0050EBB0,
    "play_2d_sound": 0x00568050,
    "play_3d_sound": 0x00568250,
}


PLAYER_LOCK_STATE_OFFSETS = {
    "lock_session_active": 3996,
    "lock_complete": 3997,
    "lock_target_handle": 4000,
    "lock_stability_event": 4004,
    "lock_scan_event": 4008,
    "lock_beep_event": 4012,
}


WEAPON_RECORD_OFFSETS = {
    "trail_emitter": 152,
    "fly_sound": 372,
    "projectile_glow": 532,
    "thrust_lifetime": 660,
    "impact_vclip_base": 1104,
}


PROJECTILE_RECORD_OFFSETS = {
    "position": 60,
    "weapon_definition": 660,
    "flight_sound_handle": 672,
}


STRING_LITERALS = {
    "fly_sound_field": "$Fly Sound:",
    "trail_emitter_field": "$Trail emitter:",
    "impact_vclip_field": "$Impact Vclips:",
}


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
    return [
        {
            "address": hex_ea(ea),
            "text": idc.generate_disasm_line(ea, 0) or "",
        }
        for ea in idautils.FuncItems(function.start_ea)
        if ida_bytes.is_code(ida_bytes.get_flags(ea))
    ]


def callers(target_ea):
    result = []
    seen = set()
    for reference_ea in idautils.CodeRefsTo(target_ea, False):
        function = ida_funcs.get_func(reference_ea)
        if not function or function.start_ea in seen:
            continue
        seen.add(function.start_ea)
        result.append(
            {
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(function.start_ea),
                "function_name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": decompile(function.start_ea),
            }
        )
    return result


def callees(function):
    if not function:
        return []
    result = []
    seen = set()
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            target_function = ida_funcs.get_func(target_ea)
            if not target_function or target_function.start_ea in seen:
                continue
            seen.add(target_function.start_ea)
            result.append(
                {
                    "reference": hex_ea(ea),
                    "function_start": hex_ea(target_function.start_ea),
                    "function_name": ida_funcs.get_func_name(target_function.start_ea),
                }
            )
    return result


def operand_references(offsets, allowed_function_starts):
    result = {label: [] for label in offsets}
    seen = {label: set() for label in offsets}
    for segment_start in idautils.Segments():
        segment_end = idc.get_segm_end(segment_start)
        for ea in idautils.Heads(segment_start, segment_end):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            function = ida_funcs.get_func(ea)
            if not function or function.start_ea not in allowed_function_starts:
                continue
            for operand_index in range(8):
                if idc.get_operand_type(ea, operand_index) == 0:
                    break
                operand_value = idc.get_operand_value(ea, operand_index)
                for label, offset in offsets.items():
                    if operand_value != offset:
                        continue
                    function_start = function.start_ea
                    key = (ea, function_start)
                    if key in seen[label]:
                        continue
                    seen[label].add(key)
                    result[label].append(
                        {
                            "reference": hex_ea(ea),
                            "instruction": idc.generate_disasm_line(ea, 0) or "",
                            "function_start": hex_ea(function_start),
                            "function_name": ida_funcs.get_func_name(function_start),
                        }
                    )
    return result


def string_references(literals):
    result = {label: [] for label in literals}
    normalized = {label: value.lower() for label, value in literals.items()}
    for string in idautils.Strings():
        value = str(string).lower()
        matching_labels = [label for label, literal in normalized.items() if value == literal]
        for label in matching_labels:
            for reference_ea in idautils.DataRefsTo(string.ea):
                function = ida_funcs.get_func(reference_ea)
                function_start = function.start_ea if function else idc.BADADDR
                result[label].append(
                    {
                        "string_address": hex_ea(string.ea),
                        "reference": hex_ea(reference_ea),
                        "function_start": hex_ea(function_start) if function else "",
                        "function_name": ida_funcs.get_func_name(function_start) if function else "",
                    }
                )
    return result


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    targets = {}
    for label, address in TARGETS.items():
        function = ida_funcs.get_func(address)
        start = function.start_ea if function else address
        targets[label] = {
            "address": hex_ea(address),
            "function_start": hex_ea(start) if function else "",
            "function_name": ida_funcs.get_func_name(start) if function else "",
            "pseudocode": decompile(start) if function else "",
            "disassembly": disassembly(function),
            "callers": callers(start),
            "callees": callees(function),
        }

    offset_xrefs = {}
    offset_xrefs.update(
        {
            "player_" + key: references
            for key, references in operand_references(
                PLAYER_LOCK_STATE_OFFSETS,
                {0x004E71A0, 0x004EB690, 0x004EAF20},
            ).items()
        }
    )
    offset_xrefs.update(
        {
            "weapon_" + key: references
            for key, references in operand_references(
                WEAPON_RECORD_OFFSETS,
                {0x00508990, 0x0050EBB0},
            ).items()
        }
    )
    offset_xrefs.update(
        {
            "projectile_" + key: references
            for key, references in operand_references(
                PROJECTILE_RECORD_OFFSETS,
                {0x0050EBB0},
            ).items()
        }
    )

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": targets,
        "record_layout": {
            "weapon_stride": 1360,
            "player_lock_state": PLAYER_LOCK_STATE_OFFSETS,
            "weapon": WEAPON_RECORD_OFFSETS,
            "projectile": PROJECTILE_RECORD_OFFSETS,
        },
        "offset_xrefs": offset_xrefs,
        "field_string_xrefs": string_references(STRING_LITERALS),
        "decoded_constants": {
            "rocket_scan_sound_id_zero_based": 20,
            "rocket_lock_sound_id_zero_based": 21,
            "target_scan_interval_milliseconds": 75,
            "target_stability_duration_milliseconds": 2750,
            "scan_beep_remaining_time_divisor": 5,
            "rocket_scan_file": "Rocket_Scan.wav",
            "rocket_lock_file": "Rocket_Lock.wav",
            "rocket_fly_file": "missile_loop.wav",
        },
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    for label, target in targets.items():
        print(
            "UNREALRED_IDA_WEAPON_AUDIO=%s address=%s start=%s callers=%d callees=%d"
            % (
                label,
                target["address"],
                target["function_start"],
                len(target["callers"]),
                len(target["callees"]),
            )
        )
    for label, references in report["offset_xrefs"].items():
        print("UNREALRED_IDA_WEAPON_AUDIO_OFFSET=%s xrefs=%d" % (label, len(references)))
    for label, references in report["field_string_xrefs"].items():
        print("UNREALRED_IDA_WEAPON_AUDIO_FIELD=%s xrefs=%d" % (label, len(references)))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
