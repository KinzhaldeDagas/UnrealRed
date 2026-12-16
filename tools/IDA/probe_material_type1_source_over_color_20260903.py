"""Read-only RF.i64 probe for type-1 fixed-function color composition."""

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
import ida_nalt
import ida_ua
import idautils
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
FUNCTIONS = (
    0x005D09C0,  # packed render-state dispatcher
    0x005D3FF0,  # immediate polygon converter/draw
    0x005D78B0,  # mesh material consumer
)
RANGES = (
    (0x005D09C0, 0x005D0D80),
    (0x005D23E0, 0x005D2660),
    (0x005D3FF0, 0x005D4257),
    (0x005D8430, 0x005D8970),
)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def decompile(ea):
    try:
        return str(ida_hexrays.decompile(ea))
    except Exception as exc:
        return "<decompile failed: %s>" % exc


def instructions(start, end):
    result = []
    for ea in idautils.Heads(start, end):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            continue
        size = ida_bytes.get_item_size(ea)
        result.append({
            "address": "0x%08X" % ea,
            "bytes": (ida_bytes.get_bytes(ea, size) or b"").hex(),
            "text": ida_lines.tag_remove(idc.generate_disasm_line(ea, 0) or ""),
        })
    return result


def main():
    report_path = os.path.abspath(idc.ARGV[1])
    ida_auto.auto_wait()
    input_sha = sha256_file(ida_nalt.get_input_file_path())
    if input_sha != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch")

    functions = []
    for ea in FUNCTIONS:
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            raise RuntimeError("Function boundary missing at 0x%08X" % ea)
        body = ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b""
        functions.append({
            "start": "0x%08X" % function.start_ea,
            "end": "0x%08X" % function.end_ea,
            "name": ida_funcs.get_func_name(ea),
            "body_sha256": hashlib.sha256(body).hexdigest(),
            "pseudocode": decompile(ea),
            "xrefs_to": ["0x%08X" % x.frm for x in idautils.XrefsTo(ea, 0)],
        })

    patched = []
    ida_bytes.visit_patched_bytes(
        0,
        ida_idaapi.BADADDR,
        lambda ea, _fp, _ov, _pv: patched.append("0x%08X" % ea) or 0,
    )
    report = {
        "database": idc.get_idb_path(),
        "input_sha256": input_sha,
        "patched_bytes": patched,
        "functions": functions,
        "instruction_ranges": [
            {
                "start": "0x%08X" % start,
                "end": "0x%08X" % end,
                "instructions": instructions(start, end),
            }
            for start, end in RANGES
        ],
    }
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print("UNREALRED_MATERIAL_TYPE1_COLOR_PROBE functions=%d ranges=%d patches=%d" % (
        len(functions), len(RANGES), len(patched)))


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
