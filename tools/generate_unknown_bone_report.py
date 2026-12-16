#!/usr/bin/env python3

from __future__ import annotations

import csv
import struct
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

import generate_character_animation_report as base


ROOT = base.ROOT
REPORT_ROOT = base.REPORT_ROOT
ENTITY_COVERAGE_CSV = REPORT_ROOT / "entity_table_coverage.csv"
ENTITY_COVERAGE_MD = REPORT_ROOT / "entity_table_coverage.md"
UNKNOWN_REPORT_CSV = REPORT_ROOT / "unknown_bone_rows_deep_dive.csv"
UNKNOWN_REPORT_MD = REPORT_ROOT / "unknown_bone_rows_deep_dive.md"
MISMATCH_AUDIT_CSV = REPORT_ROOT / "mesh_reference_mismatch_audit.csv"
MISMATCH_AUDIT_MD = REPORT_ROOT / "mesh_reference_mismatch_audit.md"

V3M_SIGNATURE = 0x52463344
V3C_SIGNATURE = 0x5246434D
V3D_VERSION = 0x00040000
V3D_END = 0x00000000
V3D_SUBMESH = 0x5355424D
V3D_COL_SPHERE = 0x43535048
V3D_BONE = 0x424F4E45
V3D_DUMB = 0x44554D42
V3D_ALIGNMENT = 0x10
RFA_SIGNATURE = 0x46564D56
RFA_VERSION_7 = 0x7
RFA_VERSION_8 = 0x8

V3D_HEADER = struct.Struct("<10I")
V3D_SECTION_HEADER = struct.Struct("<II")
V3D_BATCH_INFO = struct.Struct("<7HI")
RFA_HEADER = struct.Struct("<IIff7I4f3f")


@dataclass
class MeshSectionInfluenceStats:
    vertex_count: int = 0
    triangle_count: int = 0
    bone_links_size: int = 0
    skinned: bool = False
    weighted_influences: int = 0
    explicit_invalid_influences: int = 0
    bone_reference_counts: Counter[int] = field(default_factory=Counter)


@dataclass
class MeshInspection:
    mesh_file: str
    signature_name: str = ""
    animated_source: bool = False
    parse_error: str = ""
    declared_submesh_count: int = 0
    declared_total_vertices: int = 0
    declared_total_triangles: int = 0
    declared_collision_spheres: int = 0
    bone_count: int = 0
    collision_sphere_count: int = 0
    dumb_section_count: int = 0
    submesh_count: int = 0
    lod_count: int = 0
    section_count: int = 0
    prop_point_count: int = 0
    skinned_section_count: int = 0
    total_vertices: int = 0
    total_triangles: int = 0
    total_weighted_influences: int = 0
    total_invalid_weighted_influences: int = 0
    total_palette_bones: int = 0
    submesh_names: list[str] = field(default_factory=list)
    bone_names: list[str] = field(default_factory=list)
    section_stats: list[MeshSectionInfluenceStats] = field(default_factory=list)


@dataclass
class AnimationInspection:
    logical_file: str
    bone_tracks: int = 0
    zero_blend_weight_tracks: int = 0
    nonzero_blend_weight_tracks: int = 0
    parse_error: str = ""


class BinaryReader:
    def __init__(self, data: bytes):
        self.data = data
        self.offset = 0

    def tell(self) -> int:
        return self.offset

    def seek(self, offset: int) -> None:
        if offset < 0 or offset > len(self.data):
            raise ValueError(f"Seek outside data: {offset}")
        self.offset = offset

    def read_struct(self, fmt: struct.Struct):
        end = self.offset + fmt.size
        if end > len(self.data):
            raise EOFError("Unexpected end of data")
        values = fmt.unpack_from(self.data, self.offset)
        self.offset = end
        return values

    def read_bytes(self, count: int) -> bytes:
        end = self.offset + count
        if end > len(self.data):
            raise EOFError("Unexpected end of data")
        value = self.data[self.offset:end]
        self.offset = end
        return value

    def read_u8(self) -> int:
        return self.read_struct(struct.Struct("<B"))[0]

    def read_u16(self) -> int:
        return self.read_struct(struct.Struct("<H"))[0]

    def read_i32(self) -> int:
        return self.read_struct(struct.Struct("<i"))[0]

    def read_u32(self) -> int:
        return self.read_struct(struct.Struct("<I"))[0]

    def read_cstring(self) -> str:
        start = self.offset
        while self.offset < len(self.data) and self.data[self.offset] != 0:
            self.offset += 1
        if self.offset >= len(self.data):
            raise EOFError("Unterminated string")
        result = self.data[start:self.offset].decode("latin1", "ignore")
        self.offset += 1
        return result


def align_to_boundary(value: int, alignment: int) -> int:
    return (value + alignment - 1) & ~(alignment - 1)


def is_valid_slice(data: bytes, offset: int, size: int) -> bool:
    return offset >= 0 and size >= 0 and offset + size <= len(data)


def read_null_terminated_ansi(raw: bytes) -> str:
    return raw.split(b"\0", 1)[0].decode("latin1", "ignore")


