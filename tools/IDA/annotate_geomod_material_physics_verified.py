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
import ida_typeinf
import ida_ua
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

FUNCTION_RANGES = {
    0x004869E0: 0x00486A07,
}

FUNCTIONS = {
    0x00455F50: (
        "rf_floor_float",
        "Returns floor(value) as a float through rf_floor_float_core; the inherited decorated log label is incorrect.",
    ),
    0x00455F70: (
        "rf_floor_float_core",
        "Calls CRT floor(double) for the supplied float and returns the rounded-down result as a float.",
    ),
    0x00485A30: (
        "rf_material_system_init",
        "Registers material shutdown, initializes the bitmap-prefix registry, loads materials.tbl and foley.tbl, and builds material-pair hit sounds when the sound system is ready.",
    ),
    0x00485A70: (
        "rf_material_system_shutdown",
        "Destroys bitmap-prefix entries, all upper-triangle material-pair sound vectors, and custom sound-set entries, then resets their owning vectors.",
    ),
    0x00485B90: (
        "rf_material_tables_load",
        "Loads ten named material records and the 10x10 hit-sound count matrix from materials.tbl, then parses optional custom sound sets from foley.tbl.",
    ),
    0x004863C0: (
        "rf_material_hit_sounds_build",
        "Builds upper-triangle material-pair sound vectors from the 10x10 count matrix, loading both directional Name_hit_Name filename families into each canonical pair.",
    ),
    0x004867A0: (
        "rf_material_name_to_index",
        "Case-insensitively resolves a name through the executable's fixed ten-entry material-name table; unknown names return Default id 0.",
    ),
    0x004867F0: (
        "rf_bitmap_material_to_index",
        "Converts a raw bitmap or face-material identifier to a cached material id; -1 and unresolved names map to Default id 0.",
    ),
    0x00486850: (
        "rf_bitmap_prefix_to_material_index",
        "Extracts the substring before the first underscore, case-insensitively matches the materials.tbl bitmap-prefix registry in insertion order, and returns Default id 0 when absent or unmatched.",
    ),
    0x00486950: (
        "rf_material_restitution_get",
        "Returns record elasticity/restitution for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x00486980: (
        "rf_material_friction_get",
        "Returns record friction for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x004869B0: (
        "rf_material_density_get",
        "Returns record density for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x004869E0: (
        "rf_material_buoyancy_get",
        "Returns record buoyancy for ids 1 through 9 and falls back to Default record 0 for every other id; no direct retail callsite is present.",
    ),
    0x00486A10: (
        "rf_material_traction_get",
        "Returns record traction for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x00486A40: (
        "rf_material_debris_bitmap_get",
        "Returns the debris-bitmap handle and opaque loader auxiliary value for ids 1 through 9; invalid or Default id returns handle -1 and auxiliary 0.",
    ),
    0x00486A80: (
        "rf_geomod_debris_material_sound_select",
        "Canonicalizes the material pair and selects index floor(count * (1 - size_factor)), clamped to the pair vector; returns -1 when the vector is empty.",
    ),
    0x00567F80: (
        "rf_sound_resource_load",
        "Loads a sound resource through the five-argument backend with the final backend option fixed to zero.",
    ),
    0x005692E0: (
        "rf_sound_system_ready_get",
        "Returns the sound-system ready byte used to gate material hit-sound resource construction.",
    ),
}

PROTOTYPES = {
    0x00455F50: "float __cdecl rf_floor_float(float value);",
    0x00455F70: "float __cdecl rf_floor_float_core(float value);",
    0x004867A0: "int __cdecl rf_material_name_to_index(const char *name);",
    0x004867F0: "int __cdecl rf_bitmap_material_to_index(int bitmap_material_id);",
    0x00486850: "int __cdecl rf_bitmap_prefix_to_material_index(const char *bitmap_name);",
    0x00486950: "float __cdecl rf_material_restitution_get(int material_id);",
    0x00486980: "float __cdecl rf_material_friction_get(int material_id);",
    0x004869B0: "float __cdecl rf_material_density_get(int material_id);",
    0x004869E0: "float __cdecl rf_material_buoyancy_get(int material_id);",
    0x00486A10: "float __cdecl rf_material_traction_get(int material_id);",
    0x00486A40: "int __cdecl rf_material_debris_bitmap_get(int material_id, int *auxiliary);",
    0x00486A80: "int __cdecl rf_geomod_debris_material_sound_select(int material_a, int material_b, float size_factor);",
    0x00567F80: "int __cdecl rf_sound_resource_load(const char *filename, float distance, float volume, float scale);",
}

