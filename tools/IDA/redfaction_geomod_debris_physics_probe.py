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
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

TARGETS = {
    "vector_divide_by_scalar": 0x0040D4C0,
    "vector_subtract_in_place": 0x0041C860,
    "physical_debris_list_init": 0x00418270,
    "physical_debris_expiry_health_update": 0x004182C0,
    "physical_debris_contact_response": 0x00418350,
    "physical_debris_contact_effect": 0x00418390,
    "generic_physics_state_deactivate": 0x0041F060,
    "physical_debris_update": 0x00418470,
    "physical_debris_create": 0x00418AB0,
    "physical_debris_destroy": 0x004190E0,
    "physical_debris_bounce_event_resolve": 0x00419470,
    "physical_debris_active_state_test": 0x004194F0,
    "physical_debris_spawn_config_init": 0x00419580,
    "geomod_debris_spawn": 0x00483DB0,
    "material_restitution_get": 0x00486950,
    "material_friction_get": 0x00486980,
    "material_density_get": 0x004869B0,
    "generic_object_setup_construct": 0x00412920,
    "generic_object_setup_destroy": 0x00412980,
    "generic_object_create": 0x004B7E00,
    "generic_object_room_link_update": 0x004BC210,
    "generic_physics_work_batch_append": 0x004B4420,
    "generic_object_frame_update": 0x004B8FB0,
    "generic_physics_work_batch_execute": 0x004B8C20,
    "generic_physics_work_batch_construct": 0x0051EBE0,
    "generic_physics_special_body_test": 0x004BB460,
    "generic_physics_batch_contact_solve": 0x004BFDF0,
    "physical_debris_pair_contact_resolve": 0x004D2F10,
    "generic_physics_flag_0x10_collision_pass": 0x004D36F0,
    "generic_physics_commit_full_step": 0x004D52B0,
    "generic_physics_commit_collision_response": 0x004D5390,
    "generic_physics_body_integrate": 0x004D8640,
    "generic_physics_body_finalize": 0x004D9170,
    "generic_object_post_physics_state_update": 0x004B9AB0,
    "generic_object_common_post_move": 0x004B7710,
    "generic_object_physics_step_gate": 0x004B9880,
    "generic_object_post_physics_flag_update": 0x004B7BA0,
    "generic_physics_state_init_from_setup": 0x004D7580,
    "generic_physics_state_finalize_init": 0x004D7A00,
    "generic_physics_state_frame_reset": 0x004D7C90,
    "generic_object_allocate_by_type": 0x004B82E0,
    "physical_debris_object_allocate": 0x004BDE40,
    "generic_type_update": 0x004B9420,
    "generic_type_lists_update": 0x004B9590,
    "physical_debris_external_update": 0x004BC5B0,
    "generic_object_delete_dispatch": 0x004B73B0,
    "generic_physics_wake_or_register": 0x004BFCF0,
    "solid_dynamic_collision_register": 0x00526320,
    "solid_dynamic_collision_unregister": 0x005263D0,
}

GLOBALS = {
    "material_physics_table": 0x006FFE98,
    "geomod_default_material_physics_record": 0x006FFEB4,
    "physics_gravity_acceleration": 0x00662E18,
    "physics_frame_delta_seconds": 0x00663EC8,
    "physical_debris_count": 0x00680820,
    "object_type3_active_count": 0x007D0C78,
    "physical_debris_list_sentinel": 0x00680828,
    "physical_debris_list_head": 0x00680AB4,
    "physical_debris_list_tail": 0x00680AB8,
    "world_solid": 0x006FC420,
}

MAX_DECOMPILE_CHARS = 600000


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:MAX_DECOMPILE_CHARS] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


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
        "initial_bytes": (ida_bytes.get_bytes(address, 16) or b"").hex(),
        "references": references,
    }


def instruction_text_search(token):
    matches = []
    for function_ea in idautils.Functions():
        function = ida_funcs.get_func(function_ea)
        for item_ea in idautils.FuncItems(function_ea):
            text = ida_lines.tag_remove(idc.generate_disasm_line(item_ea, 0) or "")
            if token.lower() in text.lower():
                matches.append(
                    {
                        "address": hex_ea(item_ea),
                        "function": hex_ea(function.start_ea),
                        "name": ida_funcs.get_func_name(function.start_ea),
                        "disassembly": text,
                    }
                )
    return matches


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
        "globals": {
            name: global_record(ea) for name, ea in sorted(GLOBALS.items())
        },
        "instruction_searches": {
            "immediate_0x80000": instruction_text_search("80000h"),
        },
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
        "UNREALRED_GEOMOD_DEBRIS_PHYSICS targets=%d missing=%d decompile_failures=%d globals=%d sha256=%s"
        % (
            len(TARGETS),
            missing_count,
            decompile_failures,
            len(GLOBALS),
            executable_sha256,
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