def try_build_batch_layouts(
    data_bytes: bytes,
    flags: int,
    unknown0: int,
    batch_infos: list[tuple[int, int, int, int, int, int, int, int]],
    decode_unknown_tail_as_float_pairs: bool,
) -> tuple[list[dict[str, int | bool]], int] | None:
    layouts: list[dict[str, int | bool]] = []
    data_offset = align_to_boundary(len(batch_infos) * 56, V3D_ALIGNMENT)

    for vertices_count, triangles_count, positions_size, indices_size, unknown_size, bone_links_size, tex_coords_size, _ in batch_infos:
        plane_data_offset = align_to_boundary(data_offset + positions_size + positions_size + tex_coords_size + indices_size, V3D_ALIGNMENT)
        if (flags & 0x20) != 0:
            unknown_data_offset = align_to_boundary(plane_data_offset + triangles_count * 4 * 4, V3D_ALIGNMENT)
        else:
            unknown_data_offset = plane_data_offset

        bone_links_offset = align_to_boundary(unknown_data_offset + unknown_size, V3D_ALIGNMENT)
        unknown_tail_offset = align_to_boundary(bone_links_offset + bone_links_size, V3D_ALIGNMENT)
        unknown_tail_size = 0
        if (flags & 0x1) != 0:
            unknown_tail_size = unknown0 * (8 if decode_unknown_tail_as_float_pairs else 2)

        layout = {
            "positions_offset": data_offset,
            "normals_offset": align_to_boundary(data_offset + positions_size, V3D_ALIGNMENT),
            "tex_coords_offset": align_to_boundary(align_to_boundary(data_offset + positions_size, V3D_ALIGNMENT) + positions_size, V3D_ALIGNMENT),
            "indices_offset": align_to_boundary(align_to_boundary(align_to_boundary(data_offset + positions_size, V3D_ALIGNMENT) + positions_size, V3D_ALIGNMENT) + tex_coords_size, V3D_ALIGNMENT),
            "plane_data_offset": plane_data_offset,
            "unknown_data_offset": unknown_data_offset,
            "bone_links_offset": bone_links_offset,
            "unknown_tail_offset": unknown_tail_offset,
            "unknown_tail_size": unknown_tail_size,
            "unknown_tail_float_decode": decode_unknown_tail_as_float_pairs,
        }

        next_offset = plane_data_offset
        if (flags & 0x20) != 0:
            next_offset = align_to_boundary(next_offset + triangles_count * 4 * 4, V3D_ALIGNMENT)
        next_offset = align_to_boundary(next_offset + unknown_size, V3D_ALIGNMENT)
        next_offset = align_to_boundary(next_offset + bone_links_size, V3D_ALIGNMENT)
        if (flags & 0x1) != 0:
            next_offset = align_to_boundary(next_offset + unknown_tail_size, V3D_ALIGNMENT)

        if not (
            is_valid_slice(data_bytes, int(layout["positions_offset"]), positions_size)
            and is_valid_slice(data_bytes, int(layout["normals_offset"]), positions_size)
            and is_valid_slice(data_bytes, int(layout["tex_coords_offset"]), tex_coords_size)
            and is_valid_slice(data_bytes, int(layout["indices_offset"]), indices_size)
            and (((flags & 0x20) == 0) or is_valid_slice(data_bytes, int(layout["plane_data_offset"]), triangles_count * 16))
            and is_valid_slice(data_bytes, int(layout["unknown_data_offset"]), unknown_size)
            and is_valid_slice(data_bytes, int(layout["bone_links_offset"]), bone_links_size)
            and is_valid_slice(data_bytes, int(layout["unknown_tail_offset"]), unknown_tail_size)
        ):
            return None

        layouts.append(layout)
        data_offset = next_offset

    return layouts, data_offset


