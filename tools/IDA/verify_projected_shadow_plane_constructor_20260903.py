"""Clean-reopen verifier for the RF projected-shadow cone correction."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_idp
import ida_loader
import ida_nalt
import idautils
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TAG = "UNREALRED VERIFIED [projected-shadow-cone-20260903]"

FUNCTIONS = {
    0x00410810: ("rf_vector_cross", "19ee7b01e4f0c48598a16144371f9e20f660c4fc3cf0f0bb35ce03b89d6a4f07"),
    0x004110C0: ("rf_acos_float", "31297ca5e27053b7a99c32885f3231225966b1cc0014c0a37392426bd9c2339f"),
    0x0041CA80: ("rf_plane_construct_from_normal_point", "2d7c3cdc2bf25054821577195e8f9ecedd3e35930aa32b6e069e06199d668311"),
    0x004ED780: ("rf_tan_float", "31297ca5e27053b7a99c32885f3231225966b1cc0014c0a37392426bd9c2339f"),
    0x00512A10: ("rf_projected_shadow_clip_polygon", "230bf3bc39fbcfdd594b2a4ffc55c3720ccd6438184c666215a85e5caa2124a0"),
    0x00512FD0: ("rf_projected_shadow_build_and_submit", "e04c982dbc0d49dc59d6f2e647d703988ebace3f2ddde5b37f0b77e0d8d4fd89"),
    0x00513B10: ("rf_projected_shadow_build_entity_packet", "0e301f21695e6dca53e21d3a0ec3b692a10323e51856363a890811bcc0846bea"),
    0x00513B70: ("rf_plane_copy", "adac7db4080931ef59653e1fbbccfb35c23b6cea8ce54109800b0e7d95486dc1"),
    0x0056CDD0: ("rf_projected_shadow_compute_cone_extent", "ee68983aad1f4d9a36aa93a441d76285f0d86f66da392070516c15c151ebdf90"),
    0x00559200: ("rf_vector_normalize_reciprocal_sqrt", "e7bc3b0057483e96ade25678f7c06782cf1db7de5f935644be94eb16590e9cec"),
}

INSTRUCTION_SITES = (
    0x0051315E,
    0x00513172,
    0x005131FD,
    0x0051320B,
    0x00513484,
    0x005134B6,
    0x00513506,
    0x00513552,
    0x0051359E,
    0x005135EE,
    0x0051361F,
    0x00513630,
    0x00512B96,
    0x00512BB7,
)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def patched_addresses():
    addresses = []

    def visitor(ea, _file_pos, _original_value, _patched_value):
        addresses.append("0x%08X" % ea)
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return addresses


def body_sha256(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        return None
    body = ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b""
    return hashlib.sha256(body).hexdigest()


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected output JSON path")
    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)
    ida_auto.auto_wait()

    failures = []
    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_EXE_SHA256:
        failures.append("RF.exe hash mismatch: %s" % input_sha256)
    if os.path.basename(idc.get_idb_path()) != "RF.i64":
        failures.append("database basename is not RF.i64")

    function_results = []
    for ea, (expected_name, expected_hash) in FUNCTIONS.items():
        function = ida_funcs.get_func(ea)
        actual_name = ida_funcs.get_func_name(ea)
        actual_hash = body_sha256(ea)
        comment = ida_funcs.get_func_cmt(function, True) if function else ""
        passed = (
            actual_name == expected_name
            and actual_hash == expected_hash
            and TAG in (comment or "")
        )
        if not passed:
            failures.append("function verification failed at 0x%08X" % ea)
        function_results.append(
            {
                "address": "0x%08X" % ea,
                "name": actual_name,
                "body_sha256": actual_hash,
                "tag_present": TAG in (comment or ""),
                "passed": passed,
            }
        )

    instruction_results = []
    for ea in INSTRUCTION_SITES:
        comment = idc.get_cmt(ea, True) or ""
        passed = ida_bytes.is_code(ida_bytes.get_full_flags(ea)) and TAG in comment
        if not passed:
            failures.append("instruction verification failed at 0x%08X" % ea)
        instruction_results.append(
            {"address": "0x%08X" % ea, "tag_present": TAG in comment, "passed": passed}
        )

    if idc.get_operand_value(0x004110E7, 0) != 0x00606470:
        failures.append("acos core no longer calls __CIacos")
    if idc.get_operand_value(0x004ED7A7, 0) != 0x00609FF0:
        failures.append("tan core no longer calls __CItan")

    patches = patched_addresses()
    if patches:
        failures.append("database contains patched bytes")
    report = {
        "verification_kind": "projected_shadow_plane_constructor_clean_reopen",
        "database_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "patched_bytes": patches,
        "functions": function_results,
        "instructions": instruction_results,
        "failures": failures,
        "clean_reopen_verified": not failures,
    }
    with open(output_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_IDA_PROJECTED_SHADOW_CONE_VERIFY "
        "functions=%d instructions=%d failures=%d patches=%d"
        % (len(function_results), len(instruction_results), len(failures), len(patches))
    )
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    if failures:
        raise RuntimeError("; ".join(failures))


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