GLOBALS = {
    0x0066283C: "rf_material_names",
    0x006FFD08: "rf_material_hit_sound_count_matrix",
    0x006FFE98: "rf_material_physics_records",
    0x006FFFB0: "rf_material_hit_sound_pair_vectors",
    0x00700460: "rf_material_custom_sound_sets",
    0x0070046C: "rf_material_bitmap_prefix_registry",
    0x01808960: "rf_sound_system_ready",
}

GLOBAL_TYPES = {
    0x0066283C: "const char *rf_material_names[10];",
    0x006FFD08: "int rf_material_hit_sound_count_matrix[10][10];",
    0x006FFE98: "RFMaterialPhysicsRecord rf_material_physics_records[10];",
}

TYPE_DECLARATIONS = r"""
typedef struct RFMaterialPhysicsRecord {
    float elasticity;
    float friction;
    float density;
    float buoyancy;
    float traction;
    int debris_bitmap_handle;
    int debris_bitmap_auxiliary;
} RFMaterialPhysicsRecord;
"""

DATA_COMMENTS = {
    0x0066283C: "Canonical material ids: 0 Default, 1 Rock, 2 Metal, 3 Flesh, 4 Water, 5 Lava, 6 Solid, 7 Sand, 8 Ice, 9 Glass. This executable table, not materials.tbl record order, assigns ids.",
    0x006FFD08: "Row-major 10x10 directional hit-sound counts loaded from materials.tbl. This 400-byte block ends exactly where the physics records begin.",
    0x006FFE98: "Ten 0x1C-byte loader-authored records. GeoMod debris uses id 1 Rock: elasticity 0.5, friction 0.5, density 2500, buoyancy 0.8, traction 1 in the verified retail materials.tbl.",
    0x006FFFB0: "One hundred 12-byte sound-handle vectors indexed [min_material][max_material]; only the upper triangle is built and destroyed. This 1200-byte block ends at 0x700460.",
    0x00700460: "Twelve-byte owning vector of optional custom sound-set objects parsed from foley.tbl.",
    0x0070046C: "Twelve-byte owning vector of bitmap-prefix records parsed from materials.tbl; matching is exact and insertion ordered after splitting at the first underscore.",
}

INSTRUCTION_COMMENTS = {
    0x00485D58: "Write elasticity/restitution at record +0x00 using material_id * 0x1C.",
    0x00485D82: "Write friction at record +0x04.",
    0x00485DAC: "Write density at record +0x08.",
    0x00485DB2: "Retail table token is misspelled '$bouyancy:'; compatibility loaders must preserve this spelling.",
    0x00485DD6: "Write buoyancy at record +0x0C.",
    0x00485E00: "Write traction at record +0x10.",
    0x00485F0F: "An empty debris-bitmap token stores handle -1 and auxiliary 0; it does not allocate replacement geometry.",
    0x00486027: "Write one authored count at [resolved_row_material][resolved_column_material]; both labels are mapped through the executable's fixed name table.",
    0x0048648B: "For canonical pair i<=j, Name[i]_hit_Name[j] uses directional count matrix[j][i].",
    0x0048660E: "The reverse Name[j]_hit_Name[i] family uses matrix[i][j] and appends to the same canonical pair vector.",
    0x00486ADB: "This call is floor(float), not logarithm: variant index = floor(count * (1 - size_factor)) before clamping.",
}


def hex_ea(ea):
    return "0x%08X" % ea


