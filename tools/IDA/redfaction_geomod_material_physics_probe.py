import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import ida_segment
import ida_ua
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "material_variant_selector_scalar": 0x00455F50,
    "material_variant_selector_scalar_core": 0x00455F70,
    "material_system_init": 0x00485A30,
    "material_system_shutdown": 0x00485A70,
    "material_table_load": 0x00485B90,
    "material_hit_sounds_build": 0x004863C0,
    "material_name_to_index": 0x004867A0,
    "bitmap_material_to_index": 0x004867F0,
    "bitmap_prefix_to_material_index": 0x00486850,
    "material_restitution_get": 0x00486950,
    "material_friction_get": 0x00486980,
    "material_density_get": 0x004869B0,
    "material_buoyancy_get": 0x004869E0,
    "material_traction_get": 0x00486A10,
    "material_debris_bitmap_get": 0x00486A40,
    "material_sound_select": 0x00486A80,
    "sound_resource_load": 0x00567F80,
    "sound_system_ready": 0x005692E0,
    "table_file_open": 0x00578EA0,
    "table_required_token": 0x005797A0,
    "table_optional_token": 0x00579630,
    "table_float_read": 0x00579C20,
    "table_string_read": 0x00579FB0,
}

FUNCTION_RANGES = {
    0x004869E0: 0x00486A07,
}

GLOBALS = {
    "material_name_pointers": 0x0066283C,
    "material_hit_sound_count_matrix": 0x006FFD08,
    "material_physics_table": 0x006FFE98,
    "material_hit_sound_pair_vectors": 0x006FFFB0,
    "material_custom_sound_sets": 0x00700460,
    "material_bitmap_prefix_registry": 0x0070046C,
    "sound_system_ready": 0x01808960,
}

MATERIAL_RECORD_LAYOUT = {
    "stride": 0x1C,
    "count": 10,
    "fields": {
        "elasticity_restitution": 0x00,
        "friction": 0x04,
        "density": 0x08,
        "buoyancy": 0x0C,
        "traction": 0x10,
        "debris_bitmap_handle": 0x14,
        "debris_bitmap_auxiliary": 0x18,
    },
}

MAX_DECOMPILE_CHARS = 600000


def hex_ea(ea):
    return "0x%08X" % ea


def read_string(ea):
    contents = ida_bytes.get_strlit_contents(ea, -1, ida_nalt.STRTYPE_C)
    if contents is None:
        return ""
    try:
        return contents.decode("utf-8", errors="replace")
    except Exception:
        return repr(contents)


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:MAX_DECOMPILE_CHARS] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def ensure_functions():
    created = []
    for start_ea, end_ea in sorted(FUNCTION_RANGES.items()):
        if ida_funcs.get_func(start_ea):
            continue
        cursor = start_ea
        while cursor < end_ea:
            instruction_size = ida_ua.create_insn(cursor)
            cursor += instruction_size if instruction_size > 0 else 1
        if not ida_funcs.add_func(start_ea, end_ea):
            raise RuntimeError("Failed to create function at %s" % hex_ea(start_ea))
        created.append(
            {"address": hex_ea(start_ea), "end_address": hex_ea(end_ea)}
        )
    return created


