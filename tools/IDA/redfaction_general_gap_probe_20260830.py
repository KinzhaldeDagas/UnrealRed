"""Read-only evidence probe for the 2026-08-30 general RF.i64 gap pass."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_idp
import ida_lines
import ida_loader
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "ai_attack_range_resolver": 0x00401FD0,
    "common_object_identifier_resolver": 0x0040CE70,
    "entity_has_humanoid_flag": 0x0040D150,
    "entity_has_turret_flag": 0x0040D300,
    "entity_has_jeep_flag": 0x0040D400,
    "rfl_moving_group_section_loader": 0x00480740,
    "event_load_level_handler": 0x004FF1A0,
    "event_load_level_constructor": 0x005034D0,
    "entity_info_find_animation_record_by_name": 0x00420F80,
    "projected_shadow_emit_vertices": 0x005126C0,
    "projected_shadow_clip_polygon": 0x00512A10,
    "projected_shadow_walk_intersecting_geometry": 0x00512E90,
    "projected_shadow_build_and_submit": 0x00512FD0,
    "projected_shadow_initialize": 0x005137F0,
    "projected_shadow_compute_view_fade": 0x00513830,
    "projected_shadow_submit_room": 0x005138E0,
    "projected_shadow_dispatch_frame": 0x00513AB0,
    "nonworld_light_attenuation_linear": 0x00528D80,
    "nonworld_light_attenuation_squared": 0x00528DA0,
    "nonworld_light_attenuation_cosine": 0x00528DD0,
    "nonworld_light_attenuation_sqrt": 0x00528E10,
    "world_face_fullbright_predicate": 0x005395D0,
    "string_object_equals_case_insensitive": 0x00560910,
    "vmesh_compose_prop_world_transform": 0x005651D0,
    "point_within_expanded_aabb": 0x0056AF30,
    "rfa_get_or_load_raw_buffer": 0x005BA510,
    "rfa_morph_sampler": 0x005BAC50,
    "rfa_has_morph_vertices": 0x005BB350,
    "rfa_start_tick": 0x005BB380,
    "rfa_end_tick": 0x005BB3A0,
    "rfa_load_raw_file": 0x005BB510,
    "binary_stream_version_at_least": 0x00592470,
    "binary_stream_read_bool_versioned": 0x0059F840,
    "packed_render_state_dispatcher": 0x005D09C0,
    "renderer_bind_texture_handle": 0x005E3930,
    "renderer_unbind_texture_stage": 0x005E43C0,
}

GLOBALS = {
    "projected_shadows_enabled": 0x00663AD0,
    "projected_shadow_texture": 0x00663AD4,
    "nonworld_light_attenuation_functions": 0x00663B2C,
    "projected_shadow_work_count": 0x00928410,
}

UNMATERIALIZED_RANGES = {
    "rfa_compute_average_translation_rate": (0x005BB3C0, 0x005BB424),
    "rfa_compute_total_rotation_for_seconds": (0x005BB430, 0x005BB4B4),
    "rfa_register_preloaded_buffer": (0x005BB4C0, 0x005BB50C),
}


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def clean_line(text):
    return ida_lines.tag_remove(text or "")


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:500000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def instruction_record(ea):
    size = ida_bytes.get_item_size(ea)
    return {
        "address": hex_ea(ea),
        "bytes": (ida_bytes.get_bytes(ea, size) or b"").hex(),
        "text": clean_line(idc.generate_disasm_line(ea, 0)),
        "repeatable_comment": ida_bytes.get_cmt(ea, True) or "",
    }


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {
            "requested_address": hex_ea(ea),
            "recognized": False,
            "name": idc.get_name(ea) or "",
        }
    start = function.start_ea
    body = ida_bytes.get_bytes(start, function.end_ea - start) or b""
    callers = []
    for reference in idautils.CodeRefsTo(start, False):
        owner = ida_funcs.get_func(reference)
        callers.append({
            "call_site": hex_ea(reference),
            "function_start": hex_ea(owner.start_ea) if owner else None,
            "function_name": ida_funcs.get_func_name(owner.start_ea) if owner else "",
        })
    callees = []
    for item in idautils.FuncItems(start):
        if idc.print_insn_mnem(item).casefold() != "call":
            continue
        target = idc.get_operand_value(item, 0)
        owner = ida_funcs.get_func(target)
        callees.append({
            "call_site": hex_ea(item),
            "target": hex_ea(target),
            "function_start": hex_ea(owner.start_ea) if owner else None,
            "function_name": ida_funcs.get_func_name(owner.start_ea) if owner else "",
        })
    data_references = [hex_ea(reference) for reference in idautils.DataRefsTo(start)]
    return {
        "requested_address": hex_ea(ea),
        "recognized": True,
        "start": hex_ea(start),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(start),
        "prototype": idc.get_type(start) or "",
        "repeatable_comment": ida_funcs.get_func_cmt(function, True) or "",
        "body_sha256": hashlib.sha256(body).hexdigest(),
        "callers": callers,
        "callees": callees,
        "data_references": data_references,
        "pseudocode": decompile(start),
        "disassembly": [instruction_record(item) for item in idautils.FuncItems(start)],
    }


def raw_range_record(start, end):
    function = ida_funcs.get_func(start)
    recognized_function_start = bool(function and function.start_ea == start)
    temporary_function_added = False
    if not recognized_function_start:
        temporary_function_added = bool(ida_funcs.add_func(start, end))
        function = ida_funcs.get_func(start)
    record = {
        "start": hex_ea(start),
        "end": hex_ea(end),
        "recognized_function_start_before_probe": recognized_function_start,
        "temporary_function_added": temporary_function_added,
        "containing_function_start": hex_ea(function.start_ea) if function else None,
        "start_name": idc.get_name(start) or "",
        "code_references": [hex_ea(reference) for reference in idautils.CodeRefsTo(start, False)],
        "data_references": [hex_ea(reference) for reference in idautils.DataRefsTo(start)],
        "bytes_sha256": hashlib.sha256(ida_bytes.get_bytes(start, end - start) or b"").hexdigest(),
        "disassembly": [
            instruction_record(ea)
            for ea in idautils.Heads(start, end)
            if ida_bytes.is_code(ida_bytes.get_flags(ea))
        ],
        "pseudocode": decompile(start) if function and function.start_ea == start else "",
    }
    return record


def global_record(ea):
    references = []
    for reference in idautils.DataRefsTo(ea):
        owner = ida_funcs.get_func(reference)
        references.append({
            "address": hex_ea(reference),
            "function_start": hex_ea(owner.start_ea) if owner else None,
            "function_name": ida_funcs.get_func_name(owner.start_ea) if owner else "",
            "instruction": clean_line(idc.generate_disasm_line(reference, 0)),
        })
    return {
        "address": hex_ea(ea),
        "name": idc.get_name(ea) or "",
        "size": ida_bytes.get_item_size(ea),
        "repeatable_comment": ida_bytes.get_cmt(ea, True) or "",
        "references": references,
    }


def abandon_database():
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected output JSON path")
    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)

    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    idb_path = idc.get_idb_path()
    report = {
        "probe_kind": "read_only_general_decoding_gap",
        "database_flag": "DBFL_TEMP",
        "idb_path": idb_path,
        "idb_sha256_during_probe": sha256_file(idb_path),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "targets": {name: function_record(ea) for name, ea in TARGETS.items()},
        "globals": {name: global_record(ea) for name, ea in GLOBALS.items()},
        "unmaterialized_ranges": {
            name: raw_range_record(start, end)
            for name, (start, end) in UNMATERIALIZED_RANGES.items()
        },
    }
    with open(output_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_GENERAL_GAP_PROBE targets=%d ranges=%d sha256=%s"
        % (len(TARGETS), len(UNMATERIALIZED_RANGES), input_sha256)
    )


try:
    main()
    abandon_database()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    abandon_database()
    idc.qexit(1)
