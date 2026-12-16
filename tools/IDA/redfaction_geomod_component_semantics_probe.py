import hashlib
import json
import os
import re
import struct
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TARGETS = {
    "vector_copy": 0x0040CDF0,
    "vector_add": 0x0040D030,
    "vector_scale": 0x0040D090,
    "vector_negate": 0x0040D570,
    "terrain_face_eligible": 0x00517CC0,
    "alternate_face_eligible": 0x00517D50,
    "face_metadata_init": 0x00517D80,
    "solid_read": 0x0051CED0,
    "solid_read_variant": 0x0051D0D0,
    "terrain_components_classify": 0x0051B320,
    "component_shell_validate": 0x005324F0,
    "point_classify_against_face_plane": 0x00530740,
    "face_centroid": 0x00531470,
    "face_hit_near_boundary": 0x005317F0,
    "face_contains_projected_point": 0x005337E0,
    "face_ray_query_begin": 0x00535B40,
    "face_ray_query_accumulate": 0x00535BF0,
    "face_ray_query_class_get": 0x00535F90,
    "face_allocate": 0x00530550,
    "face_copy_to_output": 0x00530FF0,
    "solid_loader_face_create": 0x00549090,
    "solid_loader_face_create_variant": 0x00549180,
    "level_geometry_serialize": 0x00547340,
    "level_geometry_face_read": 0x00550950,
}
CONSTANTS = {
    "zero": 0x00630FF8,
    "one": 0x00631018,
    "query_epsilon": 0x006316F8,
    "boundary_distance_squared": 0x0063FA40,
    "negative_query_epsilon": 0x0063FC90,
}
MAX_DECOMPILE_CHARS = 300000
FACE_FIELD_PATTERN = re.compile(r"\[[^\]]+\+(28h|34h)\]", re.IGNORECASE)


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:MAX_DECOMPILE_CHARS] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def direct_callees(function):
    callees = set()
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            target = ida_funcs.get_func(target_ea)
            if target and target.start_ea != function.start_ea:
                callees.add(target.start_ea)
    return sorted(callees)


def instruction_record(item_ea):
    return {
        "address": hex_ea(item_ea),
        "bytes": ida_bytes.get_bytes(
            item_ea, ida_bytes.get_item_size(item_ea)
        ).hex(),
        "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
    }


def function_record(requested_ea):
    function = ida_funcs.get_func(requested_ea)
    if not function:
        return {"requested_address": hex_ea(requested_ea), "missing": True}
    pseudocode = decompile(function.start_ea)
    return {
        "requested_address": hex_ea(requested_ea),
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "comment": ida_funcs.get_func_cmt(function, True),
        "size": function.end_ea - function.start_ea,
        "bytes_sha256": hashlib.sha256(
            ida_bytes.get_bytes(
                function.start_ea, function.end_ea - function.start_ea
            )
        ).hexdigest(),
        "pseudocode_sha256": hashlib.sha256(
            pseudocode.encode("utf-8")
        ).hexdigest(),
        "callers": [
            {
                "site": hex_ea(reference_ea),
                "function": hex_ea(ida_funcs.get_func(reference_ea).start_ea),
                "name": ida_funcs.get_func_name(
                    ida_funcs.get_func(reference_ea).start_ea
                ),
            }
            for reference_ea in idautils.CodeRefsTo(function.start_ea, False)
            if ida_funcs.get_func(reference_ea)
        ],
        "callees": [
            {
                "address": hex_ea(callee_ea),
                "name": ida_funcs.get_func_name(callee_ea),
            }
            for callee_ea in direct_callees(function)
        ],
        "pseudocode": pseudocode,
        "instructions": [
            instruction_record(item_ea)
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
    }


def face_field_accesses():
    accesses = []
    for function_ea in idautils.Functions(0x00510000, 0x0055A000):
        function = ida_funcs.get_func(function_ea)
        if not function:
            continue
        for item_ea in idautils.FuncItems(function.start_ea):
            text = ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or "")
            match = FACE_FIELD_PATTERN.search(text)
            if match:
                accesses.append(
                    {
                        "address": hex_ea(item_ea),
                        "function": hex_ea(function.start_ea),
                        "name": ida_funcs.get_func_name(function.start_ea),
                        "field": match.group(1).lower(),
                        "text": text,
                    }
                )
    return accesses


def constant_record(ea):
    raw = ida_bytes.get_bytes(ea, 8)
    return {
        "address": hex_ea(ea),
        "bytes": raw.hex(),
        "double": struct.unpack("<d", raw)[0],
        "name": idc.get_name(ea),
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    report = {
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "idb_path": idc.get_idb_path(),
        "image_base": hex_ea(ida_nalt.get_imagebase()),
        "targets": {
            name: function_record(ea) for name, ea in sorted(TARGETS.items())
        },
        "constants": {
            name: constant_record(ea) for name, ea in sorted(CONSTANTS.items())
        },
        "face_field_accesses": face_field_accesses(),
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_GEOMOD_COMPONENT_SEMANTICS targets=%d field_accesses=%d sha256=%s"
        % (len(TARGETS), len(report["face_field_accesses"]), executable_sha256)
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
