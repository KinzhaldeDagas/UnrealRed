"""Clean-reopen verifier for RF particle render and VBM annotations."""

import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import idc

from redfaction_vfx_particle_render_annotate_20260825 import FUNCTIONS, GLOBALS, INSTRUCTIONS, MARKER


def hex_ea(ea):
    return "0x%08X" % ea


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    failures = []
    for ea, expected_name in sorted(GLOBALS.items()):
        if idc.get_name(ea) != expected_name:
            failures.append("global %s name" % hex_ea(ea))
    for ea, (expected_name, unused_summary) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or ida_funcs.get_func_name(ea) != expected_name:
            failures.append("function %s name" % hex_ea(ea))
        elif MARKER not in (ida_funcs.get_func_cmt(function, True) or ""):
            failures.append("function %s comment" % hex_ea(ea))
    for ea in sorted(INSTRUCTIONS):
        if MARKER not in (ida_bytes.get_cmt(ea, True) or ""):
            failures.append("instruction %s comment" % hex_ea(ea))

    report = {
        "idb_path": idc.get_idb_path(),
        "globals_verified": len(GLOBALS),
        "functions_verified": len(FUNCTIONS),
        "instructions_verified": len(INSTRUCTIONS),
        "failures": failures,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print("UNREALRED_VFX_PARTICLE_RENDER_VERIFY globals=%d functions=%d instructions=%d failures=%d" % (
        len(GLOBALS), len(FUNCTIONS), len(INSTRUCTIONS), len(failures)))
    if failures:
        raise RuntimeError("Annotation verification failed: %s" % ", ".join(failures))


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
