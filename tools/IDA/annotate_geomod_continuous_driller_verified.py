"""Persist verified RF GeoMod continuous-driller and level-limit semantics."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
FUNCTION_HASHES = {
    0x004275B0: "0a7f8e20416d9b1187720f0299abf9e2407985d817e044218913a77ef4ffb2d6",
    0x0042B710: "1558db22626f94f15097649e7a4c4af9d9ce683f0fefe7b2a97a1857b8c7b830",
    0x0042CB80: "0bf283f923fe84483bdfa3b172964aa4080248c65f6bb9ce2521414dd57cd6ae",
    0x00437410: "c0d340d2a633c28a301be95c2bb4ae6a9159b296fd1a83daec8eae3179e08733",
    0x004397E0: "27f9473b56a845a169aa79fced0352817ca3d77efae0badf6ef6fed891dfddc4",
    0x0043A530: "d0ad76c1a5cbb16380c440382db2fde4357a1ab1ad623b8269841869b1b9702d",
    0x0044A0D0: "3a8314beb3bcb003f976d05bd278e84f63c1f2a346ffd2bd8c2b69d35eefc0ca",
    0x004846A0: "33a96dc12b40e70733bcc0e0756af6edc8a661e4a7c29de708fd8ff5595be9e4",
    0x00484E60: "b6cb887df60ccab0318cd334c5787ac78f823049969383ebc1baa9d63047d0d1",
}
FUNCTION_NAMES = {
    0x0042B710: "rf_driller_contact_geomod_update",
    0x0044A0D0: "rf_geomod_execution_queue_append",
    0x004846A0: "rf_geomod_operation_runtime_level_init",
    0x00484E60: "rf_geomod_operation_admit",
}
FUNCTION_COMMENTS = {
    0x004275B0: (
        "Dispatches the driller contact GeoMod update from the owning entity's "
        "active runtime update path; the driller's 25-cut count belongs to that owner."
    ),
    0x0042B710: (
        "Verified continuous-driller contract: average accepted drill contacts, submit "
        "one single/double cutter operation, and increment owner dword +0x1470 only "
        "when admission succeeds. The owner is limited to 25 successful cuts."
    ),
    0x0042CB80: "Initializes the owner-local successful driller GeoMod count at +0x1470 to zero.",
    0x00437410: "Resets the owner-local successful driller GeoMod count at +0x1470 to zero.",
    0x004397E0: (
        "Serializes the low byte of owner +0x1470 into owner snapshot entry +351, "
        "preserving the driller maintenance budget across snapshot transport."
    ),
    0x0043A530: (
        "Restores unsigned snapshot byte +351 into owner dword +0x1470, preserving "
        "the driller maintenance budget on the receiving owner."
    ),
    0x0044A0D0: (
        "Appends an admitted live GeoMod operation to the bounded asynchronous queue; "
        "the six-node pending policy is independent of the 128-operation level total."
    ),
    0x004846A0: (
        "Initializes per-level GeoMod runtime state and clears the saved/executed "
        "operation count at 0x6FCCF4."
    ),
    0x00484E60: (
        "The count<128 branch encloses both live execution-queue insertion and the "
        "32-byte saved record write. At 128, no further terrain operation is scheduled, "
        "even though presentation can continue and this function can return success."
    ),
}
INSTRUCTION_COMMENTS = {
    0x0042B902: "Compare this owner's successful driller GeoMod count at +0x1470 with retail limit 25.",
    0x0042B909: "Only owners below 25 successful drill cuts enter the contact/admission path.",
    0x0042BB87: "Submit exactly one operation built from the averaged accepted drill contacts.",
    0x0042BB99: "Load the owner-local driller count only after rf_geomod_operation_admit returned success.",
    0x0042BBA5: "Commit the successful driller admission increment back to owner +0x1470.",
    0x0042F51F: "Initialize owner +0x1470 successful driller cut count to zero.",
    0x0043748D: "Reset owner +0x1470 successful driller cut count to zero.",
    0x0043A144: "Serialize owner +0x1470 as snapshot byte +351.",
    0x0043AAB8: "Zero-extend snapshot byte +351 and restore owner dword +0x1470.",
    0x00484768: "Clear the per-level saved/executed GeoMod operation count.",
    0x004850C8: "Retail level limit: compare the saved/executed operation count with 128.",
    0x004850D2: "Only count<128 reaches both execution scheduling and persistent record insertion.",
    0x004850E1: "Schedule the operation while still inside the verified count<128 branch.",
    0x00485203: "Increment the shared per-level saved/executed operation count after scheduling and recording.",
}


def hex_ea(ea):
    return "0x%08X" % ea


def append_comment(existing, desired):
    existing = existing or ""
    if desired in existing:
        return existing, False
    return ((existing.rstrip() + "\n" + desired).lstrip(), True)


def verify_function_hash(ea, expected_hash):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing function at %s" % hex_ea(ea))
    function_bytes = ida_bytes.get_bytes(ea, function.end_ea - ea) or b""
    actual_hash = hashlib.sha256(function_bytes).hexdigest()
    if actual_hash != expected_hash:
        raise RuntimeError(
            "Function hash mismatch at %s: expected %s, got %s"
            % (hex_ea(ea), expected_hash, actual_hash)
        )
    return function, actual_hash


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path as argv[1].")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % executable_sha256)

    verified_functions = {}
    for ea, expected_hash in sorted(FUNCTION_HASHES.items()):
        function, actual_hash = verify_function_hash(ea, expected_hash)
        verified_functions[ea] = (function, actual_hash)

    for ea, desired_name in sorted(FUNCTION_NAMES.items()):
        if ida_funcs.get_func_name(ea) != desired_name and not ida_name.set_name(
            ea, desired_name, ida_name.SN_FORCE | ida_name.SN_PUBLIC
        ):
            raise RuntimeError("Failed to name %s" % hex_ea(ea))

    function_results = []
    for ea, desired_comment in sorted(FUNCTION_COMMENTS.items()):
        function, actual_hash = verified_functions[ea]
        new_comment, changed = append_comment(
            ida_funcs.get_func_cmt(function, True), desired_comment
        )
        if changed and not ida_funcs.set_func_cmt(function, new_comment, True):
            raise RuntimeError("Failed to comment function %s" % hex_ea(ea))
        function_results.append(
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "bytes_sha256": actual_hash,
                "comment": ida_funcs.get_func_cmt(function, True) or "",
            }
        )

    instruction_results = []
    for ea, desired_comment in sorted(INSTRUCTION_COMMENTS.items()):
        if not ida_bytes.is_code(ida_bytes.get_flags(ea)):
            raise RuntimeError("Missing instruction at %s" % hex_ea(ea))
        new_comment, changed = append_comment(
            ida_bytes.get_cmt(ea, True), desired_comment
        )
        if changed and not ida_bytes.set_cmt(ea, new_comment, True):
            raise RuntimeError("Failed to comment instruction %s" % hex_ea(ea))
        instruction_results.append(
            {
                "address": hex_ea(ea),
                "disassembly": idc.generate_disasm_line(ea, 0) or "",
                "comment": ida_bytes.get_cmt(ea, True) or "",
            }
        )

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64.")
    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "database_saved": True,
        "verified_invariants": {
            "driller_owner_success_limit": 25,
            "driller_counter_offset": "0x1470",
            "level_scheduled_operation_limit": 128,
            "level_limit_encloses_execution_queue_append": True,
            "driller_limit_is_not_generic_tunnel_limit": True,
        },
        "functions": function_results,
        "instructions": instruction_results,
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GEOMOD_CONTINUOUS_DRILLER_ANNOTATIONS functions=%d instructions=%d sha256=%s"
        % (len(function_results), len(instruction_results), executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