def inspect_v3d_mesh(mesh_file: str, mesh_entries: list[dict[str, str]]) -> MeshInspection:
    inspection = MeshInspection(mesh_file=mesh_file)
    try:
        mesh_bytes = base.read_member_from_archive(base.ROOT / "Red Faction" / "meshes.vpp", mesh_entries, mesh_file)
    except Exception as exc:
        inspection.parse_error = str(exc)
        return inspection

    data = mesh_bytes.encode("latin1", "ignore")
    reader = BinaryReader(data)
    try:
        header = reader.read_struct(V3D_HEADER)
        signature = header[0]
        version = header[1]
        inspection.signature_name = {
            V3C_SIGNATURE: "v3c",
            V3M_SIGNATURE: "v3m",
        }.get(signature, f"0x{signature:08X}")
        inspection.animated_source = signature == V3C_SIGNATURE
        inspection.declared_submesh_count = header[2]
        inspection.declared_total_vertices = header[3]
        inspection.declared_total_triangles = header[4]
        inspection.declared_collision_spheres = header[9]

        if signature not in {V3C_SIGNATURE, V3M_SIGNATURE}:
            inspection.parse_error = "unsupported_mesh_signature"
            return inspection
        if version != V3D_VERSION:
            inspection.parse_error = f"unsupported_mesh_version=0x{version:08X}"
            return inspection

        while reader.tell() + V3D_SECTION_HEADER.size <= len(data):
            section_type, section_size = reader.read_struct(V3D_SECTION_HEADER)
            section_start = reader.tell()

            if section_type == V3D_END:
                break

            if section_type == V3D_BONE:
                bone_count = reader.read_u32()
                inspection.bone_count = bone_count
                for _ in range(bone_count):
                    raw = reader.read_bytes(56)
                    inspection.bone_names.append(read_null_terminated_ansi(raw[:24]))
            elif section_type == V3D_COL_SPHERE:
                inspection.collision_sphere_count += 1
                reader.read_bytes(min(section_size, 44))
            elif section_type == V3D_DUMB:
                if section_size % 56 == 0:
                    inspection.dumb_section_count += section_size // 56
                reader.seek(min(section_start + section_size, len(data)))
            elif section_type == V3D_SUBMESH:
                inspection.submesh_count += 1
                inspection.submesh_names.append(read_null_terminated_ansi(reader.read_bytes(24)))
                reader.read_bytes(24)  # group
                version = reader.read_u32()
                lod_count = reader.read_u32()
                inspection.lod_count += lod_count
                reader.read_bytes(lod_count * 4)
                reader.read_bytes(40)

                for _ in range(lod_count):
                    flags = reader.read_u32()
                    unknown0 = reader.read_u32()
                    batch_count = reader.read_u16()
                    data_size = reader.read_u32()
                    data_bytes = reader.read_bytes(data_size)
                    reader.read_i32()  # trailing marker

                    batch_infos = [reader.read_struct(V3D_BATCH_INFO) for _ in range(batch_count)]
                    prop_count = reader.read_u32()
                    texture_count = reader.read_u32()
                    inspection.prop_point_count += prop_count

                    for _ in range(texture_count):
                        reader.read_u8()
                        reader.read_cstring()

                    inspection.section_count += batch_count
                    layouts_result = try_build_batch_layouts(data_bytes, flags, unknown0, batch_infos, False)
                    if layouts_result is None and (flags & 0x1) != 0:
                        layouts_result = try_build_batch_layouts(data_bytes, flags, unknown0, batch_infos, True)
                    layouts = layouts_result[0] if layouts_result else None

                    for batch_index, batch_info in enumerate(batch_infos):
                        vertices_count, triangles_count, _, _, _, bone_links_size, _, _ = batch_info
                        section_stats = MeshSectionInfluenceStats(
                            vertex_count=vertices_count,
                            triangle_count=triangles_count,
                            bone_links_size=bone_links_size,
                            skinned=bone_links_size >= vertices_count * 8,
                        )
                        inspection.total_vertices += vertices_count
                        inspection.total_triangles += triangles_count
                        if section_stats.skinned:
                            inspection.skinned_section_count += 1

                        if section_stats.skinned and layouts:
                            layout = layouts[batch_index]
                            bone_links_offset = int(layout["bone_links_offset"])
                            for vertex_index in range(vertices_count):
                                base_offset = bone_links_offset + vertex_index * 8
                                if not is_valid_slice(data_bytes, base_offset, 8):
                                    continue
                                weights = data_bytes[base_offset:base_offset + 4]
                                bones = data_bytes[base_offset + 4:base_offset + 8]
                                for influence_index in range(4):
                                    raw_weight = weights[influence_index]
                                    if raw_weight == 0:
                                        continue
                                    section_stats.weighted_influences += 1
                                    raw_bone = bones[influence_index]
                                    if raw_bone == 255:
                                        section_stats.explicit_invalid_influences += 1
                                    else:
                                        section_stats.bone_reference_counts[raw_bone] += 1

                        inspection.section_stats.append(section_stats)

                material_count = reader.read_u32()
                reader.read_bytes(material_count * 84)
                extra_count = reader.read_u32()
                reader.read_bytes(extra_count * 28)
            else:
                reader.seek(min(section_start + section_size, len(data)))

            expected_end = section_start + section_size
            if section_size > 0 and reader.tell() < expected_end:
                reader.seek(min(expected_end, len(data)))

        for section_stats in inspection.section_stats:
            inspection.total_weighted_influences += section_stats.weighted_influences
            inspection.total_invalid_weighted_influences += section_stats.explicit_invalid_influences
            valid_bones = {bone for bone in section_stats.bone_reference_counts if bone < inspection.bone_count}
            invalid_range = sum(
                count for bone, count in section_stats.bone_reference_counts.items() if bone >= inspection.bone_count
            )
            inspection.total_invalid_weighted_influences += invalid_range
            inspection.total_palette_bones += len(valid_bones)
    except Exception as exc:
        inspection.parse_error = str(exc)

    return inspection


def inspect_animation(logical_file: str, motions_entries: list[dict[str, str]]) -> AnimationInspection:
    inspection = AnimationInspection(logical_file=logical_file)
    try:
        animation_text = base.read_member_from_archive(base.ROOT / "Red Faction" / "motions.vpp", motions_entries, logical_file)
    except Exception as exc:
        inspection.parse_error = str(exc)
        return inspection

    data = animation_text.encode("latin1", "ignore")
    reader = BinaryReader(data)
    try:
        header = reader.read_struct(RFA_HEADER)
        signature = header[0]
        version = header[1]
        bones_count = header[6]
        if signature != RFA_SIGNATURE:
            inspection.parse_error = "unsupported_animation_signature"
            return inspection
        if version not in {RFA_VERSION_7, RFA_VERSION_8}:
            inspection.parse_error = f"unsupported_animation_version={version}"
            return inspection

        reader.read_u32()
        reader.read_u32()
        bone_offsets = [reader.read_u32() for _ in range(bones_count)]
        inspection.bone_tracks = bones_count

        for bone_offset in bone_offsets:
            if bone_offset > len(data):
                inspection.parse_error = "bone_offset_out_of_range"
                return inspection
            current_offset = reader.tell()
            reader.seek(bone_offset)
            blend_weight = reader.read_struct(struct.Struct("<f"))[0]
            if abs(blend_weight) <= 1e-6:
                inspection.zero_blend_weight_tracks += 1
            else:
                inspection.nonzero_blend_weight_tracks += 1
            reader.seek(current_offset)
    except Exception as exc:
        inspection.parse_error = str(exc)

    return inspection


