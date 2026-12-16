#!/usr/bin/env python3
"""Inventory RF textures and generate reference-conditioned Unreal PBR sets.

Eligible opaque world surfaces receive a StableMaterials texture set containing
Base Color, Normal, Roughness, Metallic, and Height. Roughness/Metallic/Height
are packed into RGB respectively, and StableMaterials' OpenGL normal is
converted to Unreal's tangent-space convention by inverting green. Recipe-3
output is semantically conditioned rather than spatially registered, so Unreal
graphics preserve the extracted retail Base Color and use generated data maps
only as bounded micro-detail unless a source-pinned review explicitly approves
a complete generated replacement.

The generator is deterministic and resumable. It reads the extraction manifest
already produced for the selected legal Red Faction install, follows UnrealRed's
archive override order, combines source and real-world Poly Haven CLIP
conditioning, and writes only completed rows to runtime_manifest.tsv.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import os
import re
import ssl
import struct
import sys
import tempfile
import time
import urllib.parse
import urllib.request
from collections import defaultdict
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Iterable, Protocol

from PIL import Image, ImageOps


PROJECT_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_EXTRACTION_ROOT = PROJECT_ROOT / "extractedvpp"
DEFAULT_REVERSED_ROOT = PROJECT_ROOT / "reversed"
DEFAULT_OUTPUT_ROOT = PROJECT_ROOT / "Content" / "RedFaction" / "PBR" / "Generated"
DEFAULT_STABLEMATERIALS_ROOT = PROJECT_ROOT / ".external" / "StableMaterials"
DEFAULT_MODEL_CACHE = PROJECT_ROOT / ".external" / "huggingface"
DEFAULT_PROFILES_PATH = PROJECT_ROOT / "Config" / "StableMaterialsProfiles.json"
DEFAULT_OVERRIDES_PATH = PROJECT_ROOT / "Config" / "StableMaterialsTextureOverrides.json"
DEFAULT_REFERENCE_ROOT = PROJECT_ROOT / ".external" / "StableMaterialsReferences"
MODEL_ID = "gvecchio/StableMaterials"
MODEL_REVISION = "4d452731535bd5c74261d6645623a573326f6f36"
STABLEMATERIALS_GITHUB_URL = "https://github.com/Joey-Jang/StableMaterials"
STABLEMATERIALS_GITHUB_COMMIT = "5d053b336bd89a6b019e19f0603a560e604bba47"
STABLEMATERIALS_PIPELINE_SHA256 = (
    "92e677ce834b7d4afc87effc7979de5d58ab584b408fb669eb62d472d031287e"
)
MANIFEST_VERSION = 1
RECIPE_VERSION = 3
OUTPUT_RESOLUTION = 512
VBM_SIGNATURE = 0x6D62762E
POLY_HAVEN_API_ROOT = "https://api.polyhaven.com"
POLY_HAVEN_PROVIDER = "Poly Haven"
POLY_HAVEN_LICENSE_URL = "https://polyhaven.com/license"
POLY_HAVEN_USER_AGENT = "UnrealRed-PBR-Builder/1.0"
REFERENCE_MAP_KEYS = {
    "diffuse": "Diffuse",
    "roughness": "Rough",
    "displacement": "Displacement",
    "metallic": "Metal",
}
REFERENCE_MAP_FORMATS = {
    "diffuse": "jpg",
    "roughness": "png",
    "displacement": "png",
    "metallic": "png",
}


@dataclass(frozen=True)
class ExtractionRecord:
    archive: str
    entry_index: int
    logical_name: str
    source_sha256: str
    extracted_path: Path


@dataclass(frozen=True)
class TextureReviewOverride:
    logical_name: str
    archive: str
    source_sha256: str
    decision: str
    material_type: str
    generation_profile: str
    surface_role: str
    appearance_policy: str
    evidence: str
    reviewer_note: str


@dataclass(frozen=True)
class TextureInventoryRecord:
    logical_name: str
    material_id: str
    archive: str
    source_path: str
    source_sha256: str
    width: int
    height: int
    has_alpha: bool
    frame_count: int
    animated: bool
    usage: str
    surface_role: str
    rf_material: str
    material_type: str
    generation_profile: str
    reference_asset: str
    reference_weight: float
    classification_source: str
    confidence: str
    steps: int
    guidance_scale: float
    tileable: bool
    roughness_min: float
    roughness_max: float
    metallic_policy: str
    height_strength: float
    eligible: bool
    skip_reason: str


@dataclass(frozen=True)
class GeneratedRecord:
    logical_name: str
    material_id: str
    source_sha256: str
    source_width: int
    source_height: int
    width: int
    height: int
    material_type: str
    generation_profile: str
    reference_provider: str
    reference_asset: str
    reference_sha256: str
    reference_weight: float
    roughness_min: float
    roughness_max: float
    metallic_policy: str
    height_strength: float
    basecolor_file: str
    normal_file: str
    properties_file: str
    basecolor_sha256: str
    normal_sha256: str
    properties_sha256: str
    recipe_version: int
    generator: str
    pipeline_sha256: str
    model_revision: str
    seed: int
    steps: int
    guidance_scale: float
    tileable: bool


class MaterialGenerator(Protocol):
    identity: str

    def generate(
        self,
        source: Image.Image,
        reference: Image.Image,
        reference_weight: float,
        seed: int,
        steps: int,
        guidance_scale: float,
        tileable: bool,
    ) -> dict[str, Image.Image]: ...


def normalize_logical_name(value: str) -> str:
    normalized = value.strip().replace("\\", "/").rsplit("/", 1)[-1].lower()
    return normalized


def material_id_for(logical_name: str) -> str:
    normalized = normalize_logical_name(logical_name)
    stem = Path(normalized).stem
    slug = re.sub(r"[^a-z0-9]+", "_", stem).strip("_") or "texture"
    digest = hashlib.sha256(normalized.encode("utf-8")).hexdigest()[:10]
    return f"{slug[:48]}__{digest}"


def read_extraction_manifest(extraction_root: Path) -> list[ExtractionRecord]:
    path = extraction_root / "extraction_manifest.tsv"
    if not path.is_file():
        raise FileNotFoundError(f"Red Faction extraction manifest not found: {path}")

    records: list[ExtractionRecord] = []
    with path.open("r", encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream, delimiter="\t")
        required = {"archive", "entry_index", "logical_name", "sha256", "extracted_path"}
        if not reader.fieldnames or not required.issubset(reader.fieldnames):
            raise ValueError(f"Extraction manifest is missing columns {sorted(required)}")
        for row in reader:
            logical_name = normalize_logical_name(row["logical_name"])
            if Path(logical_name).suffix not in {".tga", ".vbm"}:
                continue
            records.append(
                ExtractionRecord(
                    archive=row["archive"],
                    entry_index=int(row["entry_index"]),
                    logical_name=logical_name,
                    source_sha256=row["sha256"].lower(),
                    extracted_path=extraction_root / row["extracted_path"],
                )
            )
    return records


def read_world_texture_references(reversed_root: Path) -> set[str]:
    references: set[str] = set()
    for summary in sorted(reversed_root.glob("*/summary.txt")):
        for line in summary.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith("texture="):
                references.add(normalize_logical_name(line.partition("=")[2]))
    return references


def read_texture_usage(reversed_root: Path) -> tuple[set[str], set[str]]:
    world = read_world_texture_references(reversed_root)
    assets: set[str] = set()
    for summary in sorted(reversed_root.rglob("summary.txt")):
        if summary.parent.parent == reversed_root:
            continue
        for line in summary.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith("texture="):
                assets.add(normalize_logical_name(line.partition("=")[2]))
            for match in re.finditer(r"[A-Za-z0-9_.-]+\.(?:tga|vbm)", line, re.IGNORECASE):
                assets.add(normalize_logical_name(match.group(0)))
    return world, assets


def load_profiles(path: Path) -> dict[str, dict[str, object]]:
    payload = json.loads(path.read_text(encoding="utf-8"))
    if payload.get("schema_version") != 1 or not isinstance(payload.get("profiles"), dict):
        raise ValueError(f"Unsupported StableMaterials profile schema: {path}")
    profiles = payload["profiles"]
    required = {
        "enabled",
        "steps",
        "guidance_scale",
        "tileable",
        "roughness_min",
        "roughness_max",
        "metallic_policy",
        "height_strength",
    }
    for name, profile in profiles.items():
        if not isinstance(profile, dict) or not required.issubset(profile):
            raise ValueError(f"StableMaterials profile '{name}' is incomplete in {path}")
        roughness_min = float(profile["roughness_min"])
        roughness_max = float(profile["roughness_max"])
        if not 0.0 <= roughness_min <= roughness_max <= 1.0:
            raise ValueError(f"StableMaterials profile '{name}' has invalid roughness bounds")
        if bool(profile["enabled"]):
            reference_asset = profile.get("reference_asset")
            reference_weight = float(profile.get("reference_weight", -1.0))
            if not isinstance(reference_asset, str) or not re.fullmatch(
                r"[a-z0-9_]+", reference_asset
            ):
                raise ValueError(
                    f"StableMaterials profile '{name}' has no safe Poly Haven reference_asset"
                )
            if not 0.0 <= reference_weight <= 1.0:
                raise ValueError(
                    f"StableMaterials profile '{name}' has invalid reference_weight"
                )
    return profiles


def load_texture_review_overrides(
    path: Path,
    profiles: dict[str, dict[str, object]],
) -> dict[str, TextureReviewOverride]:
    payload = json.loads(path.read_text(encoding="utf-8"))
    rows = payload.get("overrides")
    if payload.get("schema_version") != 1 or not isinstance(rows, list):
        raise ValueError(f"Unsupported StableMaterials texture-override schema: {path}")

    required = set(TextureReviewOverride.__dataclass_fields__)
    allowed_decisions = {"review_pending", "classified"}
    allowed_policies = {
        "source_preserving",
        "generated_replacement",
        "authored_specialized",
    }
    allowed_roles = {
        "review_pending",
        "seamless_surface",
        "specialized_surface",
        "authored_surface",
        "environment",
        "animated_effect",
    }
    overrides: dict[str, TextureReviewOverride] = {}
    for index, raw in enumerate(rows):
        if not isinstance(raw, dict) or not required.issubset(raw):
            raise ValueError(f"Texture override {index} is incomplete in {path}")
        values = {name: raw[name] for name in required}
        if any(not isinstance(value, str) or not value.strip() for value in values.values()):
            raise ValueError(f"Texture override {index} contains an empty/non-string field")
        override = TextureReviewOverride(**values)
        normalized = normalize_logical_name(override.logical_name)
        if normalized in overrides:
            raise ValueError(f"Duplicate case-insensitive texture override: {normalized}")
        if override.logical_name != normalized:
            raise ValueError(
                f"Texture override logical name is not normalized: {override.logical_name}"
            )
        if not re.fullmatch(r"[a-z0-9_.-]+", override.archive):
            raise ValueError(f"Texture override has an unsafe archive: {override.archive}")
        if not re.fullmatch(r"[0-9a-f]{64}", override.source_sha256):
            raise ValueError(f"Texture override has an invalid source SHA-256: {normalized}")
        if override.decision not in allowed_decisions:
            raise ValueError(f"Texture override has an unknown decision: {override.decision}")
        if override.appearance_policy not in allowed_policies:
            raise ValueError(
                f"Texture override has an unknown appearance policy: {override.appearance_policy}"
            )
        if override.surface_role not in allowed_roles:
            raise ValueError(f"Texture override has an unknown surface role: {override.surface_role}")
        profile = profiles.get(override.generation_profile)
        if profile is None:
            raise ValueError(
                f"Texture override selects an unknown profile: {override.generation_profile}"
            )
        if override.decision == "review_pending":
            if (
                override.surface_role != "review_pending"
                or override.appearance_policy != "source_preserving"
            ):
                raise ValueError(
                    f"Pending texture override must remain source-preserving and fail closed: {normalized}"
                )
        elif override.appearance_policy == "generated_replacement":
            if override.surface_role != "seamless_surface" or not bool(profile["enabled"]):
                raise ValueError(
                    f"Generated replacement override selects an unsafe role/profile: {normalized}"
                )
        elif override.appearance_policy == "authored_specialized":
            if override.surface_role == "seamless_surface" or bool(profile["enabled"]):
                raise ValueError(
                    f"Authored/specialized override selects an unsafe role/profile: {normalized}"
                )
        overrides[normalized] = override
    return overrides


def _expand_4(value: int) -> int:
    return (value << 4) | value


def _expand_5(value: int) -> int:
    return (value << 3) | (value >> 2)


def _expand_6(value: int) -> int:
    return (value << 2) | (value >> 4)


def decode_vbm_first_frame(path: Path) -> tuple[Image.Image, int, float]:
    payload = path.read_bytes()
    if len(payload) < 32:
        raise ValueError(f"VBM header is truncated: {path}")
    signature, _version, width, height, pixel_format, fps, frames, mipmaps = struct.unpack_from(
        "<8I", payload, 0
    )
    if signature != VBM_SIGNATURE:
        raise ValueError(f"Unsupported VBM signature in {path}")
    if not width or not height or not frames or pixel_format > 2:
        raise ValueError(f"Invalid VBM dimensions, frame count, or format in {path}")

    pixel_count = width * height
    needed = 32 + pixel_count * 2
    if needed > len(payload):
        raise ValueError(f"VBM first frame is truncated: {path}")
    pixels: list[tuple[int, int, int, int]] = []
    for (packed,) in struct.iter_unpack("<H", payload[32:needed]):
        if pixel_format == 0:  # RF 1:5:5:5; the high bit means transparent.
            blue = _expand_5(packed & 0x1F)
            green = _expand_5((packed >> 5) & 0x1F)
            red = _expand_5((packed >> 10) & 0x1F)
            alpha = 0 if packed & 0x8000 else 255
        elif pixel_format == 1:  # 4:4:4:4
            blue = _expand_4(packed & 0x0F)
            green = _expand_4((packed >> 4) & 0x0F)
            red = _expand_4((packed >> 8) & 0x0F)
            alpha = _expand_4((packed >> 12) & 0x0F)
        else:  # 5:6:5
            blue = _expand_5(packed & 0x1F)
            green = _expand_6((packed >> 5) & 0x3F)
            red = _expand_5((packed >> 11) & 0x1F)
            alpha = 255
        pixels.append((red, green, blue, alpha))

    image = Image.new("RGBA", (width, height))
    image.putdata(pixels)
    # Validate the complete layout without decoding unused animation frames.
    frame_bytes = 0
    for mip in range(mipmaps + 1):
        frame_bytes += max(1, width >> mip) * max(1, height >> mip) * 2
    if 32 + frame_bytes * frames > len(payload):
        raise ValueError(f"VBM frame/mipmap payload is truncated: {path}")
    return image, frames, float(fps)


def load_source_texture(path: Path) -> tuple[Image.Image, int, bool]:
    if path.suffix.lower() == ".vbm":
        image, frames, _fps = decode_vbm_first_frame(path)
    else:
        with Image.open(path) as loaded:
            image = loaded.convert("RGBA")
        frames = 1
    alpha_min, alpha_max = image.getchannel("A").getextrema()
    return image, frames, alpha_min < 255 or alpha_max < 255


def choose_runtime_sources(records: Iterable[ExtractionRecord]) -> dict[str, ExtractionRecord]:
    """Match UnrealRed's sorted-archive, later-entry-wins virtual file index."""
    selected: dict[str, ExtractionRecord] = {}
    for record in sorted(records, key=lambda item: (item.archive.lower(), item.entry_index)):
        selected[record.logical_name] = record
    return selected


