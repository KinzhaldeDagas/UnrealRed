#!/usr/bin/env python3

from __future__ import annotations

import csv
import re
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
REVERSED_ROOT = ROOT / "reversed"
REPORT_ROOT = REVERSED_ROOT / "reports"
VPP_ROOT = REVERSED_ROOT / "vpp"
ASSET_SUMMARY_ROOT = VPP_ROOT / "assets"

TABLES_ARCHIVE_PATH = ROOT / "Red Faction" / "tables.vpp"
TABLES_MANIFEST_PATH = VPP_ROOT / "archives" / "Red_Faction_tables.vpp" / "manifest.txt"
MOTIONS_MANIFEST_PATH = VPP_ROOT / "archives" / "Red_Faction_motions.vpp" / "manifest.txt"
MESHES_MANIFEST_PATH = VPP_ROOT / "archives" / "Red_Faction_meshes.vpp" / "manifest.txt"
INDEX_SUMMARY_PATH = VPP_ROOT / "index_summary.txt"

PC_MULTI_LOGICAL_NAME = "pc_multi.tbl"
ENTITY_LOGICAL_NAME = "entity.tbl"

TAIL_PREFIX_TOKENS = {
    "alarm",
    "astand",
    "attack",
    "back",
    "backward",
    "backwards",
    "blast",
    "button",
    "carried",
    "carry",
    "chest",
    "corpse",
    "crouch",
    "death",
    "driver",
    "drop",
    "fire",
    "fireauto",
    "firepump",
    "firing",
    "flee",
    "flail",
    "flinch",
    "fore",
    "forward",
    "forwards",
    "freefall",
    "generic",
    "gesture",
    "gunner",
    "head",
    "idle",
    "idle01",
    "idle02",
    "idle03",
    "idle1",
    "idle2",
    "idle3",
    "jump",
    "land",
    "left",
    "leg",
    "long",
    "off",
    "on",
    "reload",
    "right",
    "roll",
    "run",
    "short",
    "sidestep",
    "stand",
    "swing",
    "talk",
    "taser",
    "torso",
    "turret",
    "walk",
    "rr",
    "rl",
    "rs",
    "sg",
    "sr",
    "ft",
}


@dataclass
class EntityDefinition:
    name: str
    mesh_file: str = ""
    states: dict[str, str] = field(default_factory=dict)
    actions: dict[str, str] = field(default_factory=dict)
    weapon_states: dict[str, dict[str, str]] = field(default_factory=dict)
    weapon_actions: dict[str, dict[str, str]] = field(default_factory=dict)

    @property
    def generic_animation_files(self) -> list[str]:
        return list(self.states.values()) + list(self.actions.values())

    @property
    def weapon_profile_names(self) -> list[str]:
        ordered: list[str] = []
        seen: set[str] = set()
        for weapon_name in list(self.weapon_states) + list(self.weapon_actions):
            if weapon_name in seen:
                continue
            seen.add(weapon_name)
            ordered.append(weapon_name)
        return ordered

    @property
    def weapon_animation_files(self) -> list[str]:
        files: list[str] = []
        for weapon_name in self.weapon_profile_names:
            files.extend(self.weapon_states.get(weapon_name, {}).values())
            files.extend(self.weapon_actions.get(weapon_name, {}).values())
        return unique_preserve_order(files)

    @property
    def all_animation_files(self) -> list[str]:
        return unique_preserve_order(self.generic_animation_files + self.weapon_animation_files)


@dataclass
class BrowserCharacter:
    name: str
    screen_name: str
    entity_type: str
    anim_family: str


def normalize_key(value: str) -> str:
    return value.strip().lower()


def normalize_logical_name(value: str) -> str:
    return Path(value.strip().replace("\\", "/")).name.lower()


def to_mesh_logical_name(value: str) -> str:
    logical_name = normalize_logical_name(value)
    return f"{Path(logical_name).stem}.v3c"


def to_animation_logical_name(value: str) -> str:
    logical_name = normalize_logical_name(value)
    return f"{Path(logical_name).stem}.rfa"


def parse_manifest(manifest_path: Path) -> tuple[dict[str, str], list[dict[str, str]]]:
    metadata: dict[str, str] = {}
    entries: list[dict[str, str]] = []
    section = ""

    for raw_line in manifest_path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            section = line
            continue

        if section == "[entries]" and line.startswith("index="):
            parts: dict[str, str] = {}
            for piece in line.split():
                if "=" not in piece:
                    continue
                key, value = piece.split("=", 1)
                parts[key] = value
            entries.append(parts)
            continue

        if not section and "=" in line:
            key, value = line.split("=", 1)
            metadata[key] = value

    return metadata, entries