def dominant_value(values: list[int]) -> int:
    if not values:
        return 0
    return Counter(values).most_common(1)[0][0]


def classify_entity(mesh: MeshInspection | None, dominant_track_count: int, mesh_in_archive: bool) -> str:
    if not mesh_in_archive or not mesh:
        return "missing_mesh_reference"
    if mesh.bone_count == 0 and mesh.skinned_section_count == 0:
        return "rigid_or_segmented_mesh"
    if mesh.bone_count > 0 and mesh.skinned_section_count == 0:
        if dominant_track_count == mesh.bone_count:
            return "bone_driven_non_skinned_match"
        return "bones_without_vertex_skinning"
    if mesh.bone_count > 0 and mesh.skinned_section_count > 0:
        if dominant_track_count == mesh.bone_count:
            return f"specialized_skeletal_family_{mesh.bone_count}"
        return "skinned_mesh_track_mismatch"
    return "unclassified"


def find_mesh_alternatives(mesh_file: str, mesh_logical_names: set[str]) -> list[str]:
    if not mesh_file:
        return []
    stem = Path(mesh_file).stem.lower()
    exact_prefix = [name for name in mesh_logical_names if Path(name).stem.lower() == stem]
    if exact_prefix:
        return sorted(exact_prefix)[:6]
    partial = [name for name in mesh_logical_names if stem in Path(name).stem.lower()]
    return sorted(partial)[:6]


def split_notes(value: str) -> list[str]:
    return [piece.strip() for piece in value.split(",") if piece.strip()]


def join_notes(notes: list[str]) -> str:
    ordered: list[str] = []
    seen: set[str] = set()
    for note in notes:
        if not note or note in seen:
            continue
        seen.add(note)
        ordered.append(note)
    return ", ".join(ordered)


def extract_specialized_family(classification: str) -> str:
    prefix = "specialized_skeletal_family_"
    if classification.startswith(prefix):
        return classification[len(prefix):]
    return ""


def sort_bone_family_key(value: str) -> tuple[int, int | str]:
    if not value or value == "unknown":
        return (1, "unknown")
    return (0, int(value))


def build_entity_coverage_markdown(
    entity_rows: list[dict[str, str]],
    deep_rows: list[dict[str, str]],
    motions_entries: list[dict[str, str]],
    mesh_entries: list[dict[str, str]],
) -> str:
    browser_referenced_count = sum(row["browser_reference_role"] != "unused" for row in entity_rows)
    mesh_in_archive_count = sum(row["mesh_in_archive"] == "true" for row in entity_rows)
    mesh_summary_count = sum(row["mesh_summary_available"] == "true" for row in entity_rows)
    weapon_profile_count = sum(int(row["weapon_profile_count"]) > 0 for row in entity_rows)
    motion_gap_count = sum(int(row["missing_motion_archive_count"]) > 0 for row in entity_rows)
    deep_resolved_count = sum(row["bone_family_source"] == "deep_mesh_animation_match" for row in entity_rows)
    mismatch_count = sum(row["classification"] == "missing_mesh_reference" for row in deep_rows)

    role_counter = Counter(row["browser_reference_role"] or "unused" for row in entity_rows)
    bone_counter = Counter(row["likely_bone_family"] or "unknown" for row in entity_rows)

    markdown_lines = [
        "# Entity Table Coverage",
        "",
        "Generated from `entity.tbl`, `pc_multi.tbl`, `motions.vpp`, `meshes.vpp`, the extracted summary subset under `reversed/vpp/assets`, and the raw V3D/RFA deep dive for previously unresolved rows.",
        "",
        "## Coverage",
        "",
        f"- Entity definitions: {len(entity_rows)}",
        f"- Browser-referenced entity definitions: {browser_referenced_count}",
        f"- Unused-by-browser entity definitions: {len(entity_rows) - browser_referenced_count}",
        f"- Meshes present in `meshes.vpp`: {mesh_in_archive_count}",
        f"- Exact mesh summaries available: {mesh_summary_count}",
        f"- Deep-resolved specialized skeletal families: {deep_resolved_count}",
        f"- Remaining mesh-reference mismatches: {mismatch_count}",
        f"- Entities with weapon-specific profiles: {weapon_profile_count}",
        f"- Entities with motion archive gaps: {motion_gap_count}",
        f"- Motion archive `.rfa` files indexed: {sum(base.normalize_logical_name(entry['logical']).endswith('.rfa') for entry in motions_entries)}",
        f"- Mesh archive `.v3c` files indexed: {sum(base.normalize_logical_name(entry['logical']).endswith('.v3c') for entry in mesh_entries)}",
        "",
        "## Browser Reference Split",
        "",
        "| Role | Rows |",
        "| --- | ---: |",
    ]

    for role, count in sorted(role_counter.items()):
        markdown_lines.append(f"| `{role}` | {count} |")

    markdown_lines.extend(
        [
            "",
            "## Bone Family Split",
            "",
            "| Bone family | Rows |",
            "| --- | ---: |",
        ]
    )

    for bone_family, count in sorted(bone_counter.items(), key=lambda item: sort_bone_family_key(item[0])):
        markdown_lines.append(f"| `{bone_family}` | {count} |")

    markdown_lines.extend(
        [
            "",
            "## Matrix",
            "",
            "| Entity | Mesh | Bone | Generic S/A | Weapon overrides | Browser refs | Key clip prefixes | Notes |",
            "| --- | --- | ---: | ---: | --- | --- | --- | --- |",
        ]
    )

    for row in entity_rows:
        markdown_lines.append(
            "| "
            + " | ".join(
                [
                    f"`{row['entity_name']}`",
                    f"`{row['mesh_file']}`",
                    f"`{row['likely_bone_family'] or 'unknown'}`",
                    f"`{row['generic_state_count']} / {row['generic_action_count']}`",
                    f"{row['weapon_profile_count']} profiles, {row['weapon_state_override_count']} / {row['weapon_action_override_count']}",
                    f"type {row['browser_entity_type_count']} / family {row['browser_anim_family_count']}",
                    row["key_clip_prefixes"].replace("|", "/"),
                    row["notes"].replace("|", "/"),
                ]
            )
            + " |"
        )

    markdown_lines.extend(
        [
            "",
            "## Notes",
            "",
            "- `Generic S/A` counts only the non-weapon-specific base state/action maps from `entity.tbl`.",
            "- `Weapon overrides` reports `profile_count, state_override_count / action_override_count` across `+Weapon Specific` blocks.",
            "- `best_profile_*` fields in the CSV approximate the strongest table-side candidate by evaluating the generic map and each weapon-specific map separately.",
            "- `browser_reference_role` distinguishes entities used as mesh/entity types, animation families, both, or not referenced by `pc_multi.tbl` at all.",
            "- `missing_motion_archive_*` highlights table references that do not currently resolve to a file in `motions.vpp`.",
            "- `deep_mesh_animation_match` means raw V3D mesh parsing and dominant RFA track counts agree on a specialized non-humanoid family size.",
            "- `mesh_reference_mismatch` indicates the table points at a mesh name that does not currently resolve to an archive entry and is tracked in the separate mismatch audit.",
        ]
    )

    return "\n".join(markdown_lines) + "\n"