def function_record(requested_ea):
    function = ida_funcs.get_func(requested_ea)
    if not function:
        return {"requested_address": hex_ea(requested_ea), "missing": True}

    function_bytes = ida_bytes.get_bytes(
        function.start_ea, function.end_ea - function.start_ea
    ) or b""
    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        callers.append(
            {
                "site": hex_ea(reference_ea),
                "function": hex_ea(caller.start_ea) if caller else "",
                "name": ida_funcs.get_func_name(caller.start_ea) if caller else "",
            }
        )

    callees = {}
    data_references = {}
    strings = {}
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                entry = callees.setdefault(
                    callee.start_ea,
                    {
                        "address": hex_ea(callee.start_ea),
                        "name": ida_funcs.get_func_name(callee.start_ea),
                        "sites": [],
                    },
                )
                entry["sites"].append(hex_ea(item_ea))
        for target_ea in idautils.DataRefsFrom(item_ea):
            segment = ida_segment.getseg(target_ea)
            entry = data_references.setdefault(
                target_ea,
                {
                    "address": hex_ea(target_ea),
                    "name": idc.get_name(target_ea),
                    "segment": ida_segment.get_segm_name(segment) if segment else "",
                    "sites": [],
                },
            )
            entry["sites"].append(hex_ea(item_ea))
            value = read_string(target_ea)
            if value:
                string_entry = strings.setdefault(
                    target_ea,
                    {
                        "address": hex_ea(target_ea),
                        "value": value,
                        "sites": [],
                    },
                )
                string_entry["sites"].append(hex_ea(item_ea))

    return {
        "requested_address": hex_ea(requested_ea),
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "comment": ida_funcs.get_func_cmt(function, True) or "",
        "size": function.end_ea - function.start_ea,
        "bytes_sha256": hashlib.sha256(function_bytes).hexdigest(),
        "callers": callers,
        "callees": [callees[ea] for ea in sorted(callees)],
        "data_references": [
            data_references[ea] for ea in sorted(data_references)
        ],
        "strings": [strings[ea] for ea in sorted(strings)],
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "text": ida_lines.tag_remove(
                    idc.generate_disasm_line(item_ea, 0) or ""
                ),
            }
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
    }


def global_record(address):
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
        "ida_type": idc.get_type(address) or "",
        "comment": idc.get_cmt(address, True) or "",
        "initial_bytes": (ida_bytes.get_bytes(address, 16) or b"").hex(),
        "references": references,
    }


def range_references(start_ea, end_ea):
    references = {}
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        for item_ea in idautils.FuncItems(function_ea):
            for target_ea in idautils.DataRefsFrom(item_ea):
                if start_ea <= target_ea < end_ea:
                    entry = references.setdefault(
                        item_ea,
                        {
                            "site": hex_ea(item_ea),
                            "function": hex_ea(function.start_ea),
                            "name": ida_funcs.get_func_name(function.start_ea),
                            "target": hex_ea(target_ea),
                            "target_name": idc.get_name(target_ea),
                            "disassembly": ida_lines.tag_remove(
                                idc.generate_disasm_line(item_ea, 0) or ""
                            ),
                        },
                    )
    return [references[ea] for ea in sorted(references)]


def pointer_string_table(address, count):
    records = []
    for index in range(count):
        pointer_address = address + index * 4
        string_address = ida_bytes.get_dword(pointer_address)
        records.append(
            {
                "index": index,
                "pointer_address": hex_ea(pointer_address),
                "string_address": hex_ea(string_address),
                "value": read_string(string_address),
            }
        )
    return records


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    created_functions = ensure_functions()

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
        "created_functions": created_functions,
        "targets": {
            name: function_record(ea) for name, ea in sorted(TARGETS.items())
        },
        "globals": {
            name: global_record(ea) for name, ea in sorted(GLOBALS.items())
        },
        "material_storage_references": range_references(0x006FFD08, 0x006FFFB0),
        "material_record_layout": MATERIAL_RECORD_LAYOUT,
        "material_names": pointer_string_table(0x0066283C, 10),
    }
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    missing_count = sum(
        1 for record in report["targets"].values() if record.get("missing")
    )
    decompile_failures = sum(
        1
        for record in report["targets"].values()
        if record.get("pseudocode", "").startswith("<decompile failed")
    )
    print(
        "UNREALRED_GEOMOD_MATERIAL_PHYSICS targets=%d missing=%d decompile_failures=%d globals=%d range_refs=%d sha256=%s"
        % (
            len(TARGETS),
            missing_count,
            decompile_failures,
            len(GLOBALS),
            len(report["material_storage_references"]),
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
