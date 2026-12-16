"""Persist the verified RF projected-shadow cone and scalar-helper corrections."""

import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_idp
import ida_kernwin
import ida_loader
import ida_nalt
import ida_name
import idc


EXPECTED_EXE_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

FUNCTIONS = {
    0x00410810: {
        "name": "rf_vector_cross",
        "body_sha256": "19ee7b01e4f0c48598a16144371f9e20f660c4fc3cf0f0bb35ce03b89d6a4f07",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Computes the exact "
            "three-component cross product. The projected-shadow builder uses global up "
            "cross the entity orientation row to complete its orthonormal lateral basis."
        ),
    },
    0x004110C0: {
        "name": "rf_acos_float",
        "body_sha256": "31297ca5e27053b7a99c32885f3231225966b1cc0014c0a37392426bd9c2339f",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Single-precision acos "
            "wrapper. Its inherited decorated log label was false; the core calls __CIacos."
        ),
    },
    0x0041CA80: {
        "name": "rf_plane_construct_from_normal_point",
        "body_sha256": "2d7c3cdc2bf25054821577195e8f9ecedd3e35930aa32b6e069e06199d668311",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Constructs a plane from "
            "a supplied normal and point; the scalar is -dot(normal, point)."
        ),
    },
    0x004ED780: {
        "name": "rf_tan_float",
        "body_sha256": "31297ca5e27053b7a99c32885f3231225966b1cc0014c0a37392426bd9c2339f",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Single-precision tan "
            "wrapper. Its inherited decorated log label was false; the core calls __CItan."
        ),
    },
    0x00512A10: {
        "name": "rf_projected_shadow_clip_polygon",
        "body_sha256": "230bf3bc39fbcfdd594b2a4ffc55c3720ccd6438184c666215a85e5caa2124a0",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: After six-plane clipping, "
            "subtracts the +3R cone point, rotates the survivor into the entity-oriented "
            "basis, and derives unclamped U/V from local X/Z, scale 1.65, and denominator "
            "2*5.5R*(3-2*sqrt(2))."
        ),
    },
    0x00512FD0: {
        "name": "rf_projected_shadow_build_and_submit",
        "body_sha256": "e04c982dbc0d49dc59d6f2e647d703988ebace3f2ddde5b37f0b77e0d8d4fd89",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Builds a downward square "
            "cone from the +3R point to the -2.5R plane. Four entity-oriented side normals "
            "use slope tan(0.5*asin(1/3)) = 3-2*sqrt(2); top and bottom supply the other two "
            "planes, and the UV scale is exactly 1.65."
        ),
    },
    0x00513B10: {
        "name": "rf_projected_shadow_build_entity_packet",
        "body_sha256": "0e301f21695e6dca53e21d3a0ec3b692a10323e51856363a890811bcc0846bea",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Copies entity radius, "
            "render/model handles, world position, and the 3x3 entity orientation into the "
            "projected-shadow source packet."
        ),
    },
    0x00513B70: {
        "name": "rf_plane_copy",
        "body_sha256": "adac7db4080931ef59653e1fbbccfb35c23b6cea8ce54109800b0e7d95486dc1",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Copies one complete "
            "four-float plane (normal XYZ plus scalar W)."
        ),
    },
    0x0056CDD0: {
        "name": "rf_projected_shadow_compute_cone_extent",
        "body_sha256": "ee68983aad1f4d9a36aa93a441d76285f0d86f66da392070516c15c151ebdf90",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Given two axis points "
            "distance D apart and radius R with 0<R<D, computes the tangent-circle terms "
            "sqrt((D/R)^2-1)/(D/R), R/(D/R), and full angular diameter "
            "2*acos(sqrt((D/R)^2-1)/(D/R)). The shadow builder calls it with D=3R."
        ),
    },
    0x00559200: {
        "name": "rf_vector_normalize_reciprocal_sqrt",
        "body_sha256": "e7bc3b0057483e96ade25678f7c06782cf1db7de5f935644be94eb16590e9cec",
        "comment": (
            "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Normalizes a three-float "
            "vector by reciprocal square root of its squared length."
        ),
    },
}