def categorize_mesh_reference_mismatch(mesh_file: str, alternative_meshes: list[str]) -> str:
    if not mesh_file:
        return "empty_mesh_reference"

    mesh_stem = Path(mesh_file).stem.lower()
    same_stem = [name for name in alternative_meshes if Path(name).stem.lower() == mesh_stem]
    if same_stem:
        suffixes = {Path(name).suffix.lower() for name in same_stem}
        if ".v3m" in suffixes and ".vfx" in suffixes:
            return "same_stem_v3m_vfx_fallback"
        if ".v3m" in suffixes:
            return "same_stem_v3m_fallback"
        if ".vfx" in suffixes:
            return "same_stem_vfx_fallback"
        return "same_stem_alternate_asset"

    if alternative_meshes:
        return "different_stem_archive_alias"
    return "no_archive_candidate_found"


def build_mismatch_follow_up(
    mismatch_kind: str,
    mesh_file: str,
    alternative_meshes: list[str],
    missing_motion_archive_count: int,
) -> str:
    if mismatch_kind == "empty_mesh_reference":
        follow_up = "Treat as script-only or camera-only unless a level placement proves a renderable mesh is required."
    elif mismatch_kind == "same_stem_v3m_vfx_fallback":
        preferred_v3m = next((name for name in alternative_meshes if name.endswith(".v3m")), alternative_meshes[0])
        preferred_vfx = next((name for name in alternative_meshes if name.endswith(".vfx")), alternative_meshes[-1])
        follow_up = f"Prefer `{preferred_v3m}` as the likely render mesh fallback and keep `{preferred_vfx}` as an effect-side companion if needed."
    elif mismatch_kind == "same_stem_v3m_fallback":
        follow_up = f"Add a `.v3c` -> `.v3m` fallback for `{mesh_file}` and validate whether the entity is intended to use a rigid or segmented mesh."
    elif mismatch_kind == "same_stem_vfx_fallback":
        follow_up = f"Verify whether `{alternative_meshes[0]}` is the intended effect-side replacement or whether the mesh reference is simply stale."
    elif mismatch_kind == "different_stem_archive_alias":
        follow_up = f"Audit the alias mapping and test `{alternative_meshes[0]}` as the likely archive-side substitute."
    else:
        follow_up = "Search other tables, mission scripts, and level placements for an alias or a cut asset name."

    if missing_motion_archive_count > 0:
        follow_up += " Also reconcile the missing motion references on this entity."

    return follow_up