def read_member_from_archive(
    archive_path: Path,
    manifest_entries: list[dict[str, str]],
    logical_name: str,
) -> str:
    normalized_name = normalize_logical_name(logical_name)
    for entry in manifest_entries:
        if normalize_logical_name(entry["logical"]) != normalized_name:
            continue

        offset = int(entry["offset"])
        size = int(entry["size"])
        with archive_path.open("rb") as archive_file:
            archive_file.seek(offset)
            return archive_file.read(size).decode("latin1", "ignore")

    raise KeyError(f"Archive member not found: {logical_name}")


def iter_table_blocks(table_text: str) -> list[str]:
    block_starts = [match.start() for match in re.finditer(r'(?m)^\s*\$Name:\s*"[^"]+"', table_text)]
    if not block_starts:
        return []

    blocks: list[str] = []
    for index, block_start in enumerate(block_starts):
        block_end = block_starts[index + 1] if index + 1 < len(block_starts) else len(table_text)
        blocks.append(table_text[block_start:block_end])

    return blocks


def parse_entity_definitions(table_text: str) -> dict[str, EntityDefinition]:
    definitions: dict[str, EntityDefinition] = {}
    blocks = iter_table_blocks(table_text)

    for block in blocks:
        name_match = re.search(r'(?m)^\s*\$Name:\s*"([^"]+)"', block)
        if not name_match:
            continue

        name = normalize_key(name_match.group(1))
        mesh_match = re.search(r'(?m)^\s*\$V3D Filename:\s*"([^"]+)"', block)
        definition = EntityDefinition(
            name=name,
            mesh_file=to_mesh_logical_name(mesh_match.group(1)) if mesh_match else "",
        )

        current_weapon_name = ""
        for raw_line in block.splitlines():
            line = raw_line.strip()
            if not line or line.startswith("//"):
                continue

            weapon_match = re.match(r'^\+Weapon Specific:\s*"([^"]+)"', line)
            if weapon_match:
                current_weapon_name = normalize_key(weapon_match.group(1))
                continue

            state_match = re.match(r'^\+State:\s*"([^"]+)"\s*"([^"]+)"', line)
            if state_match:
                state_name = normalize_key(state_match.group(1))
                logical_file = to_animation_logical_name(state_match.group(2))
                if current_weapon_name:
                    definition.weapon_states.setdefault(current_weapon_name, {})[state_name] = logical_file
                else:
                    definition.states[state_name] = logical_file
                continue

            action_match = re.match(r'^\+Action:\s*"([^"]+)"\s*"([^"]+)"', line)
            if action_match:
                action_name = normalize_key(action_match.group(1))
                logical_file = to_animation_logical_name(action_match.group(2))
                if current_weapon_name:
                    definition.weapon_actions.setdefault(current_weapon_name, {})[action_name] = logical_file
                else:
                    definition.actions[action_name] = logical_file

        definitions[name] = definition

    return definitions


def parse_browser_characters(table_text: str) -> list[BrowserCharacter]:
    characters: list[BrowserCharacter] = []
    blocks = iter_table_blocks(table_text)

    for block in blocks:
        name_match = re.search(r'(?m)^\s*\$Name:\s*"([^"]+)"', block)
        entity_type_match = re.search(r'(?m)^\s*\$EntityType:\s*"([^"]+)"', block)
        anim_family_match = re.search(r'(?m)^\s*\$EntityAnimType:\s*"([^"]+)"', block)
        if not name_match or not entity_type_match or not anim_family_match:
            continue

        screen_name_match = re.search(r'(?m)^\s*En:\s*"([^"]+)"', block)
        characters.append(
            BrowserCharacter(
                name=name_match.group(1),
                screen_name=screen_name_match.group(1) if screen_name_match else name_match.group(1),
                entity_type=normalize_key(entity_type_match.group(1)),
                anim_family=normalize_key(anim_family_match.group(1)),
            )
        )

    return characters


