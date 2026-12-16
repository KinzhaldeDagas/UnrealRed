import json
import os
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


NETWORK_RANGE_START = 0x00401000
NETWORK_RANGE_END = 0x00610000
INTERESTING_IMMEDIATES = {0x29, 0x67, 0x64, 0x84}
GEOMOD_CALLEES = {
    0x00449D20,
    0x00449D90,
    0x0044A0D0,
    0x00484780,
    0x00484920,
    0x00484E60,
    0x0049BDD0,
}
EXPLICIT_TARGETS = {0x004A0070}


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(function_ea, include_pseudocode=True):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {"address": hex_ea(function_ea), "missing": True}

    called_targets = {}
    immediate_sites = []
    disassembly = []
    for item_ea in idautils.FuncItems(function.start_ea):
        text = ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or "")
        disassembly.append({"address": hex_ea(item_ea), "text": text})
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee:
                called_targets.setdefault(callee.start_ea, []).append(item_ea)
        for operand_index in range(8):
            if idc.get_operand_type(item_ea, operand_index) == idc.o_imm:
                value = idc.get_operand_value(item_ea, operand_index)
                if value in INTERESTING_IMMEDIATES:
                    immediate_sites.append(
                        {
                            "address": hex_ea(item_ea),
                            "operand": operand_index,
                            "value": value,
                            "text": text,
                        }
                    )

    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.append(
                {
                    "address": hex_ea(caller.start_ea),
                    "name": ida_funcs.get_func_name(caller.start_ea),
                    "site": hex_ea(reference_ea),
                }
            )

    return {
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": callers,
        "callees": [
            {
                "address": hex_ea(callee_ea),
                "name": ida_funcs.get_func_name(callee_ea),
                "sites": [hex_ea(site) for site in sites],
            }
            for callee_ea, sites in sorted(called_targets.items())
        ],
        "immediate_sites": immediate_sites,
        "pseudocode": decompile(function.start_ea) if include_pseudocode else "",
        "disassembly": disassembly,
    }


def discover_candidates():
    immediate_functions = set()
    geomod_callers = set()
    switch_candidates = set()
    operation_layout_candidates = set()

    for function_ea in idautils.Functions(NETWORK_RANGE_START, NETWORK_RANGE_END):
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        has_interesting_immediate = False
        calls_geomod = False
        for item_ea in idautils.FuncItems(function.start_ea):
            for operand_index in range(8):
                if idc.get_operand_type(item_ea, operand_index) == idc.o_imm:
                    if idc.get_operand_value(item_ea, operand_index) in INTERESTING_IMMEDIATES:
                        has_interesting_immediate = True
            if any(
                target_ea in GEOMOD_CALLEES
                for target_ea in idautils.CodeRefsFrom(item_ea, False)
            ):
                calls_geomod = True
        if has_interesting_immediate:
            immediate_functions.add(function.start_ea)
        if calls_geomod:
            geomod_callers.add(function.start_ea)

        pseudocode = decompile(function.start_ea)
        if any(
            marker in pseudocode
            for marker in ("case 41:", "== 41", "!= 41", "0x29")
        ):
            switch_candidates.add(function.start_ea)
        if all(
            marker in pseudocode
            for marker in ("+ 56", "+ 60", "+ 76", "+ 96")
        ):
            operation_layout_candidates.add(function.start_ea)

    selected = (
        immediate_functions
        | geomod_callers
        | switch_candidates
        | operation_layout_candidates
        | EXPLICIT_TARGETS
    )
    target_xrefs = {}
    for target_ea in sorted(GEOMOD_CALLEES | EXPLICIT_TARGETS):
        target_xrefs[hex_ea(target_ea)] = {
            "name": ida_funcs.get_func_name(target_ea),
            "code_refs": [hex_ea(ea) for ea in idautils.CodeRefsTo(target_ea, False)],
            "data_refs": [hex_ea(ea) for ea in idautils.DataRefsTo(target_ea)],
        }

    return {
        "immediate_functions": [hex_ea(ea) for ea in sorted(immediate_functions)],
        "geomod_callers": [hex_ea(ea) for ea in sorted(geomod_callers)],
        "switch_candidates": [hex_ea(ea) for ea in sorted(switch_candidates)],
        "operation_layout_candidates": [
            hex_ea(ea) for ea in sorted(operation_layout_candidates)
        ],
        "functions": {
            hex_ea(ea): function_record(ea)
            for ea in sorted(selected)
        },
        "target_xrefs": target_xrefs,
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    report = discover_candidates()
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_GEOMOD_NETWORK_DISCOVERY immediate=%d geomod=%d switch=%d layout=%d selected=%d"
        % (
            len(report["immediate_functions"]),
            len(report["geomod_callers"]),
            len(report["switch_candidates"]),
            len(report["operation_layout_candidates"]),
            len(report["functions"]),
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
