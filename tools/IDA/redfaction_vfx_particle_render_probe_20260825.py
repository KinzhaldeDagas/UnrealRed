"""Probe RF.exe particle render submission, glow blending, and VBM frame selection."""

import hashlib
import json
import os
import struct
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

# These globals are established by the verified particle-pool init/update pass.
PARTICLE_GLOBALS = {
    "particle_rendered_count": 0x008377F0,
    "primary_live_list": 0x00866680,
    "secondary_live_list": 0x0086677C,
    "detached_live_list": 0x00867C60,
    "standard_billboard_render_state": 0x0187CC80,
    "glow_billboard_render_state": 0x0187CC84,
}

TARGETS = {
    "particle_render_visibility_gate": 0x004CA7C0,
    "particle_render_callback_gate": 0x004CA7F0,
    "particle_render_room_callback": 0x004CA800,
    "particle_render_room_submission": 0x004CA820,
    "particle_render_billboard": 0x004CA8D0,
    "particle_damage_overlap_test": 0x004CAB30,
    "particle_render_system_initialize": 0x004CACD0,
    "particle_render_global_lists_submit": 0x004CD010,
    "particle_render_emitter_list": 0x004CEBB0,
    "particle_render_emitter_submit": 0x004CEC00,
    "bitmap_animation_metadata_query": 0x00574AA0,
    "vbm_bitmap_sequence_load": 0x005763A0,
}

CONSTANTS = {
    "particle_loop_frame_clock": (0x0063BE00, "double"),
    "particle_frame_rounding_bias": (0x00630FB8, "double"),
}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def read_constant(ea, value_type):
    if value_type == "double":
        raw = ida_bytes.get_bytes(ea, 8)
        if not raw or len(raw) != 8:
            raise RuntimeError("Unable to read double at %s" % hex_ea(ea))
        return struct.unpack("<d", raw)[0]
    return ida_bytes.get_dword(ea)


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        return {"address": hex_ea(ea), "function_start": "", "function_name": ""}

    start = function.start_ea
    callers = []
    for reference_ea in idautils.CodeRefsTo(start, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append({
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea),
                "function_name": ida_funcs.get_func_name(caller.start_ea),
            })

    callees = []
    data_references = []
    disassembly = []
    for item_ea in idautils.FuncItems(start):
        if ida_bytes.is_code(ida_bytes.get_flags(item_ea)):
            disassembly.append({
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            })
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target = ida_funcs.get_func(target_ea)
            if target:
                callees.append({
                    "reference": hex_ea(item_ea),
                    "function_start": hex_ea(target.start_ea),
                    "function_name": ida_funcs.get_func_name(target.start_ea),
                })
        for target_ea in idautils.DataRefsFrom(item_ea):
            data_references.append({
                "reference": hex_ea(item_ea),
                "target": hex_ea(target_ea),
                "target_name": idc.get_name(target_ea) or "",
            })

    return {
        "address": hex_ea(ea),
        "function_start": hex_ea(start),
        "function_name": ida_funcs.get_func_name(start),
        "function_comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(start),
        "disassembly": disassembly,
        "callers": callers,
        "callees": callees,
        "data_references": data_references,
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

    global_xrefs = {}
    function_starts = set()
    for label, global_ea in PARTICLE_GLOBALS.items():
        refs = []
        for xref in idautils.XrefsTo(global_ea, 0):
            owner = ida_funcs.get_func(xref.frm)
            refs.append({
                "reference": hex_ea(xref.frm),
                "function_start": hex_ea(owner.start_ea) if owner else "",
                "function_name": ida_funcs.get_func_name(owner.start_ea) if owner else "",
                "type": xref.type,
            })
            if owner:
                function_starts.add(owner.start_ea)
        global_xrefs[label] = {
            "address": hex_ea(global_ea),
            "references": refs,
        }

    # Include one call-graph edge around every direct owner so render-state and
    # bitmap-frame helpers are captured without sweeping unrelated executable code.
    function_starts.update(TARGETS.values())
    direct_owners = set(function_starts)
    for owner_ea in direct_owners:
        for reference_ea in idautils.CodeRefsTo(owner_ea, False):
            caller = ida_funcs.get_func(reference_ea)
            if caller:
                function_starts.add(caller.start_ea)
        for item_ea in idautils.FuncItems(owner_ea):
            for target_ea in idautils.CodeRefsFrom(item_ea, False):
                callee = ida_funcs.get_func(target_ea)
                if callee:
                    function_starts.add(callee.start_ea)

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "particle_globals": {
            label: {
                "address": hex_ea(ea),
                "initial_dword": ida_bytes.get_dword(ea),
            }
            for label, ea in PARTICLE_GLOBALS.items()
        },
        "targets": {label: hex_ea(ea) for label, ea in TARGETS.items()},
        "constants": {
            label: {
                "address": hex_ea(ea),
                "type": value_type,
                "value": read_constant(ea, value_type),
            }
            for label, (ea, value_type) in CONSTANTS.items()
        },
        "global_xrefs": global_xrefs,
        "functions": {
            hex_ea(ea): function_record(ea)
            for ea in sorted(function_starts)
        },
        "render_state_initializer_window": [
            {
                "address": hex_ea(ea),
                "text": idc.generate_disasm_line(ea, 0) or "",
            }
            for ea in idautils.Heads(0x0062DF50, 0x0062DFD0)
        ],
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_VFX_PARTICLE_RENDER_PROBE functions=%d sha256=%s"
        % (len(report["functions"]), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