def parse_summary_map(extension: str) -> dict[str, dict[str, str]]:
    summary_map: dict[str, dict[str, str]] = {}
    for summary_path in ASSET_SUMMARY_ROOT.glob(f"*.{extension}/summary.txt"):
        values: dict[str, str] = {}
        for raw_line in summary_path.read_text(encoding="utf-8", errors="ignore").splitlines():
            if raw_line.startswith("[") or "=" not in raw_line:
                continue
            key, value = raw_line.split("=", 1)
            values[key.strip()] = value.strip()

        summary_map[summary_path.parent.name.lower()] = values

    return summary_map


def parse_index_summary(index_summary_path: Path) -> dict[str, str]:
    values: dict[str, str] = {}
    for raw_line in index_summary_path.read_text(encoding="utf-8").splitlines():
        if raw_line.startswith("[") or "=" not in raw_line:
            continue
        key, value = raw_line.split("=", 1)
        values[key.strip()] = value.strip()
    return values


def unique_preserve_order(values: list[str]) -> list[str]:
    ordered: list[str] = []
    seen: set[str] = set()
    for value in values:
        if not value or value in seen:
            continue
        seen.add(value)
        ordered.append(value)
    return ordered


def score_animation_maps(states: dict[str, str], actions: dict[str, str]) -> int:
    state_keys = set(states)
    action_keys = set(actions)

    score = len(state_keys) * 4 + len(action_keys)
    if "stand" in state_keys or "idle_1" in action_keys:
        score += 50
    if "walk" in state_keys or "attack_walk" in state_keys:
        score += 30
    if "run" in state_keys or "attack_run" in state_keys:
        score += 30
    if "attack_stand" in state_keys:
        score += 15
    if "land" in action_keys:
        score += 8
    if "fire_stand" in action_keys:
        score += 8

    return score


def merged_entity_animation_maps(definition: EntityDefinition, weapon_name: str = "") -> tuple[dict[str, str], dict[str, str]]:
    states = dict(definition.states)
    actions = dict(definition.actions)

    if weapon_name:
        states.update(definition.weapon_states.get(weapon_name, {}))
        actions.update(definition.weapon_actions.get(weapon_name, {}))

    return states, actions


def entity_profile_summary(definition: EntityDefinition, weapon_name: str = "") -> dict[str, str | int]:
    states, actions = merged_entity_animation_maps(definition, weapon_name)
    animation_files = unique_preserve_order(list(states.values()) + list(actions.values()))
    return {
        "profile_name": weapon_name or "generic",
        "state_count": len(states),
        "action_count": len(actions),
        "score": score_animation_maps(states, actions),
        "animation_files": animation_files,
    }


def best_entity_profile(definition: EntityDefinition | None) -> dict[str, str | int]:
    if not definition:
        return {
            "profile_name": "",
            "state_count": 0,
            "action_count": 0,
            "score": -1,
            "animation_files": [],
        }

    best_profile = entity_profile_summary(definition)
    for weapon_name in definition.weapon_profile_names:
        candidate = entity_profile_summary(definition, weapon_name)
        if int(candidate["score"]) > int(best_profile["score"]):
            best_profile = candidate

    return best_profile


def total_weapon_override_count(weapon_map: dict[str, dict[str, str]]) -> int:
    return sum(len(animation_map) for animation_map in weapon_map.values())


def trimmed_clip_prefix(logical_name: str) -> str:
    stem = Path(logical_name).stem.lower()
    tokens = stem.split("_")

    while len(tokens) > 1 and tokens[-1] in TAIL_PREFIX_TOKENS:
        tokens.pop()

    return "_".join(tokens)


def key_clip_prefixes(logical_names: list[str], limit: int = 6) -> list[str]:
    counts: Counter[str] = Counter()
    for logical_name in logical_names:
        if not logical_name:
            continue
        counts[trimmed_clip_prefix(logical_name)] += 1

    return [prefix for prefix, _ in counts.most_common(limit)]


def inferred_bone_family(
    logical_names: list[str],
    animation_summaries: dict[str, dict[str, str]],
) -> str:
    counts: Counter[int] = Counter()
    for logical_name in logical_names:
        summary = animation_summaries.get(logical_name.lower())
        if not summary:
            continue
        bone_tracks = summary.get("bone_tracks")
        if bone_tracks and bone_tracks.isdigit():
            counts[int(bone_tracks)] += 1

    if not counts:
        return ""

    return str(counts.most_common(1)[0][0])


