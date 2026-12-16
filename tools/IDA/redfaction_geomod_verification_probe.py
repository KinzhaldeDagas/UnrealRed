import hashlib
import json
import math
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_nalt
import idautils
import idc


TARGETS = {
    "physical_debris_list_init": 0x00418270,
    "physical_debris_expiry_health_update": 0x004182C0,
    "physical_debris_contact_response": 0x00418350,
    "physical_debris_contact_effect": 0x00418390,
    "geomod_execute": 0x00484780,
    "geomod_execute_step": 0x00484920,
    "debris_subdivide": 0x00484090,
    "debris_spawn": 0x00483DB0,
    "geomod_admission": 0x00484E60,
    "geomod_replay": 0x004853B0,
    "geomod_queue_update": 0x00449FF0,
    "geomod_network_send": 0x0049BDD0,
    "geomod_network_history_append": 0x00449C40,
    "geomod_live_packet_29_receive": 0x0049C440,
    "geomod_sync_packet_17_receive": 0x0049C7E0,
    "geomod_sync_packet_17_send_history": 0x004AF3F0,
    "cutter_registry_lookup": 0x0044A410,
    "cutter_registry_resolve": 0x0044A550,
    "geomod_queue_operation": 0x0044A0D0,
    "geomod_queue_global_init": 0x00449E40,
    "geomod_queue_level_init": 0x00449F90,
    "geomod_impact_fragment_spawn": 0x004C4700,
    "geomod_impact_fragment_allocate": 0x004C4AA0,
    "geomod_impact_fragment_link": 0x004C4B40,
    "geomod_impact_fragment_mesh_build": 0x004C4C30,
    "geomod_postcut_world_object_update": 0x004B8670,
    "geomod_postcut_fragment_update": 0x004C5670,
    "geomod_postcut_glass_shard_invalidate": 0x004C7790,
    "glass_shard_room_bucket_unlink": 0x004C7850,
    "glass_shard_pool_release": 0x004C7920,
    "glass_shard_system_init": 0x004C5C50,
    "glass_shard_system_update": 0x004C5EE0,
    "glass_shard_room_bucket_link": 0x004C6ED0,
    "glass_shard_pool_allocate": 0x004C85A0,
    "georegion_apply": 0x004780B0,
    "georegion_load": 0x0047E3C0,
    "liquid_room_level_update": 0x00479A30,
    "liquid_room_depth_query": 0x00479B30,
    "liquid_room_level_transition_start": 0x00479CD0,
    "level_has_liquid_room": 0x00479F20,
    "physical_debris_update": 0x00418470,
    "physical_debris_create": 0x00418AB0,
    "physical_debris_destroy": 0x004190E0,
    "physical_debris_config_init": 0x00419580,
    "physical_debris_bounce_range": 0x00419470,
    "physical_debris_update_gate": 0x004194F0,
    "physical_debris_sound_select": 0x00486A80,
    "object_delete_dispatch": 0x004B73B0,
    "object_type_lists_update": 0x004B9590,
    "object_mark_for_deferred_delete": 0x004BCFD0,
    "sqrt_wrapper": 0x0040CFF0,
    "sqrt_helper": 0x0040D010,
    "component_extract": 0x0051ADD0,
    "liquid_room_surface_rebuild": 0x00517470,
    "liquid_room_contains_point": 0x00517AF0,
    "component_find": 0x0051B320,
    "component_recenter": 0x0051C040,
    "boolean_stage_merge": 0x0052AFC0,
    "boolean_stage_candidates": 0x0052B620,
    "boolean_stage_split": 0x0052BE50,
    "boolean_stage_classify": 0x0052CF80,
    "boolean_stage_transfer": 0x0052D3D0,
    "boolean_stage_policy_rooms": 0x0052D560,
    "boolean_stage_cleanup": 0x0052E750,
    "boolean_stage_finish": 0x0052E7E0,
    "boolean_advance": 0x0052ADC0,
    "boolean_init": 0x0052E860,
    "shell_validate": 0x005324F0,
    "cutter_catalog_init": 0x0053AD10,
    "geomod_default_material": 0x0053A0E0,
    "uv_project": 0x005564A0,
    "case_insensitive_string_equal": 0x005609B0,
    "weapon_definition_parse": 0x00508990,
}

KEY_STRINGS = (
    "Holey01.v3d",
    "bit_driller_single.v3d",
    "bit_driller_double.v3d",
    "Holey_APC.v3d",
    "rock01.tga",
    "Rck_Default.tga",
    "ice_ice01.tga",
    "big debris bounce",
    "geomod smoke",
    "geomod smoke in driller",
    "$Impact Decal:",
    "$Geomod Sound:",
    "decal_poly",
)

