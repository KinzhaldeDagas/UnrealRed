"""Hash-locked RF sound backend, channel-group, and music lifecycle probe."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_name
import ida_nalt
import ida_segment
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "settings_apply_group_zero": 0x0046CDF0,
    "settings_apply_group_one": 0x0046CE80,
    "settings_apply_group_two": 0x0046CF10,
    "settings_apply_sound_groups": 0x0046D310,
    "runtime_apply_sound_group": 0x004E5200,
    "main_menu_start_music": 0x004590D0,
    "gamesound_resolve_and_load": 0x00567FB0,
    "gamesound_play_event": 0x00568050,
    "channel_group_set_gain": 0x00568410,
    "voice_set_gain_and_pan": 0x005685A0,
    "sound_query_duration": 0x00568920,
    "voice_is_playing": 0x00568970,
    "backend_pause_set": 0x00568A00,
    "music_play_owned": 0x00568A20,
    "music_play_unowned": 0x00568B20,
    "music_owned_is_playing": 0x00568BB0,
    "music_owned_stop": 0x00568BD0,
    "music_owned_stop_with_backend_reset": 0x00568C10,
    "music_owned_fade": 0x00568C40,
    "streaming_group_set_gain": 0x00568C70,
    "sound_backend_update": 0x00568F90,
    "sound_backend_release_unreferenced": 0x00569010,
    "sound_find_or_register": 0x005C0220,
    "sound_load_entry": 0x005C04C0,
    "backend_update": 0x005C07C0,
    "backend_release_unreferenced": 0x005C07D0,
    "voice_start_resident": 0x005C07F0,
    "voice_start_streaming": 0x005C08F0,
    "music_start_resident": 0x005C09B0,
    "music_start_streaming": 0x005C0A60,
    "streaming_voice_set_position": 0x005C0B30,
    "backend_voice_stop": 0x005C1250,
    "backend_music_reset": 0x005C1290,
    "backend_music_fade": 0x005C1300,
    "backend_voice_is_playing": 0x005C1340,
    "backend_voice_set_gain": 0x005C1380,
    "backend_voice_set_pan": 0x005C1470,
    "sound_file_probe": 0x005C1740,
    "sound_query_duration_backend": 0x005C1840,
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def disassembly(function):
    result = []
    for ea in idautils.FuncItems(function.start_ea):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        result.append({
            "address": hex_ea(ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        })
    return result


def references(ea, incoming):
    function = ida_funcs.get_func(ea)
    refs = idautils.CodeRefsTo(ea, False) if incoming else [
        target
        for item in idautils.FuncItems(function.start_ea)
        for target in idautils.CodeRefsFrom(item, False)
    ]
    result = []
    seen = set()
    for reference in refs:
        owner = ida_funcs.get_func(reference)
        if not owner or owner.start_ea in seen:
            continue
        seen.add(owner.start_ea)
        result.append({
            "reference": hex_ea(reference),
            "function_start": hex_ea(owner.start_ea),
            "function_name": ida_funcs.get_func_name(owner.start_ea),
        })
    return result


def data_references(function):
    result = []
    seen = set()
    for item in idautils.FuncItems(function.start_ea):
        for target in idautils.DataRefsFrom(item):
            if target in seen:
                continue
            seen.add(target)
            segment = ida_segment.getseg(target)
            result.append({
                "address": hex_ea(target),
                "name": ida_name.get_name(target) or "",
                "segment": ida_segment.get_segm_name(segment) if segment else "",
            })
    return result


def capture(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
    return {
        "address": hex_ea(ea),
        "name": ida_funcs.get_func_name(ea),
        "comment": ida_funcs.get_func_cmt(function, True) or "",
        "prototype": idc.get_type(ea) or "",
        "pseudocode": decompile(ea),
        "disassembly": disassembly(function),
        "callers": references(ea, True),
        "callees": references(ea, False),
        "data_references": data_references(function),
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    targets = {label: capture(ea) for label, ea in TARGETS.items()}
    neighborhood = [capture(ea) for ea in idautils.Functions(0x005BFE00, 0x005C1B00)]
    report = {
        "input_path": input_path,
        "input_sha256": input_sha256,
        "idb_path": idc.get_idb_path(),
        "targets": targets,
        "backend_neighborhood": neighborhood,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_SOUND_BACKEND_PROBE targets=%d neighborhood=%d sha256=%s"
        % (len(targets), len(neighborhood), input_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
