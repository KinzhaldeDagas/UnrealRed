"""Read-only probe for RF gameplay-HUD coordinate profile ownership."""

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
TARGETS = {
    "layout_profile_select_width": 0x0044A580,
    "hud_table_load": 0x0044A610,
    "layout_profile_parse": 0x0044A860,
    "hud_initialize": 0x0044A8D0,
}
PROFILE_BLOCKS = {
    "active": 0x006EDF10,
    "800x600": 0x006EE098,
    "1024x768": 0x006EE218,
    "1280x1024": 0x006EE398,
    "640x480": 0x006EE518,
}
PROFILE_SIZE_BYTES = 0x180


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:100000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing expected function at %s" % hex_ea(ea))
    return {
        "address": hex_ea(ea),
        "function_name": ida_funcs.get_func_name(ea),
        "function_comment": ida_funcs.get_func_cmt(function, True) or "",
        "pseudocode": decompile(ea),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": idc.generate_disasm_line(item_ea, 0) or "",
            }
            for item_ea in idautils.FuncItems(ea)
            if ida_bytes.is_code(ida_bytes.get_flags(item_ea))
        ],
        "callers": [
            {
                "reference": hex_ea(reference_ea),
                "function_start": hex_ea(ida_funcs.get_func(reference_ea).start_ea),
                "function_name": ida_funcs.get_func_name(
                    ida_funcs.get_func(reference_ea).start_ea),
            }
            for reference_ea in idautils.CodeRefsTo(ea, False)
            if ida_funcs.get_func(reference_ea)
        ],
    }


def profile_record(ea):
    raw = ida_bytes.get_bytes(ea, PROFILE_SIZE_BYTES)
    if raw is None or len(raw) != PROFILE_SIZE_BYTES:
        raise RuntimeError("Unable to read profile block at %s" % hex_ea(ea))
    values = struct.unpack("<96i", raw)
    coordinates = [[values[index], values[index + 1]] for index in range(0, 96, 2)]
    return {
        "address": hex_ea(ea),
        "size_bytes": len(raw),
        "sha256": hashlib.sha256(raw).hexdigest(),
        "coordinates": coordinates,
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
        "profile_size_bytes": PROFILE_SIZE_BYTES,
        "targets": {label: function_record(ea) for label, ea in TARGETS.items()},
        "profile_blocks": {
            label: profile_record(ea) for label, ea in PROFILE_BLOCKS.items()
        },
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_HUD_LAYOUT_PROFILE_PROBE functions=%d blocks=%d sha256=%s"
        % (len(TARGETS), len(PROFILE_BLOCKS), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
