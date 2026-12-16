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
    "vfx_load": 0x005CAF80,
    "vfx_object_read": 0x005B2960,
    "vfx_object_read_legacy": 0x005B4B30,
    "vfx_finalize": 0x005CD9D0,
    "vfx_object_render": 0x005CE120,
    "vfx_asset_load": 0x005641A0,
    "vfx_instance_create": 0x00564F90,
    "vfx_object_update": 0x00595D60,
    "reader_versioned_dword": 0x0059F9F0,
    "reader_version_at_least": 0x00592470,
    "reader_skip_chunk": 0x005933F0,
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
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        }
        for ea in idautils.FuncItems(function.start_ea)
        if ida_bytes.is_code(ida_bytes.get_flags(ea))
    ]


def direct_callees(function):
    result = {}
    if not function:
        return result
    for ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(ea, False):
            target = ida_funcs.get_func(target_ea)
            if not target or target.start_ea == function.start_ea:
                continue
            key = hex_ea(target.start_ea)
            record = result.setdefault(
                key,
                {
                    "start": key,
                    "name": ida_funcs.get_func_name(target.start_ea),
                    "call_sites": [],
                },
            )
            record["call_sites"].append(hex_ea(ea))
    return result


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    targets = {}
    all_direct_callees = {}
    for label, address in TARGETS.items():
        function = ida_funcs.get_func(address)
        if not function:
            continue
        callees = direct_callees(function)
        all_direct_callees.update(callees)
        targets[label] = {
            "address": hex_ea(address),
            "start": hex_ea(function.start_ea),
            "name": ida_funcs.get_func_name(function.start_ea),
            "pseudocode": decompile(function.start_ea),
            "disassembly": disassembly(function),
            "callees": callees,
        }

    callee_functions = {}
    for start_text, record in sorted(all_direct_callees.items()):
        start = int(start_text, 16)
        # Runtime/CRT helpers add noise. VFX and adjacent geometry code lives in
        # the 0x59xxxx-0x5Fxxxx range; preserve small RF math helpers as names.
        include_pseudocode = 0x00590000 <= start < 0x00600000
        callee_functions[start_text] = {
            **record,
            "pseudocode": decompile(start) if include_pseudocode else "",
        }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(
            {
                "idb_path": idc.get_idb_path(),
                "targets": targets,
                "callee_functions": callee_functions,
            },
            report_file,
            indent=2,
            sort_keys=True,
        )
    print("UNREALRED_IDA_VFX_OBJECT_TARGETS=%d" % len(targets))
    print("UNREALRED_IDA_VFX_OBJECT_CALLEES=%d" % len(callee_functions))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
