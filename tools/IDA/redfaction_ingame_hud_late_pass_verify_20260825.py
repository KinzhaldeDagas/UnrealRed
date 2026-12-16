"""Clean-reopen verifier for RF pause, screen-tint, and countdown annotations."""

import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_name
import idc

from redfaction_ingame_hud_late_pass_annotate_20260825 import DATA, FUNCTIONS, INSTRUCTIONS, MARKER


def hex_ea(ea):
    return "0x%08X" % ea


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    failures = []
    for ea, (expected_name, unused_summary) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or ida_funcs.get_func_name(ea) != expected_name:
            failures.append("function %s name" % hex_ea(ea))
        elif MARKER not in (ida_funcs.get_func_cmt(function, True) or ""):
            failures.append("function %s comment" % hex_ea(ea))
    for ea in sorted(INSTRUCTIONS):
        if MARKER not in (ida_bytes.get_cmt(ea, True) or ""):
            failures.append("instruction %s comment" % hex_ea(ea))
    for ea, (expected_name, unused_summary) in sorted(DATA.items()):
        if ida_name.get_name(ea) != expected_name:
            failures.append("data %s name" % hex_ea(ea))
        elif MARKER not in (ida_bytes.get_cmt(ea, True) or ""):
            failures.append("data %s comment" % hex_ea(ea))

    report = {
        "idb_path": idc.get_idb_path(),
        "functions_verified": len(FUNCTIONS),
        "instructions_verified": len(INSTRUCTIONS),
        "data_verified": len(DATA),
        "failures": failures,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print("UNREALRED_LATE_HUD_VERIFY functions=%d instructions=%d data=%d failures=%d" % (
        len(FUNCTIONS), len(INSTRUCTIONS), len(DATA), len(failures)))
    if failures:
        raise RuntimeError("Annotation verification failed: %s" % ", ".join(failures))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
