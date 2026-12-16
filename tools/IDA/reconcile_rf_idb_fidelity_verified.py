"""Apply the narrowly verified RF.i64 annotation-fidelity corrections.

This pass is intentionally conservative.  It hash-gates RF.exe, requires every
target to be an exact function/instruction address, and accepts only the audited
pre-correction text (or the already-correct text) before writing.  It changes
comments only; executable bytes, item boundaries, names, and types are outside
its scope.
"""

import hashlib
import json
import os
import traceback
from pathlib import Path

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_nalt
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"


FUNCTION_CORRECTIONS = {
    0x00401B60: {
        "before": (
            "VERIFIED: Sole caller is sub_401670. Return 1 permits the shared weapon action; return and output byte are distinct. "
            "Bit 0x8000 is dynamically set here after sub_437F00 accepts the target and cleared/toggled by sub_403DE0. "
            "Bit 0x100000, set only for exact entity-definition name 'auto turret head' during initialization, adds a resolved "
            "attachment-owner +512 ready-state-bit-1 requirement. Bit 0x20000000, set only for exact name 'auto turret', "
            "returns blocked. The meaning of bit 0x8000 remains unknown."
        ),
        "after": (
            "VERIFIED: Sole caller is sub_401670. Initializes its output byte to 0; return value and output byte are distinct. "
            "Returns 1 only after target +704 resolves, deadline +536 is ready, a selected weapons.tbl record exists, the "
            "scalar threshold and >=0.9 vector-scalar checks pass, and the blocker paths are clear. Several rejections return "
            "0 with output 1; others leave output 0. Bit 0x8000 is set here after sub_437F00 accepts the target and is "
            "cleared/toggled by sub_403DE0; its exact gameplay meaning remains unknown. Bit 0x100000, initialized only for "
            "exact entity-definition name 'auto turret head', requires resolved attachment-owner +512 ready-state bit "
            "+1328/0x1. Bit 0x20000000, initialized only for exact name 'auto turret', blocks unconditionally."
        ),
    },
    0x00407230: {
        "before": (
            "VERIFIED: Numeric mode-3 dispatch handler. A guarded direct replacement resolves current record +512 and writes "
            "that identifier to AI-block target +704 only when the referenced record is not authored 'turret' and the shown "
            "additional guards pass; it bypasses sub_40BA80 side effects. Invalid-target branches and central clears remain "
            "as previously documented. Replacement priority and other predicate meanings remain unknown."
        ),
        "after": (
            "VERIFIED: Numeric mode-3 dispatch handler. If target identifier +704 fails sub_40CE70, it conditionally "
            "deactivates the selected entry and takes either sub_402FD0(block,1) or sub_40A2A0 according to the shown "
            "global configuration. A separate guarded path resolves current record +512 and directly writes that identifier "
            "to +704 only when the referenced record is not authored 'turret' and the additional shown guards pass; this "
            "bypasses sub_40BA80 side effects. Other guarded clears use sub_40BA80. Replacement priority and other predicate "
            "meanings remain unknown."
        ),
    },
    0x004089B0: {
        "before": (
            "VERIFIED: Resolves target +704 through sub_40CE70. A guarded direct replacement resolves current record +512 "
            "and writes that identifier to +704 only when the referenced record is not authored 'turret' and the shown "
            "additional guards pass; it bypasses sub_40BA80. Other classification and elapsed-value paths clear centrally."
        ),
        "after": (
            "VERIFIED: Resolves AI-block target identifier +704 through sub_40CE70. Failure conditionally deactivates the "
            "selected entry and takes sub_40A2A0. A guarded path resolves current record +512 and directly writes that "
            "identifier to +704 only when the referenced record is not authored 'turret' and the additional shown guards "
            "pass; it bypasses sub_40BA80. Separate classification and elapsed-value paths clear through sub_40BA80. "
            "Higher-level predicate and replacement meanings remain unknown."
        ),
    },
    0x00411FA0: {
        "before": (
            "VERIFIED: Exact 'camera2' callback target. Its camera-record +512 clear remains camera subsystem state and is "
            "unrelated to owner runtime +2064 bit 0x10000."
        ),
        "after": (
            "VERIFIED: Exact 'camera2' callback target. Updates the camera slot, writes state 2, updates camera record fields, "
            "and clears camera record +512 after optional filtered resolution of its prior owning-player entity identifier. "
            "It does not update any owner +2252 reciprocal slot; this is camera subsystem state, not the sub_434200 "
            "character-AI attachment state, and is unrelated to owner runtime +2064 bit 0x10000."
        ),
    },
    0x004120D0: {
        "before": (
            "VERIFIED: Exact 'camera1' callback target and camera initialization helper. Resolves slot dword 1 player object "
            "+20 through sub_433EE0, stores the resulting entity identifier +44 at slot dword 0 camera record +512, applies "
            "the shown transforms, and writes camera-slot state 0. Returns zero on resolution failure."
        ),
        "after": (
            "VERIFIED: Exact 'camera1' callback target and camera initialization helper. Resolves slot dword 1 player object "
            "+20 through sub_433EE0; on success it stores entity identifier +44 at slot dword 0 camera record +512, applies "
            "the shown transforms, writes camera-slot state 0, and returns 1. Resolution failure returns 0 without the "
            "write. No owner +2252 reciprocal slot is updated, so this relation is not classified as the sub_434200 association."
        ),
    },
    0x00412170: {
        "before": (
            "VERIFIED: Exact 'camera3' callback target. Resolves slot dword 1 player object +20 through sub_433EE0, stores "
            "the resulting entity identifier +44 at slot dword 0 camera record +512, applies the state-dependent transform "
            "path, and writes camera-slot state 1. This is not character-AI attachment state."
        ),
        "after": (
            "VERIFIED: Exact 'camera3' callback target. Resolves slot dword 1 player object +20 through sub_433EE0; on success "
            "it stores entity identifier +44 at slot dword 0 camera record +512, takes the state-dependent transform path, "
            "writes camera-slot state 1, and returns 1. No owner +2252 reciprocal slot is updated; this is camera subsystem "
            "state, not the sub_434200 character-AI attachment state."
        ),
    },
    0x00434C80: {
        "before": (
            "VERIFIED: Detach path resolves input record +512 as its associated owner. Before sub_4343A0 clears the "
            "reciprocal association, it clears that owner's runtime +2064 bit 0x10000. It then performs the previously "
            "documented numeric-mode-3 target replacement and presentation cleanup."
        ),
        "after": (
            "VERIFIED: Detach path resolves input record +512 as its associated owner and preserves that identifier. It "
            "clears the associated owner's runtime +2064 bit 0x10000, then calls sub_4343A0 to clear the reciprocal sub_434200 "
            "association. It scans active owners; for numeric-mode-3 owners whose target +1376 equals the preserved owner "
            "identifier, it calls sub_40B2D0 and sub_40BA80 with the detached record's +44 identifier as the replacement, "
            "then performs presentation cleanup. Numeric mode and gameplay intent remain unknown."
        ),
    },
}