CUTTER_NAMES = (
    "Holey01.v3d",
    "bit_driller_double.v3d",
    "bit_driller_single.v3d",
    "Holey_APC.v3d",
)

EXPECTED_CUTTER_COUNTS = {
    "Holey01.v3d": (10, 16),
    "bit_driller_double.v3d": (34, 64),
    "bit_driller_single.v3d": (15, 26),
    "Holey_APC.v3d": (34, 64),
}

GLOBAL_XREF_NAMES = (
    "dword_6EDE58",
    "byte_6EDE50",
)


def hex_ea(ea):
    return "0x%08X" % ea


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:500000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def collect_edges(function):
    callers = {}
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        if caller:
            callers.setdefault(caller.start_ea, []).append(reference_ea)

    callees = {}
    for item_ea in idautils.FuncItems(function.start_ea):
        for target_ea in idautils.CodeRefsFrom(item_ea, False):
            callee = ida_funcs.get_func(target_ea)
            if callee and callee.start_ea != function.start_ea:
                callees.setdefault(callee.start_ea, []).append(item_ea)

    return (
        [
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "call_sites": [hex_ea(site) for site in sites],
            }
            for ea, sites in sorted(callers.items())
        ],
        [
            {
                "address": hex_ea(ea),
                "name": ida_funcs.get_func_name(ea),
                "call_sites": [hex_ea(site) for site in sites],
            }
            for ea, sites in sorted(callees.items())
        ],
    )


