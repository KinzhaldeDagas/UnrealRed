import json
import os
import traceback

import ida_auto
import ida_funcs
import ida_hexrays
import ida_lines
import idautils
import idc


LIGHT_CODE_START = 0x0047A000
LIGHT_CODE_END = 0x0047C000
RENDERER_CODE_START = 0x00526000
RENDERER_CODE_END = 0x00529000


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:50000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_disassembly(function):
    return [
        {
            "address": hex_ea(item_ea),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
        }
        for item_ea in idautils.FuncItems(function.start_ea)
    ]


def collect_direct_calls(function):
    calls = []
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            if ida_funcs.get_func(target_ea):
                calls.append(
                    {
                        "call_site": hex_ea(item_ea),
                        "target": hex_ea(target_ea),
                        "target_name": ida_funcs.get_func_name(target_ea),
                    }
                )
    return calls


def collect_callers(function_ea):
    callers = []
    for call_ea in idautils.CodeRefsTo(function_ea, False):
        function = ida_funcs.get_func(call_ea)
        if function:
            callers.append(
                {
                    "call_site": hex_ea(call_ea),
                    "function_start": hex_ea(function.start_ea),
                    "function_name": ida_funcs.get_func_name(function.start_ea),
                    "pseudocode": decompile(function.start_ea),
                }
            )
    return callers


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path as the first script argument.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    hexrays_available = ida_hexrays.init_hexrays_plugin()

    functions = []
    renderer_targets = set()
    for function_ea in idautils.Functions(LIGHT_CODE_START, LIGHT_CODE_END):
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue

        direct_calls = collect_direct_calls(function)
        renderer_calls = [
            call
            for call in direct_calls
            if RENDERER_CODE_START <= int(call["target"], 16) < RENDERER_CODE_END
        ]
        if not renderer_calls:
            continue

        for call in renderer_calls:
            renderer_targets.add(int(call["target"], 16))
        functions.append(
            {
                "start": hex_ea(function.start_ea),
                "name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": decompile(function.start_ea) if hexrays_available else "",
                "disassembly": collect_disassembly(function),
                "renderer_calls": renderer_calls,
                "callers": collect_callers(function.start_ea),
            }
        )

    renderers = []
    for target_ea in sorted(renderer_targets):
        function = ida_funcs.get_func(target_ea)
        if not function:
            continue
        renderers.append(
            {
                "start": hex_ea(function.start_ea),
                "name": ida_funcs.get_func_name(function.start_ea),
                "pseudocode": decompile(function.start_ea) if hexrays_available else "",
                "disassembly": collect_disassembly(function),
            }
        )

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "hexrays_available": bool(hexrays_available),
                "light_code_range": [hex_ea(LIGHT_CODE_START), hex_ea(LIGHT_CODE_END)],
                "renderer_code_range": [hex_ea(RENDERER_CODE_START), hex_ea(RENDERER_CODE_END)],
                "functions": functions,
                "renderers": renderers,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )

    print(
        "UNREALRED_IDA_RFL_LIGHT_UPDATE functions=%d renderers=%d"
        % (len(functions), len(renderers))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
