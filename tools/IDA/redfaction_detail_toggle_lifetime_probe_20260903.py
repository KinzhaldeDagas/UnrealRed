"""Read-only probe for the retail detail-texture toggle and render-state lifetime."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_idaapi
import ida_idp
import ida_lines
import ida_loader
import ida_nalt
import idautils
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
DETAIL_ENABLED = 0x00664A3E
TARGETS = {
    "packed_state_dispatcher": 0x005D09C0,
    "projected_world_light": 0x005E7890,
}
WINDOWS = {
    "trilinear_toggle": (0x005D0850, 0x005D08D5),
    "detail_toggle": (0x005D08E0, 0x005D09B9),
    "generic_detail_vertex_path": (0x005D5220, 0x005D52C0),
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def patched_addresses():
    result = []
    def visitor(ea, _position, _old, _new):
        result.append("0x%08X" % ea)
        return 0
    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return result


def instruction(ea):
    size = ida_bytes.get_item_size(ea)
    return {
        "address": "0x%08X" % ea,
        "bytes": (ida_bytes.get_bytes(ea, size) or b"").hex(),
        "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        "repeatable_comment": idc.get_cmt(ea, True) or "",
    }


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function:
        raise RuntimeError("No function at 0x%08X" % ea)
    start = function.start_ea
    body = ida_bytes.get_bytes(start, function.end_ea - start) or b""
    try:
        pseudocode = str(ida_hexrays.decompile(start))
        error = ""
    except Exception as exc:
        pseudocode = ""
        error = repr(exc)
    callers = []
    for site in idautils.CodeRefsTo(start, False):
        caller = ida_funcs.get_func(site)
        callers.append({
            "site": "0x%08X" % site,
            "function": "0x%08X" % caller.start_ea if caller else "",
            "name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
        })
    return {
        "start": "0x%08X" % start,
        "end": "0x%08X" % function.end_ea,
        "name": ida_funcs.get_func_name(start),
        "type": idc.get_type(start) or "",
        "body_sha256": hashlib.sha256(body).hexdigest(),
        "repeatable_comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": pseudocode,
        "decompile_error": error,
        "callers": callers,
        "disassembly": [instruction(item) for item in idautils.FuncItems(start)],
    }


def main():
    output = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output), exist_ok=True)
    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch")

    refs = []
    ref_functions = set()
    for ea in idautils.DataRefsTo(DETAIL_ENABLED):
        function = ida_funcs.get_func(ea)
        refs.append({
            "instruction": instruction(ea),
            "function": "0x%08X" % function.start_ea if function else "",
            "name": ida_funcs.get_func_name(function.start_ea) if function else "",
        })
        if function:
            ref_functions.add(function.start_ea)

    targets = dict(TARGETS)
    for ea in sorted(ref_functions):
        targets.setdefault("detail_ref_%08X" % ea, ea)
    report = {
        "probe_kind": "read_only_detail_toggle_lifetime",
        "database": idc.get_idb_path(),
        "input_sha256": input_sha,
        "patched_bytes": patched_addresses(),
        "detail_global": "0x%08X" % DETAIL_ENABLED,
        "detail_global_refs": refs,
        "targets": {label: function_record(ea) for label, ea in targets.items()},
        "windows": {
            label: {
                "start": "0x%08X" % start,
                "end": "0x%08X" % end,
                "start_name": idc.get_name(start) or "",
                "body_sha256": hashlib.sha256(ida_bytes.get_bytes(start, end - start) or b"").hexdigest(),
                "instructions": [instruction(ea) for ea in idautils.Heads(start, end)],
            }
            for label, (start, end) in WINDOWS.items()
        },
        "window_entry_refs": {
            label: {
                "code": [instruction(site) for site in idautils.CodeRefsTo(start, False)],
                "data": [instruction(site) for site in idautils.DataRefsTo(start)],
            }
            for label, (start, _end) in WINDOWS.items()
        },
        "initial_values": {
            "detail_enabled": ida_bytes.get_byte(DETAIL_ENABLED),
            "stage0_lod_bias_bits": ida_bytes.get_dword(0x00664A48),
            "detail_lod_bias_bits": ida_bytes.get_dword(0x00646D04),
        },
    }
    with open(output, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_DETAIL_TOGGLE_PROBE targets=%d refs=%d patches=%d" %
          (len(targets), len(refs), len(report["patched_bytes"])))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