def rf_material_for(logical_name: str) -> str:
    stem = Path(logical_name).stem.lower()
    prefixes = (
        (("rck", "rch"), "rock"),
        (("mtl", "steel"), "metal"),
        (("fle", "flesh"), "flesh"),
        (("wtr",), "water"),
        (("lva",), "lava"),
        (("pls", "sld", "cem"), "solid"),
        (("gls",), "glass"),
        (("snd",), "sand"),
        (("ice",), "ice"),
    )
    for candidates, material in prefixes:
        if stem.startswith(candidates):
            return material
    return "default"


def classify_texture(
    logical_name: str,
    archive: str,
    usage: str,
    frame_count: int,
) -> tuple[str, str, str, str, str]:
    """Return material type, profile, evidence, confidence, and surface role.

    The RF materials table is a collision/acoustics prior, not a promise that a
    visible ``mtl_*`` texel is exposed metal. Semantic and one-off object faces
    are excluded before material classification because StableMaterials image
    conditioning is global rather than spatial.
    """
    stem = Path(logical_name).stem.lower()
    rf_material = rf_material_for(logical_name)
    if re.search(r"(?:[-_]mip\d+[br]?)$", stem, re.IGNORECASE):
        return (
            "authored_mip",
            "ui_or_authored_mip",
            "filename_mip_suffix",
            "high",
            "technical",
        )
    if frame_count > 1:
        return "animated", "animated_or_effect", "vbm_frame_count", "high", "animated_effect"
    if archive.lower().startswith("ui") or usage == "ui":
        return "ui", "ui_or_authored_mip", "archive_usage", "high", "ui"
    if "invisible" in stem or stem in {"misc-static", "userbmap"}:
        return "control", "ui_or_authored_mip", "filename_control", "high", "technical"

    environment_tokens = (
        "sky", "starbox", "starfield", "moon", "bluemoon", "bluemist",
        "sandstorm", "city_lights",
    )
    if any(token in stem for token in environment_tokens):
        return "sky", "sky_or_atmosphere", "filename_environment", "high", "environment"

    effect_tokens = (
        "smoke", "flame", "flare", "spark", "blast", "glow",
        "particle", "bullethole", "decal", "muzzle", "explosion", "corona", "lightbeam",
        "blood", "ripple", "bubble", "acidblob", "scrape", "shadow", "energy", "slime",
    )
    elite_name = bool(re.search(r"(?:^|_)elite", stem))
    satellite_name = bool(re.search(r"(?:^|_)satellite", stem))
    lighting_name = "light" in stem or (
        "lite" in stem and not elite_name and not satellite_name
    )
    fire_effect = bool(re.search(r"(?:^|_)fire(?:\d|_|$)", stem)) or "fireflare" in stem
    stain_effect = bool(re.search(r"^stain(?:\d|_|$)", stem)) or "bloodstain" in stem
    if (
        any(token in stem for token in effect_tokens)
        or lighting_name
        or fire_effect
        or stain_effect
    ):
        return "effect", "animated_or_effect", "filename_effect", "high", "animated_effect"

    semantic_tokens = (
        "sign", "screen", "monitor", "console", "contrl", "control", "target", "holo",
        "jump", "whiteboard", "keypad", "poster", "banner", "logo", "display", "gauge",
    )
    if any(token in stem for token in semantic_tokens):
        return (
            "authored_graphic",
            "asset_uv_atlas",
            "filename_semantic_surface",
            "high",
            "authored_surface",
        )

    object_tokens = (
        "parts", "shuttle", "building", "door", "crate", "cargo", "locker", "cabinet",
        "fridge", "fan", "machine", "pump", "bench", "basket", "seat", "stove", "sink",
        "bed", "trim", "frame",
    )
    if any(token in stem for token in object_tokens):
        return (
            "authored_object",
            "asset_uv_atlas",
            "filename_object_or_trim",
            "high",
            "authored_surface",
        )

    character_tokens = (
        "face", "head", "chest", "torso", "limbs", "arm", "legs", "persona",
        "miner", "guard", "mercgrunt", "merccomndr", "merchvy", "masako", "gryph",
        "admin01_p", "tech1_", "sci_", "enviro_", "non_miner", "riot_",
    )
    if usage == "asset" and any(token in stem for token in character_tokens):
        return "skin_flesh", "skin_flesh", "asset_usage_and_filename", "high", "asset_atlas"
    if usage == "asset":
        return (
            rf_material if rf_material != "default" else "asset_atlas",
            "asset_uv_atlas",
            "asset_usage",
            "high",
            "asset_atlas",
        )

    # Specialized visual materials must win over collision-prefix hints.
    if rf_material == "glass" or "glass" in stem:
        return "glass", "glass", "rf_prefix_or_filename", "high", "specialized_surface"
    if rf_material == "water" or "water" in stem:
        return "water_liquid", "water_liquid", "rf_prefix_or_filename", "high", "specialized_surface"
    if rf_material == "lava" or "lava" in stem:
        return "lava", "lava_emissive", "rf_prefix_or_filename", "high", "specialized_surface"
    if rf_material == "ice" or re.search(r"(?:^|_)(?:ice|icy|frost|snow)", stem):
        return "ice", "ice", "rf_prefix_or_filename", "high", "specialized_surface"
    if "sandbag" in stem:
        return "fabric", "fabric", "filename_sandbag", "high", "specialized_surface"
    if "asphalt" in stem:
        return "asphalt", "asphalt", "filename_material", "high", "seamless_surface"
    if "marble" in stem:
        return "polished_stone", "polished_stone", "filename_material", "high", "seamless_surface"
    if any(token in stem for token in ("brick", "cinderblock", "masonry", "blockwall")):
        return "masonry", "masonry", "filename_material", "high", "seamless_surface"
    dirt_name = bool(re.search(r"(?:^|_)dirt(?:[0-9]|_|$)", stem)) or any(
        token in stem for token in ("soil", "mud", "earth")
    )
    if dirt_name:
        return "dirt_soil", "dirt_soil", "filename_material", "high", "seamless_surface"
    if any(token in stem for token in ("wood", "plank", "timber")):
        return "wood", "wood", "filename_material", "high", "seamless_surface"
    if any(token in stem for token in ("ceramic", "porcelain", "tile")):
        return "ceramic_tile", "ceramic_tile", "filename_material", "medium", "seamless_surface"
    if any(token in stem for token in ("plastic", "rubber", "vinyl")):
        return "plastic_rubber", "plastic_rubber", "filename_material", "medium", "seamless_surface"
    if any(token in stem for token in ("cloth", "fabric", "carpet", "blanket")):
        return "fabric", "fabric", "filename_material", "medium", "specialized_surface"
    if rf_material == "flesh":
        return "skin_flesh", "skin_flesh", "rf_material_prefix", "high", "specialized_surface"

    surface_tokens = (
        "floor", "flr", "wall", "ceil", "roof", "pavement", "poured", "tunnel",
        "grate", "girder", "pipe", "duct", "walkway", "rivet", "vent", "cable",
    )
    has_surface_cue = any(token in stem for token in surface_tokens)

    if rf_material == "metal":
        if any(token in stem for token in ("rust", "oxid", "corrod")):
            profile = "metal_rusted"
            material_type = "rusted_metal"
            evidence = "rf_prefix_and_rust_finish"
        elif any(token in stem for token in ("chrome", "steel", "iron", "bare", "unpainted")):
            profile = "metal_bare"
            material_type = "bare_metal"
            evidence = "rf_prefix_and_bare_finish"
        else:
            profile = "metal_painted"
            material_type = "painted_metal"
            evidence = "rf_prefix_defaults_to_coated"
        role = "seamless_surface" if has_surface_cue or profile == "metal_bare" else "authored_surface"
        return material_type, profile, evidence, "high", role
    if rf_material == "rock":
        return "rock", "rock", "rf_material_prefix", "high", "seamless_surface"
    if logical_name.startswith("cem"):
        return "concrete", "concrete", "rf_solid_concrete_prefix", "high", "seamless_surface"
    if rf_material == "sand" or "sand" in stem:
        return "sand", "sand", "rf_prefix_or_filename", "high", "seamless_surface"
    if rf_material == "solid":
        role = "seamless_surface" if has_surface_cue else "unreviewed_surface"
        return "constructed_solid", "generic_world_surface", "rf_material_prefix", "medium", role
    if usage == "world":
        role = "seamless_surface" if has_surface_cue else "unreviewed_surface"
        return "generic_world_surface", "generic_world_surface", "decoded_world_usage", "medium", role
    return "unresolved", "unresolved", "no_verified_surface_usage", "low", "unresolved"