def write_mesh_reference_mismatch_audit(
    entity_rows: list[dict[str, str]],
    deep_rows: list[dict[str, str]],
) -> None:
    entity_by_name = {row["entity_name"]: row for row in entity_rows}
    mismatch_rows: list[dict[str, str]] = []

    for deep_row in deep_rows:
        if deep_row["classification"] != "missing_mesh_reference":
            continue

        entity_row = entity_by_name[deep_row["entity_name"]]
        alternative_meshes = [piece.strip() for piece in deep_row["alternative_mesh_candidates"].split(",") if piece.strip()]
        mismatch_kind = categorize_mesh_reference_mismatch(deep_row["mesh_file"], alternative_meshes)
        missing_motion_archive_count = int(entity_row["missing_motion_archive_count"] or "0")

        mismatch_rows.append(
            {
                "entity_name": deep_row["entity_name"],
                "mesh_file": deep_row["mesh_file"],
                "mismatch_kind": mismatch_kind,
                "alternative_mesh_candidates": ", ".join(alternative_meshes),
                "browser_reference_role": entity_row["browser_reference_role"],
                "unique_animation_ref_count": entity_row["unique_animation_ref_count"],
                "matched_motion_archive_count": entity_row["matched_motion_archive_count"],
                "missing_motion_archive_count": entity_row["missing_motion_archive_count"],
                "missing_motion_archive_files": entity_row["missing_motion_archive_files"],
                "animation_file_count": deep_row["animation_file_count"],
                "animation_dominant_track_count": deep_row["animation_dominant_track_count"],
                "key_clip_prefixes": entity_row["key_clip_prefixes"],
                "notes": entity_row["notes"],
                "suggested_follow_up": build_mismatch_follow_up(
                    mismatch_kind,
                    deep_row["mesh_file"],
                    alternative_meshes,
                    missing_motion_archive_count,
                ),
            }
        )

    mismatch_rows.sort(key=lambda row: (row["mismatch_kind"], row["entity_name"]))

    fieldnames = [
        "entity_name",
        "mesh_file",
        "mismatch_kind",
        "alternative_mesh_candidates",
        "browser_reference_role",
        "unique_animation_ref_count",
        "matched_motion_archive_count",
        "missing_motion_archive_count",
        "missing_motion_archive_files",
        "animation_file_count",
        "animation_dominant_track_count",
        "key_clip_prefixes",
        "notes",
        "suggested_follow_up",
    ]

    with MISMATCH_AUDIT_CSV.open("w", encoding="utf-8", newline="") as csv_file:
        writer = csv.DictWriter(csv_file, fieldnames=fieldnames)
        writer.writeheader()
        for row in mismatch_rows:
            writer.writerow(row)

    mismatch_counter = Counter(row["mismatch_kind"] for row in mismatch_rows)
    rows_with_motion_gaps = sum(int(row["missing_motion_archive_count"] or "0") > 0 for row in mismatch_rows)

    markdown_lines = [
        "# Mesh Reference Mismatch Audit",
        "",
        "Generated by cross-referencing the deep-dive V3D/RFA inspection with the main entity coverage table for every row whose mesh reference still does not resolve inside `meshes.vpp`.",
        "",
        "## Summary",
        "",
        f"- Mismatch rows: {len(mismatch_rows)}",
        f"- Rows that also have motion archive gaps: {rows_with_motion_gaps}",
        "",
        "## Kind Split",
        "",
        "| Mismatch kind | Rows |",
        "| --- | ---: |",
    ]

    for mismatch_kind, count in sorted(mismatch_counter.items()):
        markdown_lines.append(f"| `{mismatch_kind}` | {count} |")

    markdown_lines.extend(
        [
            "",
            "## Matrix",
            "",
            "| Entity | Mesh ref | Kind | Alt meshes | Motion refs | Notes | Suggested follow-up |",
            "| --- | --- | --- | --- | ---: | --- | --- |",
        ]
    )

    for row in mismatch_rows:
        markdown_lines.append(
            "| "
            + " | ".join(
                [
                    f"`{row['entity_name']}`",
                    f"`{row['mesh_file']}`",
                    f"`{row['mismatch_kind']}`",
                    row["alternative_mesh_candidates"].replace("|", "/"),
                    f"`{row['matched_motion_archive_count']} / {row['unique_animation_ref_count']}`",
                    row["notes"].replace("|", "/"),
                    row["suggested_follow_up"].replace("|", "/"),
                ]
            )
            + " |"
        )

    markdown_lines.extend(
        [
            "",
            "## Notes",
            "",
            "- `same_stem_v3m_fallback` means the table references a `.v3c` name, but the archive only exposes the same stem as `.v3m`.",
            "- `same_stem_v3m_vfx_fallback` means the archive exposes both rigid mesh and effect-side variants for the same stem.",
            "- `no_archive_candidate_found` is the highest-risk bucket because neither a same-stem nor a partial-stem replacement was found in `meshes.vpp`.",
        ]
    )

    MISMATCH_AUDIT_MD.write_text("\n".join(markdown_lines) + "\n", encoding="utf-8")


