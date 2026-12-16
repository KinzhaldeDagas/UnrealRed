import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "direct_sound_parser": 0x00446750,
    "sound_table_row_parser": 0x00446960,
    "foley_set_parser": 0x00446AF0,
    "foley_random_sound": 0x00447010,
    "sound_register": 0x00567F80,
    "sound_resolve_and_load": 0x00567FB0,
    "voice_play": 0x00568050,
    "voice_release": 0x00568210,
    "positioned_voice_play": 0x00568250,
    "positioned_mix": 0x00568300,
    "voice_stop_all": 0x00568650,
    "voice_stop_handle": 0x00568700,
    "sound_level_shutdown": 0x00569140,
    "sound_find_or_register": 0x005C0220,
    "sound_compute_max_distance": 0x005C1A70,
}

SOUND_RECORD_OFFSETS = {
    "minimum_distance": 36,
    "maximum_distance": 40,
    "rolloff": 44,
    "streaming_flag": 62,
}

VOICE_RECORD_OFFSETS = {
    "backend_voice": 0,
    "sound_handle": 4,
    "channel_group": 8,
    "generation": 12,
    "base_volume": 16,
    "pan": 20,
    "position": 24,
    "positioned_gain": 36,
    "is_positioned": 40,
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


def function_references(target_ea, incoming):
    result = []
    seen = set()
    references = (
        idautils.CodeRefsTo(target_ea, False)
        if incoming
        else [
            reference
            for ea in idautils.FuncItems(target_ea)
            for reference in idautils.CodeRefsFrom(ea, False)
        ]
    )
    for reference_ea in references:
        function = ida_funcs.get_func(reference_ea)
        if not function or function.start_ea in seen:
            continue
        seen.add(function.start_ea)
        result.append({
            "reference": hex_ea(reference_ea),
            "function_start": hex_ea(function.start_ea),
            "function_name": ida_funcs.get_func_name(function.start_ea),
        })
    return result


def operand_references(offsets, function_starts):
    result = {name: [] for name in offsets}
    for function_start in function_starts:
        function = ida_funcs.get_func(function_start)
        if not function:
            continue
        for ea in idautils.FuncItems(function.start_ea):
            if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
                continue
            for operand_index in range(8):
                if idc.get_operand_type(ea, operand_index) == 0:
                    break
                operand_value = idc.get_operand_value(ea, operand_index)
                for name, offset in offsets.items():
                    if operand_value == offset:
                        result[name].append({
                            "address": hex_ea(ea),
                            "function_start": hex_ea(function.start_ea),
                            "function_name": ida_funcs.get_func_name(function.start_ea),
                            "instruction": idc.generate_disasm_line(ea, 0) or "",
                        })
    return result


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % executable_sha256)

    targets = {}
    for label, address in TARGETS.items():
        function = ida_funcs.get_func(address)
        if not function or function.start_ea != address:
            raise RuntimeError("Missing expected function at %s" % hex_ea(address))
        targets[label] = {
            "address": hex_ea(address),
            "name": ida_funcs.get_func_name(address),
            "comment": ida_funcs.get_func_cmt(function, True) or "",
            "prototype": idc.get_type(address) or "",
            "pseudocode": decompile(address),
            "disassembly": disassembly(function),
            "callers": function_references(address, True),
            "callees": function_references(address, False),
        }

    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "sound_record_stride": 64,
        "voice_record_stride": 44,
        "voice_slot_count": 30,
        "sound_record_offsets": SOUND_RECORD_OFFSETS,
        "voice_record_offsets": VOICE_RECORD_OFFSETS,
        "sound_record_offset_references": operand_references(
            SOUND_RECORD_OFFSETS,
            [0x00567F80, 0x00568050, 0x00568300, 0x005C0220],
        ),
        "voice_record_offset_references": operand_references(
            VOICE_RECORD_OFFSETS,
            [0x00568050, 0x00568210, 0x00568250, 0x00568650, 0x00568700],
        ),
        "targets": targets,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_SOUND_SPATIALIZATION_PROBE targets=%d sha256=%s"
        % (len(targets), executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