def ensure_functions():
    results = []
    for start_ea, end_ea in sorted(FUNCTION_RANGES.items()):
        function = ida_funcs.get_func(start_ea)
        if function and function.start_ea == start_ea:
            status = "existing"
        else:
            cursor = start_ea
            while cursor < end_ea:
                instruction_size = ida_ua.create_insn(cursor)
                cursor += instruction_size if instruction_size > 0 else 1
            ida_funcs.add_func(start_ea, end_ea)
            function = ida_funcs.get_func(start_ea)
            status = (
                "created"
                if function and function.start_ea == start_ea
                else "failed"
            )
        results.append(
            {
                "address": hex_ea(start_ea),
                "end_address": hex_ea(end_ea),
                "status": status,
            }
        )
    return results


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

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
        "function_ranges": ensure_functions(),
        "functions": [],
        "globals": [],
        "data_comments": [],
        "instruction_comments": [],
        "type_declaration_errors": idc.parse_decls(
            TYPE_DECLARATIONS, ida_typeinf.PT_SIL
        ),
    }

    for ea, (name, comment) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        named = bool(ida_name.set_name(ea, name, ida_name.SN_FORCE))
        commented = bool(function and ida_funcs.set_func_cmt(function, comment, True))
        prototype = PROTOTYPES.get(ea)
        typed = bool(idc.SetType(ea, prototype)) if prototype else True
        report["functions"].append(
            {
                "address": hex_ea(ea),
                "name": name,
                "function_start": hex_ea(function.start_ea) if function else "",
                "named": named,
                "commented": commented,
                "prototype": prototype or "",
                "typed": typed,
                "code_refs": [hex_ea(ref) for ref in idautils.CodeRefsTo(ea, False)],
            }
        )

    for ea, name in sorted(GLOBALS.items()):
        named = bool(
            ida_name.set_name(ea, name, ida_name.SN_FORCE | ida_name.SN_PUBLIC)
        )
        declaration = GLOBAL_TYPES.get(ea)
        typed = bool(idc.SetType(ea, declaration)) if declaration else True
        report["globals"].append(
            {
                "address": hex_ea(ea),
                "name": name,
                "named": named,
                "resolved": idc.get_name_ea_simple(name) == ea,
                "declaration": declaration or "",
                "typed": typed,
            }
        )

    for ea, comment in sorted(DATA_COMMENTS.items()):
        report["data_comments"].append(
            {
                "address": hex_ea(ea),
                "comment": comment,
                "commented": bool(ida_bytes.set_cmt(ea, comment, True)),
            }
        )

    for ea, comment in sorted(INSTRUCTION_COMMENTS.items()):
        report["instruction_comments"].append(
            {
                "address": hex_ea(ea),
                "comment": comment,
                "commented": bool(ida_bytes.set_cmt(ea, comment, True)),
            }
        )

    ida_loader.save_database()
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    failures = sum(
        1
        for entry in report["function_ranges"]
        if entry["status"] == "failed"
    )
    failures += sum(
        1
        for entry in report["functions"]
        if not entry["function_start"]
        or not entry["named"]
        or not entry["commented"]
        or not entry["typed"]
    )
    failures += sum(
        1
        for entry in report["globals"]
        if not entry["named"] or not entry["resolved"] or not entry["typed"]
    )
    failures += sum(
        1
        for category in ("data_comments", "instruction_comments")
        for entry in report[category]
        if not entry["commented"]
    )
    if report["type_declaration_errors"]:
        failures += report["type_declaration_errors"]

    print(
        "UNREALRED_GEOMOD_MATERIAL_ANNOTATE ranges=%d functions=%d globals=%d data_comments=%d instructions=%d type_errors=%d failed=%d"
        % (
            len(report["function_ranges"]),
            len(report["functions"]),
            len(report["globals"]),
            len(report["data_comments"]),
            len(report["instruction_comments"]),
            report["type_declaration_errors"],
            failures,
        )
    )
    if failures:
        raise RuntimeError("One or more material-system annotations failed.")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