def main() -> None:
    REPORT_ROOT.mkdir(parents=True, exist_ok=True)

    _, table_entries = base.parse_manifest(base.TABLES_MANIFEST_PATH)
    _, mesh_entries = base.parse_manifest(base.MESHES_MANIFEST_PATH)
    _, motions_entries = base.parse_manifest(base.MOTIONS_MANIFEST_PATH)

    entity_table_text = base.read_member_from_archive(base.TABLES_ARCHIVE_PATH, table_entries, base.ENTITY_LOGICAL_NAME)
    entity_definitions = base.parse_entity_definitions(entity_table_text)

    entity_rows = list(csv.DictReader(ENTITY_COVERAGE_CSV.open(encoding="utf-8")))
    unknown_rows = [row for row in entity_rows if not row["likely_bone_family"]]

    mesh_logical_names = {base.normalize_logical_name(entry["logical"]) for entry in mesh_entries}
    motion_logical_names = {base.normalize_logical_name(entry["logical"]) for entry in motions_entries}

    mesh_cache: dict[str, MeshInspection] = {}
    animation_cache: dict[str, AnimationInspection] = {}
    deep_rows: list[dict[str, str]] = []

    for row in unknown_rows:
        entity_name = row["entity_name"]
        definition = entity_definitions.get(entity_name)
        if not definition:
            continue

        mesh_file = row["mesh_file"]
        normalized_mesh = base.normalize_logical_name(mesh_file) if mesh_file else ""
        mesh_in_archive = bool(normalized_mesh) and normalized_mesh in mesh_logical_names
        mesh_inspection = None
        if mesh_in_archive:
            mesh_inspection = mesh_cache.setdefault(normalized_mesh, inspect_v3d_mesh(mesh_file, mesh_entries))

        animation_files = [
            logical_name for logical_name in definition.all_animation_files if logical_name.lower() in motion_logical_names
        ]
        animation_inspections: list[AnimationInspection] = []
        for logical_name in animation_files:
            normalized_name = logical_name.lower()
            animation_inspections.append(
                animation_cache.setdefault(normalized_name, inspect_animation(logical_name, motions_entries))
            )

        parsed_animation_track_counts = [anim.bone_tracks for anim in animation_inspections if not anim.parse_error and anim.bone_tracks > 0]
        dominant_track_count = dominant_value(parsed_animation_track_counts)
        unique_track_counts = sorted(set(parsed_animation_track_counts))
        sample_animation_counts = ", ".join(
            f"{Path(anim.logical_file).stem}:{anim.bone_tracks}"
            for anim in animation_inspections[:8]
            if anim.bone_tracks > 0
        )

        classification = classify_entity(mesh_inspection, dominant_track_count, mesh_in_archive)
        alternative_meshes = find_mesh_alternatives(mesh_file, mesh_logical_names) if not mesh_in_archive else []

        deep_rows.append(
            {
                "entity_name": entity_name,
                "mesh_file": mesh_file,
                "mesh_in_archive": "true" if mesh_in_archive else "false",
                "mesh_signature": mesh_inspection.signature_name if mesh_inspection else "",
                "mesh_animated_source": "true" if mesh_inspection and mesh_inspection.animated_source else "false",
                "mesh_bone_count": str(mesh_inspection.bone_count if mesh_inspection else 0),
                "mesh_collision_spheres": str(mesh_inspection.collision_sphere_count if mesh_inspection else 0),
                "mesh_dumb_sections": str(mesh_inspection.dumb_section_count if mesh_inspection else 0),
                "mesh_submeshes": str(mesh_inspection.submesh_count if mesh_inspection else 0),
                "mesh_lods": str(mesh_inspection.lod_count if mesh_inspection else 0),
                "mesh_sections": str(mesh_inspection.section_count if mesh_inspection else 0),
                "mesh_prop_points": str(mesh_inspection.prop_point_count if mesh_inspection else 0),
                "mesh_skinned_sections": str(mesh_inspection.skinned_section_count if mesh_inspection else 0),
                "mesh_total_vertices": str(mesh_inspection.total_vertices if mesh_inspection else 0),
                "mesh_total_triangles": str(mesh_inspection.total_triangles if mesh_inspection else 0),
                "mesh_total_palette_bones": str(mesh_inspection.total_palette_bones if mesh_inspection else 0),
                "mesh_total_weighted_influences": str(mesh_inspection.total_weighted_influences if mesh_inspection else 0),
                "mesh_total_invalid_weighted_influences": str(mesh_inspection.total_invalid_weighted_influences if mesh_inspection else 0),
                "mesh_first_bones": ", ".join((mesh_inspection.bone_names[:8] if mesh_inspection else [])),
                "mesh_first_submeshes": ", ".join((mesh_inspection.submesh_names[:6] if mesh_inspection else [])),
                "animation_file_count": str(len(animation_files)),
                "animation_dominant_track_count": str(dominant_track_count),
                "animation_unique_track_counts": ", ".join(str(value) for value in unique_track_counts),
                "animation_zero_only_clip_count": str(sum(
                    1 for anim in animation_inspections if anim.zero_blend_weight_tracks > 0 and anim.nonzero_blend_weight_tracks == 0
                )),
                "animation_mixed_blend_clip_count": str(sum(
                    1 for anim in animation_inspections if anim.zero_blend_weight_tracks > 0 and anim.nonzero_blend_weight_tracks > 0
                )),
                "animation_sample_track_counts": sample_animation_counts,
                "alternative_mesh_candidates": ", ".join(alternative_meshes),
                "classification": classification,
                "mesh_parse_error": mesh_inspection.parse_error if mesh_inspection else "",
            }
        )

    deep_rows.sort(key=lambda row: (row["classification"], row["entity_name"]))

    deep_rows_by_entity = {row["entity_name"]: row for row in deep_rows}
    for row in entity_rows:
        deep_row = deep_rows_by_entity.get(row["entity_name"])
        if not deep_row:
            continue

        if deep_row["mesh_in_archive"] == "true" and deep_row["mesh_bone_count"]:
            row["mesh_bone_count"] = deep_row["mesh_bone_count"]

        notes = split_notes(row["notes"])
        specialized_family = extract_specialized_family(deep_row["classification"])
        if specialized_family:
            row["likely_bone_family"] = specialized_family
            row["bone_family_source"] = "deep_mesh_animation_match"
            notes.append("deep_mesh_animation_match")
        elif deep_row["classification"] == "missing_mesh_reference":
            notes.append("mesh_reference_mismatch")

        row["notes"] = join_notes(notes)

    with UNKNOWN_REPORT_CSV.open("w", encoding="utf-8", newline="") as csv_file:
        writer = csv.DictWriter(
            csv_file,
            fieldnames=[
                "entity_name",
                "mesh_file",
                "mesh_in_archive",
                "mesh_signature",
                "mesh_animated_source",
                "mesh_bone_count",
                "mesh_collision_spheres",
                "mesh_dumb_sections",
                "mesh_submeshes",
                "mesh_lods",
                "mesh_sections",
                "mesh_prop_points",
                "mesh_skinned_sections",
                "mesh_total_vertices",
                "mesh_total_triangles",
                "mesh_total_palette_bones",
                "mesh_total_weighted_influences",
                "mesh_total_invalid_weighted_influences",
                "mesh_first_bones",
                "mesh_first_submeshes",
                "animation_file_count",
                "animation_dominant_track_count",
                "animation_unique_track_counts",
                "animation_zero_only_clip_count",
                "animation_mixed_blend_clip_count",
                "animation_sample_track_counts",
                "alternative_mesh_candidates",
                "classification",
                "mesh_parse_error",
            ],
        )
        writer.writeheader()
        for row in deep_rows:
            writer.writerow(row)

    classification_counter = Counter(row["classification"] for row in deep_rows)
    archived_mesh_count = sum(row["mesh_in_archive"] == "true" for row in deep_rows)
    skinned_archived_count = sum(
        row["mesh_in_archive"] == "true" and int(row["mesh_skinned_sections"]) > 0 for row in deep_rows
    )

    markdown_lines = [
        "# Unknown Bone Rows Deep Dive",
        "",
        "Generated from `entity.tbl`, `meshes.vpp`, and `motions.vpp` by parsing raw V3C/V3M and RFA bytes for the rows that still had no 25/27-family classification in the main entity report.",
        "",
        "## Coverage",
        "",
        f"- Previously unclassified rows: {len(deep_rows)}",
        f"- Archived meshes available for direct inspection: {archived_mesh_count}",
        f"- Archived meshes with at least one skinned section: {skinned_archived_count}",
        "",
        "## Classification Split",
        "",
        "| Classification | Rows |",
        "| --- | ---: |",
    ]

    for classification, count in sorted(classification_counter.items()):
        markdown_lines.append(f"| `{classification}` | {count} |")

    markdown_lines.extend(
        [
            "",
            "## Matrix",
            "",
            "| Entity | Mesh | Mesh bones | Skinned sections | Dominant anim tracks | Classification | Notes |",
            "| --- | --- | ---: | ---: | ---: | --- | --- |",
        ]
    )

    for row in deep_rows:
        notes: list[str] = []
        if row["mesh_first_bones"]:
            notes.append(f"bones: {row['mesh_first_bones']}")
        if row["mesh_first_submeshes"]:
            notes.append(f"submeshes: {row['mesh_first_submeshes']}")
        if row["alternative_mesh_candidates"]:
            notes.append(f"alt meshes: {row['alternative_mesh_candidates']}")
        if row["animation_sample_track_counts"]:
            notes.append(f"anim tracks: {row['animation_sample_track_counts']}")
        if row["mesh_parse_error"]:
            notes.append(f"mesh parse: {row['mesh_parse_error']}")

        markdown_lines.append(
            "| "
            + " | ".join(
                [
                    f"`{row['entity_name']}`",
                    f"`{row['mesh_file']}`",
                    f"`{row['mesh_bone_count'] or '0'}`",
                    f"`{row['mesh_skinned_sections'] or '0'}`",
                    f"`{row['animation_dominant_track_count'] or '0'}`",
                    f"`{row['classification']}`",
                    " ; ".join(notes).replace("|", "/"),
                ]
            )
            + " |"
        )

    markdown_lines.extend(
        [
            "",
            "## Notes",
            "",
            "- `mesh_skinned_sections` comes from the same V3D heuristic as the importer: a batch is treated as skinned when `BoneLinksSize >= vertex_count * 8`.",
            "- `mesh_total_palette_bones`, `mesh_total_weighted_influences`, and `mesh_total_invalid_weighted_influences` are reconstructed directly from the per-vertex bone-link bytes.",
            "- `animation_dominant_track_count` is the most common `BonesCount` across the entity's referenced RFA files that exist in `motions.vpp`.",
            "- `specialized_skeletal_family_N` means the parsed mesh bone count and dominant animation track count agree on a non-humanoid family size `N`.",
        ]
    )

    UNKNOWN_REPORT_MD.write_text("\n".join(markdown_lines) + "\n", encoding="utf-8")

    if entity_rows:
        fieldnames = list(entity_rows[0].keys())
        with ENTITY_COVERAGE_CSV.open("w", encoding="utf-8", newline="") as csv_file:
            writer = csv.DictWriter(csv_file, fieldnames=fieldnames)
            writer.writeheader()
            for row in entity_rows:
                writer.writerow(row)

        ENTITY_COVERAGE_MD.write_text(
            build_entity_coverage_markdown(entity_rows, deep_rows, motions_entries, mesh_entries),
            encoding="utf-8",
        )

    write_mesh_reference_mismatch_audit(entity_rows, deep_rows)

    print(f"Wrote {ENTITY_COVERAGE_CSV}")
    print(f"Wrote {ENTITY_COVERAGE_MD}")
    print(f"Wrote {UNKNOWN_REPORT_CSV}")
    print(f"Wrote {UNKNOWN_REPORT_MD}")
    print(f"Wrote {MISMATCH_AUDIT_CSV}")
    print(f"Wrote {MISMATCH_AUDIT_MD}")


if __name__ == "__main__":
    main()
