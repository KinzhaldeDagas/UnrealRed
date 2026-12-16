"""Probe RF.exe linked switch-clutter activation and reset ownership."""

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
    "clutter_class_parse_or_finalize_skins": 0x00414520,
    "clutter_find_by_uid": 0x00415D20,
    "clutter_apply_mesh_filename": 0x00415DF0,
    "clutter_link_activate_or_reset": 0x00415EF0,
    "clutter_class_mesh_at_index": 0x004170B0,
    "clutter_runtime_create": 0x00415190,
    "model_apply_skin_handle": 0x0041B9C0,
    "object_publish_skin_name": 0x004BD0D0,
    "rfl_clutter_section_load": 0x004829E0,
    "trigger_global_lifecycle_update": 0x00504350,
    "trigger_runtime_activate": 0x005054C0,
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
    for item_ea in idautils.FuncItems(start):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target = ida_funcs.get_func(target_ea)
            if target:
                callees.append({
                    "reference": hex_ea(item_ea),
                    "function_start": hex_ea(target.start_ea),
                    "function_name": ida_funcs.get_func_name(target.start_ea),
                })
    return {
        "address": hex_ea(ea),
        "function_start": hex_ea(start),
        "function_name": ida_funcs.get_func_name(start),
        "function_comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(start),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            }
            for item_ea in idautils.FuncItems(start)
            if ida_bytes.is_code(ida_bytes.get_flags(item_ea))
        ],
        "callers": callers,
        "callees": callees,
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

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)


try:
    main()
except Exception:
    traceback.print_exc()
    idc.qexit(1)
idc.qexit(0)