def function_summary(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return {"requested_address": hex_ea(function_ea), "missing": True}

    function_bytes = ida_bytes.get_bytes(
        function.start_ea, function.end_ea - function.start_ea
    ) or b""
    callers, callees = collect_edges(function)
    return {
        "requested_address": hex_ea(function_ea),
        "address": hex_ea(function.start_ea),
        "end_address": hex_ea(function.end_ea),
        "size": function.end_ea - function.start_ea,
        "name": ida_funcs.get_func_name(function.start_ea),
        "sha256": hashlib.sha256(function_bytes).hexdigest(),
        "callers": callers,
        "callees": callees,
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


def collect_key_strings():
    wanted = {value.lower(): value for value in KEY_STRINGS}
    results = []
    for string in idautils.Strings():
        value = str(string)
        if value.lower() not in wanted:
            continue
        references = []
        for reference_ea in idautils.DataRefsTo(string.ea):
            function = ida_funcs.get_func(reference_ea)
            references.append(
                {
                    "reference": hex_ea(reference_ea),
                    "function_address": (
                        hex_ea(function.start_ea) if function else ""
                    ),
                    "function_name": (
                        ida_funcs.get_func_name(function.start_ea) if function else ""
                    ),
                }
            )
        results.append(
            {
                "address": hex_ea(string.ea),
                "value": value,
                "references": references,
            }
        )
    return sorted(results, key=lambda entry: entry["value"].lower())


def collect_global_xrefs():
    results = {}
    for name in GLOBAL_XREF_NAMES:
        address = idc.get_name_ea_simple(name)
        references = {}
        if address != idc.BADADDR:
            for reference_ea in idautils.XrefsTo(address):
                function = ida_funcs.get_func(reference_ea.frm)
                if function:
                    references.setdefault(function.start_ea, []).append(reference_ea.frm)
        results[name] = {
            "address": hex_ea(address) if address != idc.BADADDR else "",
            "references": [
                {
                    "function_address": hex_ea(function_ea),
                    "function_name": ida_funcs.get_func_name(function_ea),
                    "sites": [hex_ea(site) for site in sites],
                    "pseudocode": decompile(function_ea),
                }
                for function_ea, sites in sorted(references.items())
            ],
        }
    return results


def build_stage_edges(targets):
    advance = targets.get("boolean_advance", {})
    stage_addresses = {
        targets[label].get("address"): label
        for label in TARGETS
        if label.startswith("boolean_stage_") and label in targets
    }
    return [
        {
            "stage": stage_addresses[callee["address"]],
            "address": callee["address"],
            "call_sites": callee["call_sites"],
        }
        for callee in advance.get("callees", [])
        if callee["address"] in stage_addresses
    ]


def vector_subtract(left, right):
    return [left[index] - right[index] for index in range(3)]


def vector_cross(left, right):
    return [
        left[1] * right[2] - left[2] * right[1],
        left[2] * right[0] - left[0] * right[2],
        left[0] * right[1] - left[1] * right[0],
    ]


def vector_dot(left, right):
    return sum(left[index] * right[index] for index in range(3))


def extract_cutter_catalog(pseudocode):
    starts = []
    for index, name in enumerate(CUTTER_NAMES):
        prefix = "if" if index == 0 else "else if"
        marker = '%s ( !_stricmp(String1, "%s") )' % (prefix, name)
        starts.append(pseudocode.index(marker))

    catalog = []
    vertex_pattern = re.compile(
        r"= sub_40CF70\(([-+0-9.eE]+), ([-+0-9.eE]+), ([-+0-9.eE]+)\);"
        r"\n\s*(?:sub_40CDF0|rf_vector_copy)\([^\n]+\);\n\s*"
        r"(?:sub_51A280|rf_solid_vertex_copy_append)\("
    )
    index_pattern = re.compile(r"= \(int \*\)sub_552200\((\d+)\);")

    for index, name in enumerate(CUTTER_NAMES):
        end = starts[index + 1] if index + 1 < len(starts) else len(pseudocode)
        block = pseudocode[starts[index]:end]
        vertices = [
            [float(component) for component in match]
            for match in vertex_pattern.findall(block)
        ]
        flat_indices = [int(value) for value in index_pattern.findall(block)]
        expected_vertex_count, expected_triangle_count = EXPECTED_CUTTER_COUNTS[name]
        if (
            len(vertices) != expected_vertex_count
            or len(flat_indices) != expected_triangle_count * 3
        ):
            raise RuntimeError(
                "Cutter extraction mismatch for %s: expected %d vertices/%d indices, "
                "got %d vertices/%d indices. Check Hex-Rays call names and text form."
                % (
                    name,
                    expected_vertex_count,
                    expected_triangle_count * 3,
                    len(vertices),
                    len(flat_indices),
                )
            )
        triangles = [
            flat_indices[offset:offset + 3]
            for offset in range(0, len(flat_indices), 3)
        ]

        center = [
            sum(vertex[axis] for vertex in vertices) / len(vertices)
            for axis in range(3)
        ]
        edges = {}
        degenerate_count = 0
        inward_count = 0
        outward_count = 0
        signed_volume_times_six = 0.0
        for triangle in triangles:
            first, second, third = [vertices[item] for item in triangle]
            normal = vector_cross(
                vector_subtract(second, first),
                vector_subtract(third, first),
            )
            normal_length = math.sqrt(vector_dot(normal, normal))
            if normal_length <= 1.0e-12:
                degenerate_count += 1
            face_center = [
                (first[axis] + second[axis] + third[axis]) / 3.0
                for axis in range(3)
            ]
            orientation = vector_dot(normal, vector_subtract(face_center, center))
            if orientation < -1.0e-9:
                inward_count += 1
            elif orientation > 1.0e-9:
                outward_count += 1
            signed_volume_times_six += vector_dot(first, vector_cross(second, third))
            for edge_start, edge_end in (
                (triangle[0], triangle[1]),
                (triangle[1], triangle[2]),
                (triangle[2], triangle[0]),
            ):
                edge = tuple(sorted((edge_start, edge_end)))
                edges[edge] = edges.get(edge, 0) + 1

        catalog.append(
            {
                "name": name,
                "vertices": vertices,
                "triangles": triangles,
                "verification": {
                    "vertex_count": len(vertices),
                    "triangle_count": len(triangles),
                    "edge_count": len(edges),
                    "euler_characteristic": len(vertices) - len(edges) + len(triangles),
                    "non_two_manifold_edge_count": sum(
                        1 for incidence in edges.values() if incidence != 2
                    ),
                    "degenerate_triangle_count": degenerate_count,
                    "inward_triangle_count": inward_count,
                    "outward_triangle_count": outward_count,
                    "signed_volume": signed_volume_times_six / 6.0,
                    "minimum_index": min(flat_indices),
                    "maximum_index": max(flat_indices),
                },
            }
        )
    return catalog


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    targets = {
        label: function_summary(address)
        for label, address in TARGETS.items()
    }
    report = {
        "idb_path": idc.get_idb_path(),
        "image_base": hex_ea(ida_nalt.get_imagebase()),
        "targets": targets,
        "boolean_dispatch_edges": build_stage_edges(targets),
        "cutter_catalog": extract_cutter_catalog(
            targets["cutter_catalog_init"]["pseudocode"]
        ),
        "global_xrefs": collect_global_xrefs(),
        "key_strings": collect_key_strings(),
    }

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_GEOMOD_VERIFY targets=%d stages=%d cutters=%d strings=%d"
        % (
            len(targets),
            len(report["boolean_dispatch_edges"]),
            len(report["cutter_catalog"]),
            len(report["key_strings"]),
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