INSTRUCTION_COMMENTS = {
    0x0051315E: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Computes the tangent-cone "
        "angular diameter using the +3R point, source root, and R; their distance is exactly 3R."
    ),
    0x00513172: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Halves the returned full "
        "angular diameter to asin(1/3)."
    ),
    0x005131FD: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: This inherited log label is "
        "tan; the builder evaluates tan(0.5*asin(1/3)) = 3-2*sqrt(2)."
    ),
    0x0051320B: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Multiplies the 5.5R top-to-bottom "
        "height by the verified cone slope to obtain the lower-plane half-width."
    ),
    0x00513484: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Recomputes the same tangent "
        "slope used by all four normalized lateral plane normals."
    ),
    0x005134B6: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Constructs the lower clip plane "
        "with local normal (0,-1,0) through the -2.5R point."
    ),
    0x00513506: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Constructs lateral plane 0 "
        "from normalized local normal (-1,slope,0), entity-oriented, through the +3R point."
    ),
    0x00513552: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Constructs lateral plane 1 "
        "from normalized local normal (0,slope,1), entity-oriented, through the +3R point."
    ),
    0x0051359E: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Constructs lateral plane 2 "
        "from normalized local normal (1,slope,0), entity-oriented, through the +3R point."
    ),
    0x005135EE: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Constructs lateral plane 3 "
        "from normalized local normal (0,slope,-1), entity-oriented, through the +3R point."
    ),
    0x0051361F: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Constructs the upper clip plane "
        "with local normal (0,1,0) through the +3R point."
    ),
    0x00513630: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: UV projection scale is "
        "((5.5R)/(3R))*0.9 = 1.65."
    ),
    0x00512B96: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Projected U uses entity-basis "
        "local X times 1.65 divided by 2*5.5R*slope, then adds 0.5 without CPU clamping."
    ),
    0x00512BB7: (
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Projected V uses entity-basis "
        "local Z times 1.65 divided by 2*5.5R*slope, then adds 0.5 without CPU clamping."
    ),
}


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_sha256(ea):
    function = ida_funcs.get_func(ea)
    if not function or function.start_ea != ea:
        raise RuntimeError("Missing function at 0x%08X" % ea)
    body = ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea) or b""
    return hashlib.sha256(body).hexdigest()


def append_unique(existing, addition):
    lines = [line for line in (existing or "").splitlines() if line.strip()]
    if addition not in lines:
        lines.append(addition)
    return "\n".join(lines)


def patched_addresses():
    addresses = []

    def visitor(ea, _file_pos, _original_value, _patched_value):
        addresses.append("0x%08X" % ea)
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return addresses


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected output JSON path")
    output_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)

    ida_auto.auto_wait()
    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_EXE_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)
    if patched_addresses():
        raise RuntimeError("Refusing to annotate a database with patched bytes")

    writes = []
    for ea, contract in FUNCTIONS.items():
        actual_hash = body_sha256(ea)
        if actual_hash != contract["body_sha256"]:
            raise RuntimeError("Function hash mismatch at 0x%08X: %s" % (ea, actual_hash))
        if not idc.set_name(
            ea,
            contract["name"],
            ida_name.SN_FORCE | ida_name.SN_NOCHECK,
        ):
            raise RuntimeError("Unable to rename 0x%08X" % ea)
        function = ida_funcs.get_func(ea)
        updated_comment = append_unique(
            ida_funcs.get_func_cmt(function, True) or "",
            contract["comment"],
        )
        if not ida_funcs.set_func_cmt(function, updated_comment, True):
            raise RuntimeError("Unable to comment 0x%08X" % ea)
        writes.append({"address": "0x%08X" % ea, "name": contract["name"]})

    for ea, comment in INSTRUCTION_COMMENTS.items():
        if not ida_bytes.is_code(ida_bytes.get_full_flags(ea)):
            raise RuntimeError("Instruction site is not code at 0x%08X" % ea)
        updated_comment = append_unique(idc.get_cmt(ea, True) or "", comment)
        if not idc.set_cmt(ea, updated_comment, True):
            raise RuntimeError("Unable to comment instruction 0x%08X" % ea)

    if not ida_loader.save_database(None, 0):
        raise RuntimeError("Unable to save annotated database")
    report = {
        "annotation_kind": "projected_shadow_plane_constructor_correction",
        "database_path": idc.get_idb_path(),
        "input_path": input_path,
        "input_sha256": input_sha256,
        "patched_bytes": patched_addresses(),
        "function_writes": writes,
        "instruction_comment_count": len(INSTRUCTION_COMMENTS),
    }
    with open(output_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_IDA_PROJECTED_SHADOW_CONE_ANNOTATED "
        "functions=%d instructions=%d patches=%d"
        % (len(writes), len(INSTRUCTION_COMMENTS), len(report["patched_bytes"]))
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
