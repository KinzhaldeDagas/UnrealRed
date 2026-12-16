"""Clean-reopen verification for RF linked switch-clutter annotations."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [switch-clutter-reset]"
FUNCTION_NAMES = {
    0x00414520: "rf_clutter_class_registry_shutdown",
    0x00415190: "rf_clutter_runtime_create",
    0x00415D20: "rf_clutter_find_by_uid",
    0x00415DF0: "rf_clutter_apply_named_skin",
    0x00415EF0: "rf_clutter_toggle_first_two_skins",
    0x004170B0: "rf_clutter_skin_record_at_index",
    0x0041B9C0: "rf_render_instances_set_skin_handle_for_uid",
    0x004829E0: "rf_rfl_clutter_section_load",
    0x004BD0D0: "rf_model_apply_skin_texture_names",
    0x00504350: "rf_trigger_global_lifecycle_update",
    0x005054C0: "rf_trigger_runtime_activate",
}
INSTRUCTION_ADDRESSES = [
    0x0041560E,
    0x00415E15,
    0x00415E3C,
    0x00415E8A,
    0x00415ED5,
    0x00415F1F,
    0x00415F29,
    0x00415F35,
    0x00415F44,
    0x00415F67,
    0x00415F78,
    0x00482CA8,
    0x00504416,
    0x00505613,
    0x0050566D,
]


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
            failures.append(
                "function name %s expected=%s actual=%s"
                % (hex_ea(ea), expected_name, actual_name))
        if MARKER not in (comment or ""):
            failures.append("function marker missing %s" % hex_ea(ea))
        functions.append({
            "address": hex_ea(ea),
            "name": actual_name,
            "comment": comment or "",
        })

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

    report = {
        "idb_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "clean_reopen_verified": len(failures) == 0,
        "failures": failures,
        "functions": functions,
        "instructions": instructions,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    if failures:
        raise RuntimeError(
            "Clean-reopen verification failed: %s" % "; ".join(failures))
    print(
        "UNREALRED_SWITCH_CLUTTER_RESET_REOPEN functions=%d instructions=%d sha256=%s"
        % (len(functions), len(instructions), input_sha256)
    )


if __name__ == "__main__":
    try:
        main()
        idc.qexit(0)
    except Exception:
        traceback.print_exc()
        idc.qexit(1)