def build_inventory(
    extraction_root: Path,
    reversed_root: Path,
    profiles_path: Path,
    overrides_path: Path,
    scope: str,
    include_non_surfaces: bool,
) -> list[TextureInventoryRecord]:
    selected = choose_runtime_sources(read_extraction_manifest(extraction_root))
    profiles = load_profiles(profiles_path)
    overrides = load_texture_review_overrides(overrides_path, profiles)
    for logical_name, override in overrides.items():
        source = selected.get(logical_name)
        if source is None:
            raise ValueError(
                f"Texture override no longer resolves through RF archive precedence: {logical_name}"
            )
        if source.archive.lower() != override.archive:
            raise ValueError(
                f"Texture override archive changed for {logical_name}: "
                f"{source.archive} != {override.archive}"
            )
        if source.source_sha256 != override.source_sha256:
            raise ValueError(
                f"Texture override source hash changed for {logical_name}: "
                f"{source.source_sha256} != {override.source_sha256}"
            )
        if not source.extracted_path.is_file() or _sha256_file(source.extracted_path) != (
            override.source_sha256
        ):
            raise ValueError(
                f"Texture override live extracted source hash changed for {logical_name}"
            )
    world_references, asset_references = read_texture_usage(reversed_root)
    requested = set(selected)
    if scope == "world":
        if not world_references:
            raise ValueError(f"No texture references were found below {reversed_root}")
        requested = world_references

    inventory: list[TextureInventoryRecord] = []
    for logical_name in sorted(requested):
        source = selected.get(logical_name)
        if source is None:
            continue
        try:
            image, frame_count, has_alpha = load_source_texture(source.extracted_path)
            width, height = image.size
            if source.archive.lower().startswith("ui"):
                usage = "ui"
            elif logical_name in world_references:
                usage = "world"
            elif logical_name in asset_references:
                usage = "asset"
            else:
                usage = "unreferenced"
            material_type, generation_profile, evidence, confidence, surface_role = classify_texture(
                logical_name, source.archive, usage, frame_count
            )
            if override := overrides.get(logical_name):
                material_type = override.material_type
                generation_profile = override.generation_profile
                evidence = override.evidence
                confidence = "medium" if override.decision == "review_pending" else "high"
                surface_role = override.surface_role
            profile = profiles[generation_profile]
            eligible = (
                bool(profile["enabled"])
                and (usage == "world" or include_non_surfaces)
                and (surface_role == "seamless_surface" or include_non_surfaces)
                and not (
                    override is not None and override.decision == "review_pending"
                )
            )
            skip_reason = ""
            if has_alpha and eligible:
                eligible = False
                skip_reason = "alpha_surface_requires_specialized_shader"
            elif not eligible:
                if not profile["enabled"]:
                    skip_reason = f"profile_disabled:{generation_profile}"
                elif usage != "world" and not include_non_surfaces:
                    skip_reason = "not_a_verified_world_surface"
                else:
                    skip_reason = f"surface_role:{surface_role}"
        except (OSError, ValueError, struct.error) as error:
            width = height = frame_count = 0
            has_alpha = False
            usage = "unknown"
            surface_role = "unresolved"
            material_type = "unresolved"
            generation_profile = "unresolved"
            evidence = "decode_error"
            confidence = "low"
            profile = profiles[generation_profile]
            eligible = False
            skip_reason = f"decode_error:{error}"
        try:
            recorded_source_path = str(source.extracted_path.resolve().relative_to(PROJECT_ROOT))
        except ValueError:
            recorded_source_path = str(source.extracted_path.resolve())
        inventory.append(
            TextureInventoryRecord(
                logical_name=logical_name,
                material_id=material_id_for(logical_name),
                archive=source.archive,
                source_path=recorded_source_path,
                source_sha256=source.source_sha256,
                width=width,
                height=height,
                has_alpha=has_alpha,
                frame_count=frame_count,
                animated=frame_count > 1,
                usage=usage,
                surface_role=surface_role,
                rf_material=rf_material_for(logical_name),
                material_type=material_type,
                generation_profile=generation_profile,
                reference_asset=str(profile.get("reference_asset", "")),
                reference_weight=float(profile.get("reference_weight", 0.0)),
                classification_source=evidence,
                confidence=confidence,
                steps=int(profile["steps"]),
                guidance_scale=float(profile["guidance_scale"]),
                tileable=bool(profile["tileable"]),
                roughness_min=float(profile["roughness_min"]),
                roughness_max=float(profile["roughness_max"]),
                metallic_policy=str(profile["metallic_policy"]),
                height_strength=float(profile["height_strength"]),
                eligible=eligible,
                skip_reason=skip_reason,
            )
        )
    return inventory


