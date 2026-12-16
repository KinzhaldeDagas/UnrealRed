"""Clean-reopen verification for persisted RF HUD layout-profile evidence."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
EXPECTED_PROFILE_SHA256 = "a292bc4a1d8d3caa7dd32d1858f7d642a27373526b84cde7df8634faad708d2a"
MARKER = "UNREALRED VERIFIED [hud-layout-profile]"
FUNCTION_NAMES = {
    0x0044A580: "rf_hud_layout_profile_select_width",
    0x0044A610: "rf_hud_table_load_and_select_profile",
    0x0044A860: "rf_hud_layout_profile_parse_coordinates",
    0x0044A8D0: "rf_hud_initialize",
}
INSTRUCTION_ADDRESSES = [
    0x0044A58C,
    0x0044A59E,
    0x0044A5A7,
    0x0044A5B2,
    0x0044A5BD,
    0x0044A5D0,
    0x0044A5E3,
    0x0044A5F6,
    0x0044A607,
    0x0044A793,
    0x0044A7B9,
    0x0044A7DF,
    0x0044A805,
    0x0044A828,
    0x0044A86D,
    0x0044A88C,
    0x0044A8A2,
    0x0044A8B3,
    0x0044A8FF,
]
DATA_NAMES = {
    0x006EDF10: "rf_hud_active_layout_coordinates",
    0x006EE098: "rf_hud_layout_coordinates_800x600",
    0x006EE218: "rf_hud_layout_coordinates_1024x768",
    0x006EE398: "rf_hud_layout_coordinates_1280x1024",
    0x006EE518: "rf_hud_layout_coordinates_640x480",
}
PROFILE_SIZE_BYTES = 0x180


def hex_ea(ea):
    return "0x%08X" % ea


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    input_path = ida_nalt.get_input_file_path()
    with open(input_path, "rb") as input_file:
        input_sha256 = hashlib.sha256(input_file.read()).hexdigest()
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    failures = []
    functions = []
    for ea, expected_name in sorted(FUNCTION_NAMES.items()):
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea) if function else ""
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        if not function or function.start_ea != ea:
            failures.append("missing function %s" % hex_ea(ea))
        if actual_name != expected_name:
            failures.append("function name %s expected=%s actual=%s" % (hex_ea(ea), expected_name, actual_name))
        if MARKER not in (comment or ""):
            failures.append("function marker missing %s" % hex_ea(ea))
        functions.append({"address": hex_ea(ea), "name": actual_name, "comment": comment or ""})

    instructions = []
    for ea in INSTRUCTION_ADDRESSES:
        comment = ida_bytes.get_cmt(ea, True) or ""
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            failures.append("instruction missing %s" % hex_ea(ea))
        if MARKER not in comment:
            failures.append("instruction marker missing %s" % hex_ea(ea))
        instructions.append({
            "address": hex_ea(ea),
            "disassembly": idc.generate_disasm_line(ea, 0) or "",
            "comment": comment,
        })

    data = []
    for ea, expected_name in sorted(DATA_NAMES.items()):
        actual_name = ida_name.get_name(ea)
        comment = ida_bytes.get_cmt(ea, True) or ""
        raw = ida_bytes.get_bytes(ea, PROFILE_SIZE_BYTES)
        raw_sha256 = hashlib.sha256(raw).hexdigest() if raw else ""
        if actual_name != expected_name:
            failures.append("data name %s expected=%s actual=%s" % (hex_ea(ea), expected_name, actual_name))
        if MARKER not in comment:
            failures.append("data marker missing %s" % hex_ea(ea))
        if raw_sha256 != EXPECTED_PROFILE_SHA256:
            failures.append("profile bytes changed %s sha256=%s" % (hex_ea(ea), raw_sha256))
        data.append({
            "address": hex_ea(ea),
            "name": actual_name,
            "comment": comment,
            "size_bytes": len(raw) if raw else 0,
            "sha256": raw_sha256,
        })

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "clean_reopen_verified": len(failures) == 0,
        "failures": failures,
        "functions": functions,
        "instructions": instructions,
        "data": data,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    if failures:
        raise RuntimeError("Clean-reopen verification failed: %s" % "; ".join(failures))
    print(
        "UNREALRED_HUD_LAYOUT_PROFILE_REOPEN functions=%d instructions=%d data=%d sha256=%s"
        % (len(functions), len(instructions), len(data), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
