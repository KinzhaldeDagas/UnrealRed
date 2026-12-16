"""Read-only probe for RF's non-world reflection-coordinate path."""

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
TARGETS = {
    "vector_subtract": 0x0040CF10,
    "reflection_coordinate_helper": 0x0052A870,
    "suspected_angular_helper": 0x0052AA50,
    "angular_helper_core": 0x0052AA70,
    "runtime_angular_core": 0x0060ACBA,
    "mesh_face_consumer": 0x005D78B0,
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def patched_addresses():
    result = []
    def visitor(ea, _file_position, _original_value, _patched_value):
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
        "comment": idc.get_cmt(ea, False) or "",
    }


def function_record(label, ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing function at 0x%08X" % ea)
    body = ida_bytes.get_bytes(ea, function.end_ea - ea) or b""
    try:
        pseudocode = str(ida_hexrays.decompile(ea))
        error = ""
    except Exception as exc:
        pseudocode = ""
        error = repr(exc)
    callers = []
    for site in idautils.CodeRefsTo(ea, False):
        caller = ida_funcs.get_func(site)
        callers.append({
            "site": "0x%08X" % site,
            "function": "0x%08X" % caller.start_ea if caller else "",
            "name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
        })
    callees = []
    seen = set()
    for site in idautils.FuncItems(ea):
        for target in idautils.CodeRefsFrom(site, False):
            callee = ida_funcs.get_func(target)
            if not callee or callee.start_ea == ea or (site, callee.start_ea) in seen:
                continue
            seen.add((site, callee.start_ea))
            callees.append({
                "site": "0x%08X" % site,
                "function": "0x%08X" % callee.start_ea,
                "name": ida_funcs.get_func_name(callee.start_ea),
            })
    return {
        "label": label,
        "start": "0x%08X" % ea,
        "end": "0x%08X" % function.end_ea,
        "name": ida_funcs.get_func_name(ea),
        "type": idc.get_type(ea) or "",
        "body_sha256": hashlib.sha256(body).hexdigest(),
        "repeatable_comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": pseudocode,
        "decompile_error": error,
        "callers": callers,
        "callees": callees,
        "disassembly": [instruction(item) for item in idautils.FuncItems(ea)],
    }


def main():
    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha)
    report = {
        "probe_kind": "read_only_reflection_uv_decode",
        "database": idc.get_idb_path(),
        "input_sha256": input_sha,
        "patched_bytes": patched_addresses(),
        "targets": {label: function_record(label, ea) for label, ea in TARGETS.items()},
        "angular_dispatch_table": [],
    }
    for index in range(16):
        slot = 0x00665D60 + 4 * index
        value = ida_bytes.get_dword(slot)
        function = ida_funcs.get_func(value)
        report["angular_dispatch_table"].append({
            "slot": "0x%08X" % slot,
            "value": "0x%08X" % value,
            "name": idc.get_name(value) or "",
            "function": "0x%08X" % function.start_ea if function else "",
            "function_name": ida_funcs.get_func_name(function.start_ea) if function else "",
        })
    with open(output_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_REFLECTION_UV_PROBE targets=%d patches=%d" % (len(TARGETS), len(report["patched_bytes"])))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