def atomic_write_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(
        "w", encoding="utf-8", newline="", dir=path.parent, delete=False
    ) as stream:
        stream.write(text)
        temporary = Path(stream.name)
    temporary.replace(path)


def atomic_save_image(image: Image.Image, path: Path, **save_options: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    suffix = path.suffix or ".tmp"
    with tempfile.NamedTemporaryFile(suffix=suffix, dir=path.parent, delete=False) as stream:
        temporary = Path(stream.name)
    try:
        image.save(temporary, **save_options)
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


def atomic_write_bytes(path: Path, payload: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile("wb", dir=path.parent, delete=False) as stream:
        stream.write(payload)
        temporary = Path(stream.name)
    temporary.replace(path)


def _https_context() -> ssl.SSLContext:
    try:
        import certifi

        return ssl.create_default_context(cafile=certifi.where())
    except ImportError:
        return ssl.create_default_context()


def _fetch_https(url: str, maximum_bytes: int = 32 * 1024 * 1024) -> bytes:
    parsed = urllib.parse.urlparse(url)
    if parsed.scheme != "https" or parsed.hostname not in {
        "api.polyhaven.com",
        "dl.polyhaven.org",
    }:
        raise ValueError(f"Refusing unexpected reference URL: {url}")
    request = urllib.request.Request(url, headers={"User-Agent": POLY_HAVEN_USER_AGENT})
    with urllib.request.urlopen(request, timeout=90, context=_https_context()) as response:
        declared_size = response.headers.get("Content-Length")
        if declared_size and int(declared_size) > maximum_bytes:
            raise ValueError(f"Reference response exceeds size limit: {url}")
        payload = response.read(maximum_bytes + 1)
    if len(payload) > maximum_bytes:
        raise ValueError(f"Reference response exceeds size limit: {url}")
    return payload


def _fetch_json(url: str) -> dict[str, object]:
    try:
        payload = json.loads(_fetch_https(url, maximum_bytes=4 * 1024 * 1024))
    except json.JSONDecodeError as error:
        raise ValueError(f"Reference API returned invalid JSON: {url}") from error
    if not isinstance(payload, dict):
        raise ValueError(f"Reference API returned an unexpected document: {url}")
    return payload


def _image_statistics(path: Path) -> dict[str, float]:
    import numpy as np

    with Image.open(path) as loaded:
        samples = np.asarray(loaded)
    if samples.ndim == 3:
        rgb = samples[..., :3].astype(np.float64)
        samples = rgb[..., 0] * 0.2126 + rgb[..., 1] * 0.7152 + rgb[..., 2] * 0.0722
    samples = samples.astype(np.float64)
    if samples.size <= 0:
        raise ValueError(f"Reference image contains no samples: {path}")
    scale = 65535.0 if samples.max(initial=0.0) > 255.0 else 255.0
    samples = np.clip(samples / scale, 0.0, 1.0)
    return {
        "p05": round(float(np.quantile(samples, 0.05)), 6),
        "p50": round(float(np.quantile(samples, 0.50)), 6),
        "p95": round(float(np.quantile(samples, 0.95)), 6),
        "mean": round(float(np.mean(samples)), 6),
        "standard_deviation": round(float(np.std(samples)), 6),
    }


def download_reference_assets(
    profiles_path: Path,
    reference_root: Path,
) -> dict[str, object]:
    """Fetch pinned 1K Poly Haven PBR references and record their checksums."""
    profiles = load_profiles(profiles_path)
    profile_references = {
        name: {
            "asset_id": str(profile["reference_asset"]),
            "reference_weight": float(profile["reference_weight"]),
        }
        for name, profile in sorted(profiles.items())
        if bool(profile["enabled"])
    }
    asset_ids = sorted({str(item["asset_id"]) for item in profile_references.values()})
    assets: dict[str, object] = {}
    for index, asset_id in enumerate(asset_ids, start=1):
        print(f"[{index}/{len(asset_ids)}] reference {asset_id}", flush=True)
        info = _fetch_json(f"{POLY_HAVEN_API_ROOT}/info/{asset_id}")
        files = _fetch_json(f"{POLY_HAVEN_API_ROOT}/files/{asset_id}")
        downloaded_maps: dict[str, object] = {}
        for local_name, api_name in REFERENCE_MAP_KEYS.items():
            candidate = files.get(api_name)
            if not isinstance(candidate, dict):
                if local_name in {"diffuse", "roughness"}:
                    raise ValueError(f"{asset_id} has no required {api_name} map")
                continue
            one_k = candidate.get("1k")
            file_format = REFERENCE_MAP_FORMATS[local_name]
            entry = one_k.get(file_format) if isinstance(one_k, dict) else None
            if not isinstance(entry, dict):
                if local_name in {"diffuse", "roughness"}:
                    raise ValueError(
                        f"{asset_id} has no required 1K {file_format.upper()} {api_name} map"
                    )
                continue
            url = entry.get("url")
            expected_md5 = str(entry.get("md5", "")).lower()
            expected_size = int(entry.get("size", 0))
            if not isinstance(url, str) or not re.fullmatch(r"[0-9a-f]{32}", expected_md5):
                raise ValueError(f"{asset_id} has invalid {api_name} metadata")
            path = reference_root / "assets" / asset_id / f"{local_name}.{file_format}"
            existing = path.read_bytes() if path.is_file() else b""
            if hashlib.md5(existing).hexdigest() != expected_md5:  # noqa: S324 - API checksum
                existing = _fetch_https(url)
                if hashlib.md5(existing).hexdigest() != expected_md5:  # noqa: S324
                    raise ValueError(f"Checksum mismatch for {asset_id} {api_name}")
                if expected_size and len(existing) != expected_size:
                    raise ValueError(f"Size mismatch for {asset_id} {api_name}")
                atomic_write_bytes(path, existing)
            try:
                with Image.open(path) as image:
                    image.verify()
            except OSError as error:
                raise ValueError(f"Invalid image for {asset_id} {api_name}") from error
            downloaded_maps[local_name] = {
                "file": path.relative_to(reference_root).as_posix(),
                "url": url,
                "format": file_format,
                "md5": expected_md5,
                "sha256": hashlib.sha256(existing).hexdigest(),
                "size": len(existing),
                "statistics": _image_statistics(path),
            }
        assets[asset_id] = {
            "name": str(info.get("name", asset_id)),
            "authors": info.get("authors", {}),
            "categories": info.get("categories", []),
            "source_page": f"https://polyhaven.com/a/{asset_id}",
            "maps": downloaded_maps,
        }

    manifest: dict[str, object] = {
        "schema_version": 1,
        "provider": POLY_HAVEN_PROVIDER,
        "provider_url": "https://polyhaven.com",
        "license": "CC0",
        "license_url": POLY_HAVEN_LICENSE_URL,
        "credit": "Powered by Poly Haven",
        "resolution": "1k",
        "formats": {"diffuse": "jpg", "data_maps": "png"},
        "profiles": profile_references,
        "assets": assets,
    }
    atomic_write_text(
        reference_root / "reference_manifest.json",
        json.dumps(manifest, indent=2, sort_keys=True) + "\n",
    )
    attribution_lines = [
        "# StableMaterials real-world references",
        "",
        "Powered by Poly Haven (https://polyhaven.com). The downloaded reference assets are CC0.",
        "They are build-time conditioning/calibration inputs and are not staged with the game.",
        "",
    ]
    for asset_id, asset in sorted(assets.items()):
        assert isinstance(asset, dict)
        authors = asset.get("authors", {})
        author_names = ", ".join(sorted(authors)) if isinstance(authors, dict) else ""
        attribution_lines.append(
            f"- {asset.get('name', asset_id)} ({asset_id}) — {author_names} — "
            f"https://polyhaven.com/a/{asset_id}"
        )
    atomic_write_text(reference_root / "ATTRIBUTION.md", "\n".join(attribution_lines) + "\n")
    return manifest


class ReferenceLibrary:
    def __init__(self, reference_root: Path) -> None:
        manifest_path = reference_root / "reference_manifest.json"
        if not manifest_path.is_file():
            raise FileNotFoundError(
                f"Real-world reference manifest not found: {manifest_path}. "
                "Run the 'references' command first."
            )
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        if manifest.get("schema_version") != 1 or manifest.get("provider") != POLY_HAVEN_PROVIDER:
            raise ValueError(f"Unsupported real-world reference manifest: {manifest_path}")
        self.root = reference_root
        self.manifest = manifest
        self._images: dict[str, Image.Image] = {}

    def get(self, record: TextureInventoryRecord) -> tuple[Image.Image, str]:
        profiles = self.manifest.get("profiles")
        assets = self.manifest.get("assets")
        if not isinstance(profiles, dict) or not isinstance(assets, dict):
            raise ValueError("Real-world reference manifest is incomplete")
        profile = profiles.get(record.generation_profile)
        asset = assets.get(record.reference_asset)
        if not isinstance(profile, dict) or not isinstance(asset, dict):
            raise ValueError(f"No real-world reference for profile {record.generation_profile}")
        if profile.get("asset_id") != record.reference_asset or float(
            profile.get("reference_weight", -1.0)
        ) != record.reference_weight:
            raise ValueError(
                f"Reference profile changed for {record.generation_profile}; rerun references"
            )
        maps = asset.get("maps")
        diffuse = maps.get("diffuse") if isinstance(maps, dict) else None
        if not isinstance(diffuse, dict):
            raise ValueError(f"No diffuse reference map for {record.reference_asset}")
        relative = Path(str(diffuse.get("file", "")))
        if relative.is_absolute() or ".." in relative.parts:
            raise ValueError(f"Unsafe reference path for {record.reference_asset}")
        path = self.root / relative
        expected_sha256 = str(diffuse.get("sha256", ""))
        if not re.fullmatch(r"[0-9a-f]{64}", expected_sha256):
            raise ValueError(f"Invalid reference checksum for {record.reference_asset}")
        if record.reference_asset not in self._images:
            payload = path.read_bytes()
            if hashlib.sha256(payload).hexdigest() != expected_sha256:
                raise ValueError(f"Reference checksum mismatch: {path}")
            with Image.open(path) as loaded:
                self._images[record.reference_asset] = loaded.convert("RGB")
        return self._images[record.reference_asset], expected_sha256


def write_tsv(path: Path, fieldnames: list[str], rows: Iterable[dict[str, object]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(
        "w", encoding="utf-8", newline="", dir=path.parent, delete=False
    ) as stream:
        writer = csv.DictWriter(stream, fieldnames=fieldnames, delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
        temporary = Path(stream.name)
    temporary.replace(path)


def write_inventory(path: Path, inventory: list[TextureInventoryRecord]) -> None:
    fields = list(TextureInventoryRecord.__dataclass_fields__)
    write_tsv(path, fields, (asdict(record) for record in inventory))


def _git_commit(path: Path) -> str:
    import subprocess

    try:
        result = subprocess.run(
            ["git", "-C", str(path), "rev-parse", "HEAD"],
            check=True,
            capture_output=True,
            text=True,
        )
        return result.stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


class StableMaterialsLcmGenerator:
    def __init__(
        self,
        stablematerials_root: Path,
        model_cache: Path,
        device: str,
    ) -> None:
        if not (stablematerials_root / "pipeline.py").is_file():
            raise FileNotFoundError(
                f"StableMaterials pipeline.py was not found at {stablematerials_root}. "
                f"Clone {STABLEMATERIALS_GITHUB_URL} at {STABLEMATERIALS_GITHUB_COMMIT}."
            )
        self.pipeline_sha256 = hashlib.sha256(
            (stablematerials_root / "pipeline.py").read_bytes()
        ).hexdigest()
        if self.pipeline_sha256 != STABLEMATERIALS_PIPELINE_SHA256:
            raise ValueError(
                "StableMaterials pipeline.py checksum does not match the pinned, "
                f"validated revision: {self.pipeline_sha256}"
            )
        commit = _git_commit(stablematerials_root)
        if commit != STABLEMATERIALS_GITHUB_COMMIT:
            print(
                f"warning: StableMaterials checkout is {commit}; validated commit is "
                f"{STABLEMATERIALS_GITHUB_COMMIT}",
                file=sys.stderr,
            )
        os.environ.setdefault("PYTORCH_ENABLE_MPS_FALLBACK", "1")
        os.environ.setdefault("HF_HOME", str(model_cache))
        try:
            import torch
            from diffusers import DiffusionPipeline, LCMScheduler, UNet2DConditionModel
        except ImportError as error:
            raise RuntimeError(
                "StableMaterials dependencies are unavailable. Install "
                "requirements-stablematerials.txt in an isolated environment."
            ) from error

        if device == "auto":
            if torch.cuda.is_available():
                device = "cuda"
            elif torch.backends.mps.is_available():
                device = "mps"
            else:
                device = "cpu"
        self.device = device
        self._torch = torch
        # StableMaterials' multi-map VAE overflows to non-finite values in
        # float16 on Apple MPS. Keep CUDA on fp16, but use fp32 for MPS/CPU.
        dtype = torch.float16 if device == "cuda" else torch.float32
        cache_dir = str(model_cache)

        print(f"Loading StableMaterials LCM on {device} ({dtype})...", flush=True)
        unet = UNet2DConditionModel.from_pretrained(
            MODEL_ID,
            revision=MODEL_REVISION,
            subfolder="unet_lcm",
            torch_dtype=dtype,
            cache_dir=cache_dir,
        )
        pipe = DiffusionPipeline.from_pretrained(
            MODEL_ID,
            revision=MODEL_REVISION,
            custom_pipeline=str(stablematerials_root),
            trust_remote_code=True,
            unet=unet,
            torch_dtype=dtype,
            cache_dir=cache_dir,
        )
        pipe.scheduler = LCMScheduler.from_config(pipe.scheduler.config)
        pipe.enable_attention_slicing()
        pipe.enable_vae_slicing()
        pipe.to(device)
        self.pipe = pipe
        self.identity = (
            f"StableMaterials-LCM:{MODEL_REVISION}:github-{STABLEMATERIALS_GITHUB_COMMIT}:"
            f"pipeline-{self.pipeline_sha256[:16]}:recipe-{RECIPE_VERSION}:"
            f"backend-{device}-{str(dtype).removeprefix('torch.')}"
        )

    def generate(
        self,
        source: Image.Image,
        reference: Image.Image,
        reference_weight: float,
        seed: int,
        steps: int,
        guidance_scale: float,
        tileable: bool,
    ) -> dict[str, Image.Image]:
        torch = self._torch
        torch.manual_seed(seed)
        if self.device == "mps":
            torch.mps.manual_seed(seed)
        elif self.device == "cuda":
            torch.cuda.manual_seed_all(seed)

        def image_embedding(image: Image.Image):
            inputs = self.pipe.processor(images=image.convert("RGB"), return_tensors="pt")
            pixel_values = inputs["pixel_values"].to(
                device=self.device,
                dtype=self.pipe.vision_encoder.dtype,
            )
            return self.pipe.vision_encoder(pixel_values=pixel_values).image_embeds

        with torch.no_grad():
            source_embedding = image_embedding(source)
            reference_embedding = image_embedding(reference)
            source_magnitude = torch.linalg.vector_norm(source_embedding, dim=-1, keepdim=True)
            reference_magnitude = torch.linalg.vector_norm(
                reference_embedding, dim=-1, keepdim=True
            )
            source_unit = source_embedding / source_magnitude.clamp_min(1e-6)
            reference_unit = reference_embedding / reference_magnitude.clamp_min(1e-6)
            blended_unit = (
                source_unit * (1.0 - reference_weight)
                + reference_unit * reference_weight
            )
            blended_unit = blended_unit / torch.linalg.vector_norm(
                blended_unit, dim=-1, keepdim=True
            ).clamp_min(1e-6)
            blended_magnitude = (
                source_magnitude * (1.0 - reference_weight)
                + reference_magnitude * reference_weight
            )
            prompt_embeds = (blended_unit * blended_magnitude).unsqueeze(1)
        generator = torch.Generator(device="cpu").manual_seed(seed)
        result = self.pipe(
            prompt=None,
            prompt_embeds=prompt_embeds,
            guidance_scale=guidance_scale,
            tileable=tileable,
            num_images_per_prompt=1,
            num_inference_steps=steps,
            generator=generator,
            output_type="pt",
        ).images[0]

        def tensor_image(value, mode: str) -> Image.Image:
            import numpy as np

            tensor = value.detach().to(dtype=torch.float32, device="cpu")
            if not bool(torch.isfinite(tensor).all()):
                raise FloatingPointError(
                    "StableMaterials emitted non-finite map values; use a stable precision/backend"
                )
            array = tensor.clamp(0.0, 1.0).numpy()
            if array.shape[0] == 1:
                encoded = np.rint(array[0] * 255.0).astype(np.uint8)
            else:
                encoded = np.rint(array.transpose(1, 2, 0) * 255.0).astype(np.uint8)
            return Image.fromarray(encoded, mode=mode)

        maps = {
            "basecolor": tensor_image(result.basecolor, "RGB"),
            "normal": tensor_image(result.normal, "RGB"),
            "height": tensor_image(result.height, "L"),
            "roughness": tensor_image(result.roughness, "L"),
            "metallic": tensor_image(result.metallic, "L"),
        }
        if self.device == "mps":
            torch.mps.empty_cache()
        elif self.device == "cuda":
            torch.cuda.empty_cache()
        return maps


def seed_for(record: TextureInventoryRecord, global_seed: int) -> int:
    digest = hashlib.sha256(
        f"{record.source_sha256}:{global_seed}".encode("ascii")
    ).digest()
    return int.from_bytes(digest[:8], "little") & 0x7FFFFFFF


def _sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _resolve_source_path(source_path: str) -> Path:
    path = Path(source_path)
    return path if path.is_absolute() else PROJECT_ROOT / path


def _live_source_matches(source_path: str, expected_sha256: str) -> bool:
    try:
        return _sha256_file(_resolve_source_path(source_path)) == expected_sha256
    except OSError:
        return False


def metadata_matches(
    path: Path,
    record: TextureInventoryRecord,
    generator: MaterialGenerator,
    global_seed: int,
    reference_sha256: str,
) -> bool:
    # Resume must prove that the extracted source still matches the inventory.
    # Comparing metadata to a stale recorded hash would otherwise allow an old
    # generated set to survive a changed or replaced retail texture.
    if not _live_source_matches(record.source_path, record.source_sha256):
        return False
    try:
        metadata = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return False
    settings_match = (
        metadata.get("source_sha256") == record.source_sha256
        and metadata.get("source_width") == record.width
        and metadata.get("source_height") == record.height
        and metadata.get("recipe_version") == RECIPE_VERSION
        and metadata.get("generator") == generator.identity
        and metadata.get("pipeline_sha256") == getattr(generator, "pipeline_sha256", "")
        and metadata.get("model_revision") == MODEL_REVISION
        and metadata.get("material_type") == record.material_type
        and metadata.get("generation_profile") == record.generation_profile
        and metadata.get("reference_asset") == record.reference_asset
        and metadata.get("reference_sha256") == reference_sha256
        and metadata.get("reference_weight") == record.reference_weight
        and metadata.get("seed") == seed_for(record, global_seed)
        and metadata.get("steps") == record.steps
        and metadata.get("guidance_scale") == record.guidance_scale
        and metadata.get("tileable") == record.tileable
        and metadata.get("roughness_min") == record.roughness_min
        and metadata.get("roughness_max") == record.roughness_max
        and metadata.get("metallic_policy") == record.metallic_policy
        and metadata.get("height_strength") == record.height_strength
        and metadata.get("width") == OUTPUT_RESOLUTION
        and metadata.get("height") == OUTPUT_RESOLUTION
    )
    if not settings_match:
        return False
    for file_field, digest_field, expected_mode in (
        ("basecolor_file", "basecolor_sha256", "RGBA"),
        ("normal_file", "normal_sha256", "RGB"),
        ("properties_file", "properties_sha256", "RGB"),
    ):
        relative = Path(str(metadata.get(file_field, "")))
        if relative.is_absolute() or ".." in relative.parts:
            return False
        image_path = path.parent.parent / relative
        try:
            if _sha256_file(image_path) != metadata.get(digest_field):
                return False
            with Image.open(image_path) as image:
                if image.size != (OUTPUT_RESOLUTION, OUTPUT_RESOLUTION) or image.mode != expected_mode:
                    return False
                image.verify()
        except OSError:
            return False
    return True


def _renormalize_normal_map(image: Image.Image) -> Image.Image:
    import numpy as np

    encoded = np.asarray(image.convert("RGB"), dtype=np.float32)
    vectors = encoded / 127.5 - 1.0
    lengths = np.linalg.norm(vectors, axis=2, keepdims=True)
    vectors = vectors / np.maximum(lengths, 1.0e-6)
    return Image.fromarray(
        np.clip(np.rint((vectors + 1.0) * 127.5), 0, 255).astype(np.uint8),
        mode="RGB",
    )


def generate_record(
    record: TextureInventoryRecord,
    output_root: Path,
    generator: MaterialGenerator,
    reference: Image.Image,
    reference_sha256: str,
    global_seed: int,
) -> GeneratedRecord:
    source_path = _resolve_source_path(record.source_path)
    if _sha256_file(source_path) != record.source_sha256:
        raise ValueError(f"Extracted source checksum changed: {source_path}")
    source, _frames, _alpha = load_source_texture(source_path)
    seed = seed_for(record, global_seed)
    maps = generator.generate(
        source,
        reference,
        record.reference_weight,
        seed,
        record.steps,
        record.guidance_scale,
        record.tileable,
    )
    required_maps = {"basecolor", "normal", "height", "roughness", "metallic"}
    if set(maps) != required_maps:
        raise ValueError(f"StableMaterials returned unexpected maps: {sorted(maps)}")
    size = (OUTPUT_RESOLUTION, OUTPUT_RESOLUTION)
    resized = {
        name: image.resize(size, Image.Resampling.LANCZOS) if image.size != size else image
        for name, image in maps.items()
    }
    resized["normal"] = _renormalize_normal_map(resized["normal"])

    # StableMaterials emits OpenGL (+Y) tangent normals. Unreal consumes -Y.
    red, green, blue = resized["normal"].convert("RGB").split()
    unreal_normal = Image.merge("RGB", (red, ImageOps.invert(green), blue))
    roughness_span = record.roughness_max - record.roughness_min
    roughness = resized["roughness"].convert("L").point(
        lambda value: round(
            (record.roughness_min + (value / 255.0) * roughness_span) * 255.0
        )
    )
    generated_metallic = resized["metallic"].convert("L")
    if record.metallic_policy == "zero":
        metallic = Image.new("L", size, 0)
    elif record.metallic_policy == "one":
        metallic = Image.new("L", size, 255)
    elif record.metallic_policy == "binary_transition":
        metallic = generated_metallic.point(
            lambda value: 0
            if value <= 96
            else (255 if value >= 160 else round((value - 96) * 255 / 64))
        )
    else:
        metallic = generated_metallic
    height = resized["height"].convert("L").point(
        lambda value: max(
            0, min(255, round(128 + (value - 128) * record.height_strength))
        )
    )
    properties = Image.merge(
        "RGB",
        (roughness, metallic, height),
    )

    material_dir = output_root / record.material_id
    generated_basecolor = resized["basecolor"].convert("RGBA")
    generated_basecolor.putalpha(
        source.resize(size, Image.Resampling.LANCZOS).getchannel("A")
    )
    atomic_save_image(generated_basecolor, material_dir / "basecolor.tga", format="TGA")
    atomic_save_image(unreal_normal, material_dir / "normal.tga", format="TGA")
    atomic_save_image(properties, material_dir / "properties.tga", format="TGA")

    basecolor_path = material_dir / "basecolor.tga"
    normal_path = material_dir / "normal.tga"
    properties_path = material_dir / "properties.tga"

    generated = GeneratedRecord(
        logical_name=record.logical_name,
        material_id=record.material_id,
        source_sha256=record.source_sha256,
        source_width=record.width,
        source_height=record.height,
        width=OUTPUT_RESOLUTION,
        height=OUTPUT_RESOLUTION,
        material_type=record.material_type,
        generation_profile=record.generation_profile,
        reference_provider=POLY_HAVEN_PROVIDER,
        reference_asset=record.reference_asset,
        reference_sha256=reference_sha256,
        reference_weight=record.reference_weight,
        roughness_min=record.roughness_min,
        roughness_max=record.roughness_max,
        metallic_policy=record.metallic_policy,
        height_strength=record.height_strength,
        basecolor_file=f"{record.material_id}/basecolor.tga",
        normal_file=f"{record.material_id}/normal.tga",
        properties_file=f"{record.material_id}/properties.tga",
        basecolor_sha256=_sha256_file(basecolor_path),
        normal_sha256=_sha256_file(normal_path),
        properties_sha256=_sha256_file(properties_path),
        recipe_version=RECIPE_VERSION,
        generator=generator.identity,
        pipeline_sha256=str(getattr(generator, "pipeline_sha256", "")),
        model_revision=MODEL_REVISION,
        seed=seed,
        steps=record.steps,
        guidance_scale=record.guidance_scale,
        tileable=record.tileable,
    )
    atomic_write_text(
        material_dir / "metadata.json",
        json.dumps(asdict(generated), indent=2, sort_keys=True) + "\n",
    )
    return generated


def _eligible_inventory_rows(output_root: Path) -> dict[str, dict[str, str]] | None:
    path = output_root / "inventory.tsv"
    if not path.is_file():
        return None
    with path.open("r", encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream, delimiter="\t")
        return {
            normalize_logical_name(row["logical_name"]): row
            for row in reader
            if row.get("eligible", "").lower() == "true"
        }


def _validated_output_path(output_root: Path, material_id: str, value: str) -> Path:
    relative = Path(value)
    if (
        relative.is_absolute()
        or ".." in relative.parts
        or len(relative.parts) != 2
        or relative.parts[0] != material_id
    ):
        raise ValueError(f"unsafe generated-map path: {value}")
    resolved = (output_root / relative).resolve()
    if output_root.resolve() not in resolved.parents:
        raise ValueError(f"generated-map path escapes output root: {value}")
    return resolved


def scan_generated_metadata(
    output_root: Path,
    reference_root: Path = DEFAULT_REFERENCE_ROOT,
    expected_pipeline_sha256: str = STABLEMATERIALS_PIPELINE_SHA256,
) -> tuple[list[GeneratedRecord], list[str]]:
    records: list[GeneratedRecord] = []
    errors: list[str] = []
    eligible = _eligible_inventory_rows(output_root)
    if eligible is None:
        return [], ["inventory.tsv: current texture inventory is missing"]
    metadata_paths = sorted(output_root.glob("*/metadata.json"))
    reference_library: ReferenceLibrary | None = None
    logical_names: set[str] = set()
    material_ids: set[str] = set()
    for metadata_path in metadata_paths:
        try:
            payload = json.loads(metadata_path.read_text(encoding="utf-8"))
            record = GeneratedRecord(**payload)
            if record.logical_name != normalize_logical_name(record.logical_name):
                raise ValueError("logical name is not normalized")
            if record.material_id != material_id_for(record.logical_name):
                raise ValueError("material id does not match logical name")
            if metadata_path.parent.name != record.material_id:
                raise ValueError("metadata directory does not match material id")
            inventory_row = eligible.get(record.logical_name)
            if inventory_row is None:
                # Obsolete outputs are intentionally omitted. Keeping their files is
                # harmless, while treating them as fatal would prevent a newly
                # tightened classification from publishing the remaining valid set.
                continue
            inventory_source_path = inventory_row.get("source_path", "")
            inventory_source_sha256 = inventory_row.get("source_sha256", "")
            if not inventory_source_path or not _live_source_matches(
                inventory_source_path,
                inventory_source_sha256,
            ):
                raise ValueError(
                    "extracted source checksum changed: "
                    f"{_resolve_source_path(inventory_source_path)}"
                )
            if record.recipe_version != RECIPE_VERSION:
                raise ValueError("output recipe is stale")
            if record.model_revision != MODEL_REVISION:
                raise ValueError("model revision is stale")
            if record.pipeline_sha256 != expected_pipeline_sha256:
                raise ValueError("pipeline checksum is stale")
            if record.reference_provider != POLY_HAVEN_PROVIDER:
                raise ValueError("reference provider is stale")
            if record.width != OUTPUT_RESOLUTION or record.height != OUTPUT_RESOLUTION:
                raise ValueError("generated dimensions are not the native 512 square")
            for field in (
                "source_sha256",
                "material_id",
                "material_type",
                "generation_profile",
                "reference_asset",
                "metallic_policy",
            ):
                if str(getattr(record, field)) != inventory_row.get(field):
                    raise ValueError(f"current inventory disagrees on {field}")
            for record_field, inventory_field in (
                ("source_width", "width"),
                ("source_height", "height"),
                ("steps", "steps"),
            ):
                if int(getattr(record, record_field)) != int(inventory_row[inventory_field]):
                    raise ValueError(f"current inventory disagrees on {inventory_field}")
            for field in (
                "reference_weight",
                "guidance_scale",
                "roughness_min",
                "roughness_max",
                "height_strength",
            ):
                if float(getattr(record, field)) != float(inventory_row[field]):
                    raise ValueError(f"current inventory disagrees on {field}")
            inventory_tileable = inventory_row.get("tileable", "").lower()
            if inventory_tileable not in {"true", "false"} or record.tileable != (
                inventory_tileable == "true"
            ):
                raise ValueError("current inventory disagrees on tileable")
            if reference_library is None:
                reference_library = ReferenceLibrary(reference_root)
            _reference, current_reference_sha256 = reference_library.get(record)
            if record.reference_sha256 != current_reference_sha256:
                raise ValueError("reference checksum is stale")
            if record.logical_name in logical_names:
                raise ValueError("duplicate logical name")
            if record.material_id in material_ids:
                raise ValueError("duplicate material id")
            for relative, expected_sha256, expected_mode in (
                (record.basecolor_file, record.basecolor_sha256, "RGBA"),
                (record.normal_file, record.normal_sha256, "RGB"),
                (record.properties_file, record.properties_sha256, "RGB"),
            ):
                path = _validated_output_path(output_root, record.material_id, relative)
                if _sha256_file(path) != expected_sha256:
                    raise ValueError(f"checksum mismatch: {relative}")
                with Image.open(path) as image:
                    if image.size != (record.width, record.height):
                        raise ValueError(f"dimension mismatch: {relative}")
                    if image.mode != expected_mode:
                        raise ValueError(f"mode mismatch: {relative}")
                    image.verify()
            logical_names.add(record.logical_name)
            material_ids.add(record.material_id)
            records.append(record)
        except (OSError, ValueError, json.JSONDecodeError, TypeError, KeyError) as error:
            errors.append(f"{metadata_path.relative_to(output_root)}: {error}")
    return sorted(records, key=lambda item: item.logical_name), errors


def read_generated_metadata(
    output_root: Path,
    reference_root: Path = DEFAULT_REFERENCE_ROOT,
    expected_pipeline_sha256: str = STABLEMATERIALS_PIPELINE_SHA256,
) -> list[GeneratedRecord]:
    records, _errors = scan_generated_metadata(
        output_root, reference_root, expected_pipeline_sha256
    )
    return records


def write_runtime_manifest(
    output_root: Path,
    reference_root: Path = DEFAULT_REFERENCE_ROOT,
    expected_pipeline_sha256: str = STABLEMATERIALS_PIPELINE_SHA256,
) -> list[GeneratedRecord]:
    records, errors = scan_generated_metadata(
        output_root, reference_root, expected_pipeline_sha256
    )
    if errors:
        raise ValueError("Cannot publish runtime manifest:\n" + "\n".join(errors))
    fields = list(GeneratedRecord.__dataclass_fields__)
    write_tsv(
        output_root / "runtime_manifest.tsv",
        fields,
        (asdict(record) for record in records),
    )
    return records


def verify_outputs(
    output_root: Path,
    reference_root: Path = DEFAULT_REFERENCE_ROOT,
    expected_pipeline_sha256: str = STABLEMATERIALS_PIPELINE_SHA256,
) -> tuple[int, list[str]]:
    records, errors = scan_generated_metadata(
        output_root, reference_root, expected_pipeline_sha256
    )
    if not errors:
        fields = list(GeneratedRecord.__dataclass_fields__)
        write_tsv(
            output_root / "runtime_manifest.tsv",
            fields,
            (asdict(record) for record in records),
        )
    return len(records), errors


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--extraction-root", type=Path, default=DEFAULT_EXTRACTION_ROOT)
    parser.add_argument("--reversed-root", type=Path, default=DEFAULT_REVERSED_ROOT)
    parser.add_argument("--output-root", type=Path, default=DEFAULT_OUTPUT_ROOT)
    parser.add_argument("--profiles", type=Path, default=DEFAULT_PROFILES_PATH)
    parser.add_argument("--overrides", type=Path, default=DEFAULT_OVERRIDES_PATH)
    parser.add_argument("--reference-root", type=Path, default=DEFAULT_REFERENCE_ROOT)
    parser.add_argument("--scope", choices=("world", "all"), default="all")
    parser.add_argument("--include-non-surfaces", action="store_true")
    subparsers = parser.add_subparsers(dest="command", required=True)

    subparsers.add_parser(
        "references",
        help="Download checksummed real-world Poly Haven conditioning/calibration maps",
    )
    subparsers.add_parser("inventory", help="Audit and extract canonical texture metadata")

    generate = subparsers.add_parser("generate", help="Run the resumable StableMaterials LCM pass")
    generate.add_argument("--stablematerials-root", type=Path, default=DEFAULT_STABLEMATERIALS_ROOT)
    generate.add_argument("--model-cache", type=Path, default=DEFAULT_MODEL_CACHE)
    generate.add_argument("--device", choices=("auto", "mps", "cuda", "cpu"), default="auto")
    generate.add_argument("--seed", type=int, default=240609293)
    generate.add_argument("--limit", type=int, default=0, help="Generate at most N eligible maps")
    generate.add_argument("--texture", action="append", default=[], help="Only generate this logical name")
    generate.add_argument("--no-resume", action="store_true")

    subparsers.add_parser(
        "verify", help="Validate generated maps and rebuild runtime_manifest.tsv"
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    args = make_parser().parse_args(argv)
    if args.command == "references":
        manifest = download_reference_assets(
            args.profiles.resolve(),
            args.reference_root.resolve(),
        )
        assets = manifest.get("assets", {})
        profiles = manifest.get("profiles", {})
        print(f"reference_assets={len(assets) if isinstance(assets, dict) else 0}")
        print(f"reference_profiles={len(profiles) if isinstance(profiles, dict) else 0}")
        print("reference_credit=Powered by Poly Haven")
        return 0

    output_root = args.output_root.resolve()
    if args.command == "verify":
        count, errors = verify_outputs(
            output_root,
            args.reference_root.resolve(),
        )
        print(f"verified_materials={count}")
        for error in errors:
            print(f"error: {error}", file=sys.stderr)
        return 1 if errors else 0

    inventory = build_inventory(
        args.extraction_root.resolve(),
        args.reversed_root.resolve(),
        args.profiles.resolve(),
        args.overrides.resolve(),
        args.scope,
        args.include_non_surfaces,
    )
    write_inventory(output_root / "inventory.tsv", inventory)
    eligible = [record for record in inventory if record.eligible]
    skipped_by_reason: dict[str, int] = defaultdict(int)
    for record in inventory:
        if not record.eligible:
            skipped_by_reason[record.skip_reason] += 1
    print(f"inventoried_textures={len(inventory)}")
    print(f"eligible_textures={len(eligible)}")
    type_counts: dict[str, int] = defaultdict(int)
    for record in inventory:
        type_counts[record.material_type] += 1
    for material_type, count in sorted(type_counts.items()):
        print(f"material_type_{material_type}={count}")
    for reason, count in sorted(skipped_by_reason.items()):
        print(f"skipped_{reason}={count}")
    if args.command == "inventory":
        return 0

    requested = {normalize_logical_name(value) for value in args.texture}
    if requested:
        eligible = [record for record in eligible if record.logical_name in requested]
        missing = requested - {record.logical_name for record in eligible}
        if missing:
            print(f"warning: requested textures not eligible/found: {sorted(missing)}", file=sys.stderr)
    if args.limit > 0:
        eligible = eligible[: args.limit]
    if not eligible:
        write_runtime_manifest(
            output_root,
            args.reference_root.resolve(),
        )
        print("No eligible textures selected.")
        return 0

    reference_library = ReferenceLibrary(args.reference_root.resolve())
    generator = StableMaterialsLcmGenerator(
        args.stablematerials_root.resolve(),
        args.model_cache.resolve(),
        args.device,
    )
    failures: list[dict[str, str]] = []
    generated_now = 0
    resumed = 0
    started = time.monotonic()
    total = len(eligible)
    for index, record in enumerate(eligible, start=1):
        metadata_path = output_root / record.material_id / "metadata.json"
        try:
            reference, reference_sha256 = reference_library.get(record)
        except (OSError, ValueError, json.JSONDecodeError) as error:
            failures.append({"logical_name": record.logical_name, "error": repr(error)})
            print(f"[{index}/{total}] failed reference: {error!r}", file=sys.stderr, flush=True)
            continue
        if not args.no_resume and metadata_matches(
            metadata_path,
            record,
            generator,
            args.seed,
            reference_sha256,
        ):
            resumed += 1
            print(f"[{index}/{total}] resume {record.logical_name}", flush=True)
            continue
        item_started = time.monotonic()
        print(f"[{index}/{total}] generate {record.logical_name}", flush=True)
        try:
            generate_record(
                record,
                output_root,
                generator,
                reference,
                reference_sha256,
                args.seed,
            )
            generated_now += 1
            print(f"  completed_seconds={time.monotonic() - item_started:.2f}", flush=True)
        except Exception as error:  # Continue the batch and retain a complete report.
            failures.append({"logical_name": record.logical_name, "error": repr(error)})
            print(f"  failed: {error!r}", file=sys.stderr, flush=True)
    records = write_runtime_manifest(
        output_root,
        args.reference_root.resolve(),
        generator.pipeline_sha256,
    )
    atomic_write_text(
        output_root / "generation_report.json",
        json.dumps(
            {
                "manifest_version": MANIFEST_VERSION,
                "generator": generator.identity,
                "selected": total,
                "generated_now": generated_now,
                "resumed": resumed,
                "manifest_materials": len(records),
                "failures": failures,
                "elapsed_seconds": time.monotonic() - started,
            },
            indent=2,
            sort_keys=True,
        )
        + "\n",
    )
    print(f"manifest_materials={len(records)}")
    print(f"generated_now={generated_now}")
    print(f"resumed={resumed}")
    print(f"failures={len(failures)}")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
