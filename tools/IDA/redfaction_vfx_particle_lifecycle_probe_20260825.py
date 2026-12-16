"""Probe RF.exe particle-emitter timing, parent motion, and contact lifecycle."""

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
    "particle_pool_update": 0x004CB200,
    "particle_spawn": 0x004CD100,
    "emitter_spawn_due_particle": 0x004CD520,
    "emitter_choose_alternate_duration": 0x004CD960,
    "emitter_runtime_initialize": 0x004CDAA0,
    "emitter_runtime_apply_frame": 0x004CDEE0,
    "emitter_runtime_process": 0x004CDF40,
    "emitter_runtime_start": 0x004CE070,
    "emitter_runtime_stop": 0x004CE0B0,
    "emitter_definition_parse": 0x004CE380,
    "emitter_runtime_create": 0x004CEC90,
    "emitter_runtime_destroy": 0x004CEDE0,
}

PARTICLE_RUNTIME_START = 0x004CB000
PARTICLE_RUNTIME_END = 0x004CF000
PARTICLE_GLOBAL_START = 0x00866000
PARTICLE_GLOBAL_END = 0x00868000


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
    global_references = []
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
            if PARTICLE_GLOBAL_START <= target_ea < PARTICLE_GLOBAL_END:
                global_references.append({
                    "reference": hex_ea(item_ea),
                    "target": hex_ea(target_ea),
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
        "particle_global_references": global_references,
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

    function_starts = set(TARGETS.values())
    for function_ea in idautils.Functions(PARTICLE_RUNTIME_START, PARTICLE_RUNTIME_END):
        function_starts.add(function_ea)

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "targets": {label: hex_ea(ea) for label, ea in TARGETS.items()},
        "functions": {
            hex_ea(ea): function_record(ea)
            for ea in sorted(function_starts)
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_VFX_PARTICLE_LIFECYCLE_PROBE functions=%d sha256=%s"
        % (len(report["functions"]), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