def join_prefixes(*prefix_groups: list[str]) -> str:
    ordered: list[str] = []
    seen: set[str] = set()
    for group in prefix_groups:
        for prefix in group:
            if prefix in seen:
                continue
            seen.add(prefix)
            ordered.append(prefix)
    return ", ".join(ordered)


def csv_cell(text: str) -> str:
    return text if text else ""


def main() -> None:
    REPORT_ROOT.mkdir(parents=True, exist_ok=True)

    _, table_entries = parse_manifest(TABLES_MANIFEST_PATH)
    _, motions_entries = parse_manifest(MOTIONS_MANIFEST_PATH)
    _, mesh_entries = parse_manifest(MESHES_MANIFEST_PATH)

    motions_logical_names = {normalize_logical_name(entry["logical"]) for entry in motions_entries}
    mesh_logical_names = {normalize_logical_name(entry["logical"]) for entry in mesh_entries}

    entity_table_text = read_member_from_archive(TABLES_ARCHIVE_PATH, table_entries, ENTITY_LOGICAL_NAME)
    pc_multi_table_text = read_member_from_archive(TABLES_ARCHIVE_PATH, table_entries, PC_MULTI_LOGICAL_NAME)

    entity_definitions = parse_entity_definitions(entity_table_text)
    browser_characters = parse_browser_characters(pc_multi_table_text)

    mesh_summaries = parse_summary_map("v3c")
    animation_summaries = parse_summary_map("rfa")
    index_summary = parse_index_summary(INDEX_SUMMARY_PATH)

    browser_entity_users: dict[str, list[str]] = {}
    browser_family_users: dict[str, list[str]] = {}
    for character in browser_characters:
        browser_entity_users.setdefault(character.entity_type, []).append(character.name)
        browser_family_users.setdefault(character.anim_family, []).append(character.name)

    rows: list[dict[str, str]] = []
    family_counter: Counter[str] = Counter()
    bone_counter: Counter[str] = Counter()
    shared_family_rows = 0

    for character in browser_characters:
        mesh_entity = entity_definitions.get(character.entity_type)
        anim_family_entity = entity_definitions.get(character.anim_family)
        mesh_profile = best_entity_profile(mesh_entity)
        family_profile = best_entity_profile(anim_family_entity)

        mesh_file = mesh_entity.mesh_file if mesh_entity else ""
        exact_mesh_bones = ""
        mesh_summary = mesh_summaries.get(mesh_file.lower())
        if mesh_summary:
            exact_mesh_bones = mesh_summary.get("bones", "")

        mesh_prefixes = key_clip_prefixes(mesh_entity.all_animation_files if mesh_entity else [])
        family_prefixes = key_clip_prefixes(anim_family_entity.all_animation_files if anim_family_entity else [])

        resolved_animation_files: list[str] = []
        if anim_family_entity:
            resolved_animation_files.extend(anim_family_entity.all_animation_files)
        if mesh_entity and mesh_entity.name != getattr(anim_family_entity, "name", ""):
            resolved_animation_files.extend(mesh_entity.all_animation_files)
        resolved_animation_files = unique_preserve_order(resolved_animation_files)

        resolved_prefixes = key_clip_prefixes(resolved_animation_files)

        likely_bone_family = exact_mesh_bones
        bone_source = "mesh_summary" if exact_mesh_bones else ""
        if not likely_bone_family:
            likely_bone_family = inferred_bone_family(resolved_animation_files, animation_summaries)
            if likely_bone_family:
                bone_source = "animation_summary_inference"

        mesh_score = int(mesh_profile["score"])
        family_score = int(family_profile["score"])
        if not anim_family_entity or character.entity_type == character.anim_family:
            likely_runtime_source = "same"
        elif mesh_score > family_score:
            likely_runtime_source = "mesh_entity"
        elif family_score > mesh_score:
            likely_runtime_source = "anim_family"
        else:
            likely_runtime_source = "tie"

        if likely_runtime_source == "mesh_entity":
            likely_runtime_prefixes = ", ".join(mesh_prefixes)
        elif likely_runtime_source == "anim_family":
            likely_runtime_prefixes = ", ".join(family_prefixes)
        elif likely_runtime_source == "same":
            likely_runtime_prefixes = ", ".join(resolved_prefixes)
        else:
            likely_runtime_prefixes = join_prefixes(family_prefixes, mesh_prefixes)

        matched_animation_summary_count = sum(
            1 for logical_name in resolved_animation_files if logical_name.lower() in animation_summaries
        )
        matched_motion_archive_count = sum(
            1 for logical_name in resolved_animation_files if logical_name.lower() in motions_logical_names
        )

        notes: list[str] = []
        if character.entity_type != character.anim_family:
            shared_family_rows += 1
            notes.append("shared_family")
        else:
            notes.append("direct_family")

        if mesh_file and mesh_file.lower() not in mesh_logical_names:
            notes.append("mesh_missing_from_archive")

        if matched_motion_archive_count < len(resolved_animation_files):
            notes.append("referenced_clip_gap")

        if likely_runtime_source in {"mesh_entity", "anim_family"}:
            notes.append(f"likely_runtime_source={likely_runtime_source}")

        rows.append(
            {
                "character_name": character.name,
                "screen_name": character.screen_name,
                "mesh_file": mesh_file,
                "entity_type": character.entity_type,
                "anim_family": character.anim_family,
                "mesh_bone_count": exact_mesh_bones,
                "likely_bone_family": likely_bone_family,
                "bone_family_source": bone_source,
                "mesh_entity_state_count": str(len(mesh_entity.states) if mesh_entity else 0),
                "mesh_entity_action_count": str(len(mesh_entity.actions) if mesh_entity else 0),
                "mesh_entity_weapon_profile_count": str(len(mesh_entity.weapon_profile_names) if mesh_entity else 0),
                "mesh_entity_weapon_state_override_count": str(total_weapon_override_count(mesh_entity.weapon_states) if mesh_entity else 0),
                "mesh_entity_weapon_action_override_count": str(total_weapon_override_count(mesh_entity.weapon_actions) if mesh_entity else 0),
                "mesh_entity_best_profile_name": str(mesh_profile["profile_name"]),
                "anim_family_state_count": str(len(anim_family_entity.states) if anim_family_entity else 0),
                "anim_family_action_count": str(len(anim_family_entity.actions) if anim_family_entity else 0),
                "anim_family_weapon_profile_count": str(len(anim_family_entity.weapon_profile_names) if anim_family_entity else 0),
                "anim_family_weapon_state_override_count": str(total_weapon_override_count(anim_family_entity.weapon_states) if anim_family_entity else 0),
                "anim_family_weapon_action_override_count": str(total_weapon_override_count(anim_family_entity.weapon_actions) if anim_family_entity else 0),
                "anim_family_best_profile_name": str(family_profile["profile_name"]),
                "mesh_entity_prefixes": ", ".join(mesh_prefixes),
                "anim_family_prefixes": ", ".join(family_prefixes),
                "resolved_clip_prefixes": ", ".join(resolved_prefixes),
                "likely_runtime_source": likely_runtime_source,
                "likely_runtime_prefixes": likely_runtime_prefixes,
                "resolved_clip_count": str(len(resolved_animation_files)),
                "matched_motion_archive_count": str(matched_motion_archive_count),
                "matched_animation_summary_count": str(matched_animation_summary_count),
                "notes": ", ".join(notes),
            }
        )

        family_counter[character.anim_family] += 1
        bone_counter[likely_bone_family or "unknown"] += 1

    csv_path = REPORT_ROOT / "character_animation_matrix.csv"
    with csv_path.open("w", encoding="utf-8", newline="") as csv_file:
        writer = csv.DictWriter(
            csv_file,
            fieldnames=[
                "character_name",
                "screen_name",
                "mesh_file",
                "entity_type",
                "anim_family",
                "mesh_bone_count",
                "likely_bone_family",
                "bone_family_source",
                "mesh_entity_state_count",
                "mesh_entity_action_count",
                "mesh_entity_weapon_profile_count",
                "mesh_entity_weapon_state_override_count",
                "mesh_entity_weapon_action_override_count",
                "mesh_entity_best_profile_name",
                "anim_family_state_count",
                "anim_family_action_count",
                "anim_family_weapon_profile_count",
                "anim_family_weapon_state_override_count",
                "anim_family_weapon_action_override_count",
                "anim_family_best_profile_name",
                "mesh_entity_prefixes",
                "anim_family_prefixes",
                "resolved_clip_prefixes",
                "likely_runtime_source",
                "likely_runtime_prefixes",
                "resolved_clip_count",
                "matched_motion_archive_count",
                "matched_animation_summary_count",
                "notes",
            ],
        )
        writer.writeheader()
        for row in rows:
            writer.writerow(row)

    motions_file_count = index_summary.get(".rfa", "0")
    mesh_file_count = index_summary.get(".v3c", "0")
    markdown_lines = [
        "# Character Animation Matrix",
        "",
        "Generated from `tables.vpp`, `motions.vpp`, `meshes.vpp`, and the extracted summary subset under `reversed/vpp/assets`.",
        "",
        "## Coverage",
        "",
        f"- Browser character rows: {len(rows)}",
        f"- Shared-family rows: {shared_family_rows}",
        f"- Motion archive `.rfa` files indexed: {motions_file_count}",
        f"- Mesh archive `.v3c` files indexed: {mesh_file_count}",
        f"- Extracted animation summaries available: {len(animation_summaries)}",
        f"- Extracted mesh summaries available: {len(mesh_summaries)}",
        "",
        "## Family Split",
        "",
        "| Anim family | Rows |",
        "| --- | ---: |",
    ]

    for family_name, count in sorted(family_counter.items()):
        markdown_lines.append(f"| `{family_name}` | {count} |")

    markdown_lines.extend(
        [
            "",
            "## Bone Family Split",
            "",
            "| Bone family | Rows |",
            "| --- | ---: |",
        ]
    )

    for bone_family, count in sorted(bone_counter.items()):
        markdown_lines.append(f"| `{bone_family}` | {count} |")

    markdown_lines.extend(
        [
            "",
            "## Matrix",
            "",
            "| Character | Mesh | Entity type | Anim family | Bone family | Likely runtime source | Key clip prefixes |",
            "| --- | --- | --- | --- | ---: | --- | --- |",
        ]
    )

    for row in rows:
        markdown_lines.append(
            "| "
            + " | ".join(
                [
                    f"`{csv_cell(row['character_name'])}`",
                    f"`{csv_cell(row['mesh_file'])}`",
                    f"`{csv_cell(row['entity_type'])}`",
                    f"`{csv_cell(row['anim_family'])}`",
                    f"`{csv_cell(row['likely_bone_family'] or 'unknown')}`",
                    f"`{csv_cell(row['likely_runtime_source'])}`",
                    row["likely_runtime_prefixes"].replace("|", "/"),
                ]
            )
            + " |"
        )

    markdown_lines.extend(
        [
            "",
            "## Notes",
            "",
            "- `mesh_entity_prefixes` in the CSV come from the mesh entity definition in `entity.tbl`, including weapon-specific overrides.",
            "- `anim_family_prefixes` in the CSV come from the `EntityAnimType` definition used by `pc_multi.tbl`, including weapon-specific overrides.",
            "- `resolved_clip_prefixes` in the CSV are the merged prefixes from both sources when they differ.",
            "- `likely_runtime_source` mirrors the current browser code path conceptually by comparing the best table-side profile for each entity, not by replaying the full runtime compatibility scoring.",
            "- `likely_bone_family` prefers exact mesh summaries when available and falls back to animation-track inference otherwise.",
        ]
    )

    markdown_path = REPORT_ROOT / "character_animation_matrix.md"
    markdown_path.write_text("\n".join(markdown_lines) + "\n", encoding="utf-8")

    entity_rows: list[dict[str, str]] = []
    entity_bone_counter: Counter[str] = Counter()
    browser_reference_counter: Counter[str] = Counter()
    mesh_archive_present_count = 0
    mesh_summary_present_count = 0
    weapon_profile_entity_count = 0
    motion_gap_entity_count = 0

    for entity_name in sorted(entity_definitions):
        definition = entity_definitions[entity_name]
        mesh_file = definition.mesh_file
        mesh_in_archive = bool(mesh_file) and mesh_file.lower() in mesh_logical_names
        if mesh_in_archive:
            mesh_archive_present_count += 1

        mesh_summary = mesh_summaries.get(mesh_file.lower()) if mesh_file else None
        mesh_summary_available = bool(mesh_summary)
        if mesh_summary_available:
            mesh_summary_present_count += 1

        exact_mesh_bones = mesh_summary.get("bones", "") if mesh_summary else ""
        likely_bone_family = exact_mesh_bones
        bone_source = "mesh_summary" if exact_mesh_bones else ""
        if not likely_bone_family:
            likely_bone_family = inferred_bone_family(definition.all_animation_files, animation_summaries)
            if likely_bone_family:
                bone_source = "animation_summary_inference"

        best_profile = best_entity_profile(definition)
        missing_motion_files = [
            logical_name for logical_name in definition.all_animation_files if logical_name.lower() not in motions_logical_names
        ]
        if missing_motion_files:
            motion_gap_entity_count += 1

        if definition.weapon_profile_names:
            weapon_profile_entity_count += 1

        browser_entity_type_users = browser_entity_users.get(definition.name, [])
        browser_anim_family_users = browser_family_users.get(definition.name, [])
        if browser_entity_type_users and browser_anim_family_users:
            browser_reference_role = "both"
        elif browser_entity_type_users:
            browser_reference_role = "entity_type"
        elif browser_anim_family_users:
            browser_reference_role = "anim_family"
        else:
            browser_reference_role = "unused"
        browser_reference_counter[browser_reference_role] += 1

        notes: list[str] = []
        if browser_entity_type_users:
            notes.append("browser_entity_type")
        if browser_anim_family_users:
            notes.append("browser_anim_family")
        if definition.weapon_profile_names:
            notes.append("weapon_profiles")
        if mesh_file and not mesh_in_archive:
            notes.append("mesh_missing_from_archive")
        if missing_motion_files:
            notes.append("referenced_clip_gap")
        if bone_source == "animation_summary_inference":
            notes.append("bone_inferred_from_animation")

        entity_rows.append(
            {
                "entity_name": definition.name,
                "mesh_file": mesh_file,
                "mesh_in_archive": "true" if mesh_in_archive else "false",
                "mesh_summary_available": "true" if mesh_summary_available else "false",
                "mesh_bone_count": exact_mesh_bones,
                "likely_bone_family": likely_bone_family,
                "bone_family_source": bone_source,
                "generic_state_count": str(len(definition.states)),
                "generic_action_count": str(len(definition.actions)),
                "weapon_profile_count": str(len(definition.weapon_profile_names)),
                "weapon_profile_names": ", ".join(definition.weapon_profile_names),
                "weapon_state_override_count": str(total_weapon_override_count(definition.weapon_states)),
                "weapon_action_override_count": str(total_weapon_override_count(definition.weapon_actions)),
                "best_profile_name": str(best_profile["profile_name"]),
                "best_profile_state_count": str(best_profile["state_count"]),
                "best_profile_action_count": str(best_profile["action_count"]),
                "best_profile_score": str(best_profile["score"]),
                "unique_animation_ref_count": str(len(definition.all_animation_files)),
                "matched_motion_archive_count": str(
                    sum(1 for logical_name in definition.all_animation_files if logical_name.lower() in motions_logical_names)
                ),
                "missing_motion_archive_count": str(len(missing_motion_files)),
                "missing_motion_archive_files": ", ".join(missing_motion_files[:12]),
                "matched_animation_summary_count": str(
                    sum(1 for logical_name in definition.all_animation_files if logical_name.lower() in animation_summaries)
                ),
                "key_clip_prefixes": ", ".join(key_clip_prefixes(definition.all_animation_files)),
                "browser_entity_type_count": str(len(browser_entity_type_users)),
                "browser_anim_family_count": str(len(browser_anim_family_users)),
                "browser_entity_type_users": ", ".join(browser_entity_type_users),
                "browser_anim_family_users": ", ".join(browser_anim_family_users),
                "browser_reference_role": browser_reference_role,
                "notes": ", ".join(notes),
            }
        )

        entity_bone_counter[likely_bone_family or "unknown"] += 1

    entity_csv_path = REPORT_ROOT / "entity_table_coverage.csv"
    with entity_csv_path.open("w", encoding="utf-8", newline="") as csv_file:
        writer = csv.DictWriter(
            csv_file,
            fieldnames=[
                "entity_name",
                "mesh_file",
                "mesh_in_archive",
                "mesh_summary_available",
                "mesh_bone_count",
                "likely_bone_family",
                "bone_family_source",
                "generic_state_count",
                "generic_action_count",
                "weapon_profile_count",
                "weapon_profile_names",
                "weapon_state_override_count",
                "weapon_action_override_count",
                "best_profile_name",
                "best_profile_state_count",
                "best_profile_action_count",
                "best_profile_score",
                "unique_animation_ref_count",
                "matched_motion_archive_count",
                "missing_motion_archive_count",
                "missing_motion_archive_files",
                "matched_animation_summary_count",
                "key_clip_prefixes",
                "browser_entity_type_count",
                "browser_anim_family_count",
                "browser_entity_type_users",
                "browser_anim_family_users",
                "browser_reference_role",
                "notes",
            ],
        )
        writer.writeheader()
        for row in entity_rows:
            writer.writerow(row)

    referenced_entity_count = sum(1 for row in entity_rows if row["browser_reference_role"] != "unused")
    entity_markdown_lines = [
        "# Entity Table Coverage",
        "",
        "Generated from `entity.tbl`, `pc_multi.tbl`, `motions.vpp`, `meshes.vpp`, and the extracted summary subset under `reversed/vpp/assets`.",
        "",
        "## Coverage",
        "",
        f"- Entity definitions: {len(entity_rows)}",
        f"- Browser-referenced entity definitions: {referenced_entity_count}",
        f"- Unused-by-browser entity definitions: {browser_reference_counter['unused']}",
        f"- Meshes present in `meshes.vpp`: {mesh_archive_present_count}",
        f"- Exact mesh summaries available: {mesh_summary_present_count}",
        f"- Entities with weapon-specific profiles: {weapon_profile_entity_count}",
        f"- Entities with motion archive gaps: {motion_gap_entity_count}",
        f"- Motion archive `.rfa` files indexed: {motions_file_count}",
        f"- Mesh archive `.v3c` files indexed: {mesh_file_count}",
        "",
        "## Browser Reference Split",
        "",
        "| Role | Rows |",
        "| --- | ---: |",
    ]

    for role_name in ["both", "entity_type", "anim_family", "unused"]:
        entity_markdown_lines.append(f"| `{role_name}` | {browser_reference_counter[role_name]} |")

    entity_markdown_lines.extend(
        [
            "",
            "## Bone Family Split",
            "",
            "| Bone family | Rows |",
            "| --- | ---: |",
        ]
    )

    for bone_family, count in sorted(entity_bone_counter.items()):
        entity_markdown_lines.append(f"| `{bone_family}` | {count} |")

    entity_markdown_lines.extend(
        [
            "",
            "## Matrix",
            "",
            "| Entity | Mesh | Bone | Generic S/A | Weapon overrides | Browser refs | Key clip prefixes | Notes |",
            "| --- | --- | ---: | ---: | --- | --- | --- | --- |",
        ]
    )

    for row in entity_rows:
        browser_refs = f"type {row['browser_entity_type_count']} / family {row['browser_anim_family_count']}"
        weapon_overrides = (
            f"{row['weapon_profile_count']} profiles, "
            f"{row['weapon_state_override_count']} / {row['weapon_action_override_count']}"
        )
        entity_markdown_lines.append(
            "| "
            + " | ".join(
                [
                    f"`{csv_cell(row['entity_name'])}`",
                    f"`{csv_cell(row['mesh_file'])}`",
                    f"`{csv_cell(row['likely_bone_family'] or 'unknown')}`",
                    f"`{row['generic_state_count']} / {row['generic_action_count']}`",
                    weapon_overrides.replace("|", "/"),
                    browser_refs.replace("|", "/"),
                    row["key_clip_prefixes"].replace("|", "/"),
                    row["notes"].replace("|", "/"),
                ]
            )
            + " |"
        )

    entity_markdown_lines.extend(
        [
            "",
            "## Notes",
            "",
            "- `Generic S/A` counts only the non-weapon-specific base state/action maps from `entity.tbl`.",
            "- `Weapon overrides` reports `profile_count, state_override_count / action_override_count` across `+Weapon Specific` blocks.",
            "- `best_profile_*` fields in the CSV approximate the strongest table-side candidate by evaluating the generic map and each weapon-specific map separately.",
            "- `browser_reference_role` distinguishes entities used as mesh/entity types, animation families, both, or not referenced by `pc_multi.tbl` at all.",
            "- `missing_motion_archive_*` highlights table references that do not currently resolve to a file in `motions.vpp`.",
        ]
    )

    entity_markdown_path = REPORT_ROOT / "entity_table_coverage.md"
    entity_markdown_path.write_text("\n".join(entity_markdown_lines) + "\n", encoding="utf-8")

    print(f"Wrote {csv_path}")
    print(f"Wrote {markdown_path}")
    print(f"Wrote {entity_csv_path}")
    print(f"Wrote {entity_markdown_path}")


if __name__ == "__main__":
    main()
