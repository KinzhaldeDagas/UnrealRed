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
    "emitter_definition_constructor": 0x0043FFD0,
    "explosion_definition_parser": 0x004C1AA0,
    "explosion_table_loader": 0x004C1E30,
    "emitter_table_loader": 0x004CD7A0,
    "emitter_definition_lookup": 0x004CE330,
    "emitter_definition_parser": 0x004CE380,
    "particle_spawn": 0x004CD100,
    "emitter_spawn_due_particles": 0x004CD520,
    "emitter_choose_alternate_state_duration": 0x004CD960,
    "emitter_runtime_initialize": 0x004CDAA0,
    "emitter_runtime_process": 0x004CDF40,
    "emitter_runtime_start": 0x004CE070,
    "emitter_runtime_create": 0x004CEC90,
    "emitter_runtime_stop": 0x004CEDE0,
    "scaled_emitter_template": 0x004C2690,
    "projectile_create": 0x0050EBB0,
    "projectile_contact_effect": 0x0050B0D0,
    "projectile_explosion": 0x0050BC70,
    "projectile_finish": 0x0050C0C0,
    "projectile_lifetime_update": 0x0050D850,
    "vclip_lookup": 0x00507610,
}

IMPACT_CALL_SITES = (
    0x0042B99D,
    0x0050BC4F,
    0x0050C334,
    0x0050D007,
    0x0050D112,
    0x0050D2C9,
)

GLOBALS = {
    "explosion_definitions": 0x00813C20,
    "explosion_definition_count": 0x00814348,
    "emitter_definition_pointers": 0x00867800,
    "emitter_definition_count": 0x00867904,
    "active_emitter_list_head": 0x00867A54,
    "free_emitter_list_head": 0x00867E20,
    "active_emitter_count": 0x00867900,
}

STRING_FRAGMENTS = (
    "$spawn_radius:",
    "$min_spawn_delay:",
    "$max_spawn_delay:",
    "$emitter_flags:",
    "$min_life_secs:",
    "$max_life_secs:",
    "$growth_rate:",
    "$gravity_scale:",
    "$particle color:",
    "$particle color dest:",
    "$particle flags:",
    "$swirliness:",
    "$Explosion_play_time:",
    "+process_per_frame:",
    "+play_time_factor:",
    "$Sparks_Emitter:",
)


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:180000] if result else ""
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


def string_references():
    records = []
    function_starts = set()
    for string in idautils.Strings():
        value = str(string)
        if not any(fragment.lower() in value.lower() for fragment in STRING_FRAGMENTS):
            continue
        references = []
        for reference_ea in sorted(set(idautils.DataRefsTo(string.ea))):
            function = ida_funcs.get_func(reference_ea)
            if function:
                function_starts.add(function.start_ea)
            references.append(
                {
                    "address": hex_ea(reference_ea),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                }
            )
        records.append({"value": value, "address": hex_ea(string.ea), "references": references})
    return records, function_starts


def global_references():
    records = {}
    function_starts = set()
    for label, global_ea in GLOBALS.items():
        references = []
        for reference_ea in sorted(set(idautils.DataRefsTo(global_ea)) | set(idautils.CodeRefsTo(global_ea, False))):
            function = ida_funcs.get_func(reference_ea)
            if function:
                function_starts.add(function.start_ea)
            references.append(
                {
                    "address": hex_ea(reference_ea),
                    "instruction": ida_lines.tag_remove(idc.generate_disasm_line(reference_ea, 0) or ""),
                    "function_start": hex_ea(function.start_ea) if function else "",
                    "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
                }
            )
        records[label] = {"address": hex_ea(global_ea), "references": references}
    return records, function_starts


def impact_dispatch_targets():
    records = []
    function_starts = set()
    for call_ea in IMPACT_CALL_SITES:
        caller = ida_funcs.get_func(call_ea)
        target_ea = idc.get_operand_value(call_ea, 0)
        callee = ida_funcs.get_func(target_ea)
        if caller:
            function_starts.add(caller.start_ea)
        if callee:
            function_starts.add(callee.start_ea)
        records.append(
            {
                "call_site": hex_ea(call_ea),
                "instruction": ida_lines.tag_remove(idc.generate_disasm_line(call_ea, 0) or ""),
                "caller_start": hex_ea(caller.start_ea) if caller else "",
                "caller_name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
                "target": hex_ea(target_ea),
                "target_start": hex_ea(callee.start_ea) if callee else "",
                "target_name": ida_funcs.get_func_name(callee.start_ea) if callee else "",
            }
        )
    return records, function_starts


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    strings, string_functions = string_references()
    globals_report, global_functions = global_references()
    dispatches, dispatch_functions = impact_dispatch_targets()
    target_functions = set(TARGETS.values())
    all_function_starts = set()
    for ea in target_functions | string_functions | global_functions | dispatch_functions:
        function = ida_funcs.get_func(ea)
        if function:
            all_function_starts.add(function.start_ea)

    # Include direct callers of the emitter creation and impact dispatcher;
    # these own attachment mode, process-per-frame loops, and effect expiry.
    expansion_roots = set(all_function_starts)
    for root_ea in expansion_roots:
        for reference_ea in idautils.CodeRefsTo(root_ea, False):
            caller = ida_funcs.get_func(reference_ea)
            if caller:
                all_function_starts.add(caller.start_ea)

    functions = {}
    for function_start in sorted(all_function_starts):
        record = function_record(function_start, function_start in target_functions or function_start in dispatch_functions)
        if record:
            functions[hex_ea(function_start)] = record

    report = {
        "idb_path": idc.get_idb_path(),
        "targets": {label: hex_ea(ea) for label, ea in TARGETS.items()},
        "impact_dispatches": dispatches,
        "strings": strings,
        "globals": globals_report,
        "functions": functions,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print("UNREALRED_IDA_PARTICLE_FUNCTIONS=%d" % len(functions))
    print("UNREALRED_IDA_PARTICLE_DISPATCHES=%d" % len(dispatches))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
