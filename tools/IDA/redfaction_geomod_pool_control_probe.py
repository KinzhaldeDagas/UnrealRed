import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_loader
import ida_nalt
import ida_segment
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
TARGETS = {
    "face_pool_static_init": 0x0062D8F0,
    "corner_pool_static_init": 0x0062D920,
    "spatial_node_pool_static_init": 0x0062DAA0,
    "vertex_pool_static_init": 0x0062DAD0,
    "face_pool_construct": 0x00536440,
    "corner_pool_construct": 0x00536520,
    "spatial_node_pool_construct": 0x00557AF0,
    "vertex_pool_construct": 0x00558170,
    "face_pool_allocate_raw": 0x00536140,
    "corner_pool_allocate_raw": 0x005362C0,
    "spatial_node_pool_allocate_raw": 0x00557970,
    "vertex_pool_allocate_raw": 0x00557FF0,
    "face_pool_release_raw": 0x00536230,
    "corner_pool_release_raw": 0x005363B0,
    "spatial_node_pool_release_raw": 0x00557A60,
    "vertex_pool_release_raw": 0x005580E0,
    "face_pool_destroy": 0x00536600,
    "corner_pool_destroy": 0x005366A0,
    "spatial_node_pool_destroy": 0x00557BD0,
    "vertex_pool_destroy": 0x00558250,
    "face_pool_static_destroy": 0x0062F570,
    "corner_pool_static_destroy": 0x0062F580,
    "spatial_node_pool_static_destroy": 0x0062F5A0,
    "vertex_pool_static_destroy": 0x0062F5B0,
    "face_pool_used_count": 0x00530610,
    "face_pool_free_count": 0x00530620,
    "corner_pool_used_count": 0x00530630,
    "corner_pool_free_count": 0x00530640,
    "spatial_node_pool_used_count": 0x00556E40,
    "spatial_node_pool_free_count": 0x00556E50,
    "vertex_pool_used_count": 0x00557F50,
    "vertex_pool_free_count": 0x00557F60,
    "pool_capacity_guard_constant": 0x00557FE0,
    "boolean_init": 0x0052E860,
}
FUNCTION_RANGES = {
    0x0062D8F0: 0x0062D911,
    0x0062D920: 0x0062D941,
    0x0062DAA0: 0x0062DAC1,
    0x0062DAD0: 0x0062DAF1,
}
GLOBALS = {
    "allocation_gate": 0x0092DE28,
    "face_pool_descriptor": 0x01166C70,
    "corner_pool_descriptor": 0x00D65610,
    "spatial_node_pool_descriptor": 0x015A7160,
    "vertex_pool_descriptor": 0x015D7EC0,
}
STRINGS = {
    "face_pool_label": 0x0063FBB8,
    "corner_pool_label": 0x0063FBC0,
    "spatial_node_pool_label": 0x00640738,
    "vertex_pool_label": 0x00640740,
}
MAX_DECOMPILE_CHARS = 400000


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
            ida_bytes.get_bytes(function.start_ea, function.end_ea - function.start_ea)
        ).hexdigest(),
        "callers": [
            {
                "site": hex_ea(reference_ea),
                "function": hex_ea(ida_funcs.get_func(reference_ea).start_ea),
                "name": ida_funcs.get_func_name(ida_funcs.get_func(reference_ea).start_ea),
            }
            for reference_ea in idautils.CodeRefsTo(function.start_ea, False)
            if ida_funcs.get_func(reference_ea)
        ],
        "callees": [
            {"address": hex_ea(callee_ea), "name": ida_funcs.get_func_name(callee_ea)}
            for callee_ea in direct_callees(function)
        ],
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or ""),
            }
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
        "pseudocode": pseudocode,
    }


def global_record(address):
    segment = ida_segment.getseg(address)
    file_offset = ida_loader.get_fileregion_offset(address)
    is_loaded = ida_bytes.is_loaded(address)
    references = []
    for xref in idautils.XrefsTo(address, 0):
        function = ida_funcs.get_func(xref.frm)
        references.append(
            {
                "site": hex_ea(xref.frm),
                "xref_type": xref.type,
                "function": hex_ea(function.start_ea) if function else "",
                "name": ida_funcs.get_func_name(function.start_ea) if function else "",
                "disassembly": ida_lines.tag_remove(
                    idc.generate_disasm_line(xref.frm, 0) or ""
                ),
            }
        )
    return {
        "address": hex_ea(address),
        "ida_name": idc.get_name(address),
        "comment": ida_bytes.get_cmt(address, True),
        "initial_bytes": (
            (ida_bytes.get_bytes(address, 16) or b"").hex() if is_loaded else None
        ),
        "is_file_backed": is_loaded and file_offset >= 0,
        "file_offset": hex_ea(file_offset) if file_offset >= 0 else None,
        "segment": {
            "name": ida_segment.get_segm_name(segment) if segment else "",
            "start": hex_ea(segment.start_ea) if segment else "",
            "end": hex_ea(segment.end_ea) if segment else "",
            "type": segment.type if segment else None,
        },
        "references": references,
    }


def string_record(address):
    contents = idc.get_strlit_contents(address, -1, idc.STRTYPE_C)
    return {
        "address": hex_ea(address),
        "value": contents.decode("latin-1") if contents else "",
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    function_ranges = []
    for start_ea, end_ea in sorted(FUNCTION_RANGES.items()):
        existing = ida_funcs.get_func(start_ea)
        if existing and existing.start_ea == start_ea:
            status = "existing"
        elif ida_funcs.add_func(start_ea, end_ea):
            status = "created"
        else:
            status = "failed"
        function_ranges.append(
            {
                "address": hex_ea(start_ea),
                "end_address": hex_ea(end_ea),
                "status": status,
            }
        )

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
        "function_ranges": function_ranges,
        "targets": {name: function_record(ea) for name, ea in sorted(TARGETS.items())},
        "globals": {name: global_record(ea) for name, ea in sorted(GLOBALS.items())},
        "strings": {name: string_record(ea) for name, ea in sorted(STRINGS.items())},
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    missing_count = sum(
        1 for record in report["targets"].values() if record.get("missing")
    )
    reference_count = sum(
        len(record["references"]) for record in report["globals"].values()
    )
    print(
        "UNREALRED_GEOMOD_POOL_CONTROL targets=%d missing=%d globals=%d refs=%d sha256=%s"
        % (
            len(TARGETS),
            missing_count,
            len(GLOBALS),
            reference_count,
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