INSTRUCTION_CORRECTIONS = {
    0x004120A7: {
        "before": "VERIFIED: Exact camera2 path clears camera record +512 after optional player-entity resolution.",
        "after": (
            "VERIFIED: Exact camera2 path clears camera record +512 after optional owning-player entity resolution. No "
            "reciprocal owner +2252 slot is touched in this function."
        ),
    },
    0x00412106: {
        "before": "VERIFIED: Exact camera1 path stores resolved owning-player entity identifier +44 at camera record +512.",
        "after": (
            "VERIFIED: Exact camera1 path stores resolved owning-player entity identifier +44 at camera record +512; this "
            "function performs no reciprocal owner +2252 update."
        ),
    },
    0x004121A9: {
        "before": "VERIFIED: Exact camera3 path stores resolved owning-player entity identifier +44 at camera record +512.",
        "after": (
            "VERIFIED: Exact camera3 path stores resolved owning-player entity identifier +44 at camera record +512; this "
            "function performs no reciprocal owner +2252 update."
        ),
    },
}


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def status_for(before, desired):
    if before == desired:
        return "existing"
    return "applied"


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path as argv[1].")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    executable_path = Path(ida_nalt.get_input_file_path()).resolve()
    executable_sha256 = sha256_file(executable_path)
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % executable_sha256)

    preflight_failures = []
    for ea, correction in sorted(FUNCTION_CORRECTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            preflight_failures.append("missing function start %s" % hex_ea(ea))
            continue
        existing = ida_funcs.get_func_cmt(function, True) or ""
        if existing not in (correction["before"], correction["after"]):
            preflight_failures.append("unexpected function comment %s" % hex_ea(ea))
    for ea, correction in sorted(INSTRUCTION_CORRECTIONS.items()):
        if not ida_bytes.is_loaded(ea):
            preflight_failures.append("unloaded instruction %s" % hex_ea(ea))
            continue
        existing = ida_bytes.get_cmt(ea, True) or ""
        if existing not in (correction["before"], correction["after"]):
            preflight_failures.append("unexpected instruction comment %s" % hex_ea(ea))
    if preflight_failures:
        raise RuntimeError("Fidelity correction preflight failed: " + "; ".join(preflight_failures))

    report = {
        "database": idc.get_idb_path(),
        "database_saved": False,
        "input_path": str(executable_path),
        "input_sha256": executable_sha256,
        "function_comments": [],
        "instruction_comments": [],
    }

    for ea, correction in sorted(FUNCTION_CORRECTIONS.items()):
        function = ida_funcs.get_func(ea)
        before = ida_funcs.get_func_cmt(function, True) or ""
        status = status_for(before, correction["after"])
        if status == "applied" and not ida_funcs.set_func_cmt(function, correction["after"], True):
            raise RuntimeError("Failed function comment write at %s" % hex_ea(ea))
        after = ida_funcs.get_func_cmt(function, True) or ""
        report["function_comments"].append(
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "status": status,
                "before": before,
                "after": after,
                "verified": after == correction["after"],
            }
        )

    for ea, correction in sorted(INSTRUCTION_CORRECTIONS.items()):
        before = ida_bytes.get_cmt(ea, True) or ""
        status = status_for(before, correction["after"])
        if status == "applied" and not ida_bytes.set_cmt(ea, correction["after"], True):
            raise RuntimeError("Failed instruction comment write at %s" % hex_ea(ea))
        after = ida_bytes.get_cmt(ea, True) or ""
        report["instruction_comments"].append(
            {
                "address": hex_ea(ea),
                "status": status,
                "before": before,
                "after": after,
                "verified": after == correction["after"],
            }
        )

    failures = [
        entry
        for section in ("function_comments", "instruction_comments")
        for entry in report[section]
        if not entry["verified"]
    ]
    report["failure_count"] = len(failures)
    if failures:
        raise RuntimeError("Fidelity correction verification failed.")
    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save the corrected database.")
    report["database_saved"] = True
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_RF_IDB_FIDELITY_RECONCILE functions=%d instructions=%d failures=0 sha256=%s"
        % (len(report["function_comments"]), len(report["instruction_comments"]), executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
