from __future__ import annotations

import hashlib
import importlib.util
import json
import struct
import sys
from dataclasses import replace
from pathlib import Path

import pytest
from PIL import Image


SCRIPT = Path(__file__).resolve().parents[1] / "stablematerials_redfaction.py"
SPEC = importlib.util.spec_from_file_location("stablematerials_redfaction", SCRIPT)
assert SPEC and SPEC.loader
MODULE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = MODULE
SPEC.loader.exec_module(MODULE)


REFERENCE_SHA256 = "e" * 64


def make_reference_library(tmp_path: Path) -> tuple[Path, Image.Image, str]:
    root = tmp_path / "refs"
    image_path = root / "assets" / "corrugated_iron_02" / "diffuse.jpg"
    image_path.parent.mkdir(parents=True)
    image = Image.new("RGB", (3, 3), (1, 2, 3))
    image.save(image_path)
    digest = hashlib.sha256(image_path.read_bytes()).hexdigest()
    manifest = {
        "schema_version": 1,
        "provider": MODULE.POLY_HAVEN_PROVIDER,
        "profiles": {
            "metal_bare": {
                "asset_id": "corrugated_iron_02",
                "reference_weight": 0.3,
            }
        },
        "assets": {
            "corrugated_iron_02": {
                "maps": {
                    "diffuse": {
                        "file": "assets/corrugated_iron_02/diffuse.jpg",
                        "sha256": digest,
                    }
                }
            }
        },
    }
    (root / "reference_manifest.json").write_text(json.dumps(manifest))
    return root, image, digest


class FakeGenerator:
    identity = "test-generator"
    pipeline_sha256 = "f" * 64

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
        assert reference.size == (3, 3)
        assert reference_weight == 0.3
        size = (8, 8)
        return {
            "basecolor": Image.new("RGB", size, (12, 34, 56)),
            "normal": Image.new("RGB", size, (128, 64, 255)),
            "height": Image.new("L", size, 100),
            "roughness": Image.new("L", size, 150),
            "metallic": Image.new("L", size, 200),
        }


def make_record(
    source: Path,
    logical_name: str = "wall.tga",
    material_type: str = "bare_metal",
    generation_profile: str = "metal_bare",
) -> object:
    return MODULE.TextureInventoryRecord(
        logical_name=logical_name,
        material_id=MODULE.material_id_for(logical_name),
        archive="maps4.vpp",
        source_path=str(source),
        source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
        width=4,
        height=2,
        has_alpha=False,
        frame_count=1,
        animated=False,
        usage="world",
        surface_role="seamless_surface",
        rf_material="metal",
        material_type=material_type,
        generation_profile=generation_profile,
        reference_asset="corrugated_iron_02",
        reference_weight=0.3,
        classification_source="test",
        confidence="high",
        steps=4,
        guidance_scale=10.0,
        tileable=True,
        roughness_min=0.0,
        roughness_max=1.0,
        metallic_policy="generated",
        height_strength=1.0,
        eligible=True,
        skip_reason="",
    )


def make_override(
    logical_name: str = "wall.tga",
    source_sha256: str = "a" * 64,
) -> dict[str, str]:
    return {
        "logical_name": logical_name,
        "archive": "maps4.vpp",
        "source_sha256": source_sha256,
        "decision": "review_pending",
        "material_type": "constructed_solid",
        "generation_profile": "generic_world_surface",
        "surface_role": "review_pending",
        "appearance_policy": "source_preserving",
        "evidence": "test_review",
        "reviewer_note": "Keep fail-closed until UV use is verified.",
    }


def write_overrides(path: Path, rows: list[dict[str, str]]) -> None:
    path.write_text(json.dumps({"schema_version": 1, "overrides": rows}))


def test_material_id_is_stable_and_collision_resistant() -> None:
    assert MODULE.material_id_for("MTL/Test.tga") == MODULE.material_id_for("test.tga")
    assert MODULE.material_id_for("test.tga") != MODULE.material_id_for("test.vbm")
    assert MODULE.material_id_for("A B.tga").startswith("a_b__")


def test_vbm_first_frame_decodes_rf_4444(tmp_path: Path) -> None:
    path = tmp_path / "fixture.vbm"
    header = struct.pack("<8I", MODULE.VBM_SIGNATURE, 1, 2, 1, 1, 15, 1, 0)
    path.write_bytes(header + struct.pack("<2H", 0xF00F, 0xFF00))
    image, frames, fps = MODULE.decode_vbm_first_frame(path)
    assert image.size == (2, 1)
    assert frames == 1
    assert fps == 15.0
    assert list(image.getdata()) == [(0, 0, 255, 255), (255, 0, 0, 255)]


def test_archive_selection_matches_later_sorted_archive_override(tmp_path: Path) -> None:
    first = MODULE.ExtractionRecord("maps1.vpp", 0, "wall.tga", "1", tmp_path / "1")
    last = MODULE.ExtractionRecord("maps4.vpp", 0, "wall.tga", "4", tmp_path / "4")
    selected = MODULE.choose_runtime_sources([last, first])
    assert selected["wall.tga"] == last


def test_texture_review_registry_rejects_duplicate_case_insensitive_names(
    tmp_path: Path,
) -> None:
    path = tmp_path / "overrides.json"
    write_overrides(path, [make_override("wall.tga"), make_override("WALL.TGA")])
    profiles = MODULE.load_profiles(MODULE.DEFAULT_PROFILES_PATH)
    with pytest.raises(ValueError, match="Duplicate case-insensitive"):
        MODULE.load_texture_review_overrides(path, profiles)


def test_texture_review_registry_rejects_unknown_and_unsafe_policies(
    tmp_path: Path,
) -> None:
    profiles = MODULE.load_profiles(MODULE.DEFAULT_PROFILES_PATH)
    path = tmp_path / "overrides.json"
    unknown = make_override()
    unknown["appearance_policy"] = "magic_replacement"
    write_overrides(path, [unknown])
    with pytest.raises(ValueError, match="unknown appearance policy"):
        MODULE.load_texture_review_overrides(path, profiles)

    unsafe = make_override()
    unsafe.update(
        decision="classified",
        surface_role="authored_surface",
        appearance_policy="authored_specialized",
    )
    write_overrides(path, [unsafe])
    with pytest.raises(ValueError, match="unsafe role/profile"):
        MODULE.load_texture_review_overrides(path, profiles)


def test_texture_review_registry_is_source_pinned_and_pending_fails_closed(
    tmp_path: Path,
) -> None:
    extraction_root = tmp_path / "extracted"
    extraction_root.mkdir()
    source = extraction_root / "wall.tga"
    Image.new("RGBA", (4, 2), (10, 20, 30, 255)).save(source)
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    (extraction_root / "extraction_manifest.tsv").write_text(
        "archive\tentry_index\tlogical_name\tsha256\textracted_path\n"
        f"maps4.vpp\t0\twall.tga\t{digest}\twall.tga\n"
    )
    reversed_root = tmp_path / "reversed"
    summary = reversed_root / "level" / "summary.txt"
    summary.parent.mkdir(parents=True)
    summary.write_text("texture=wall.tga\n")
    overrides_path = tmp_path / "overrides.json"
    write_overrides(overrides_path, [make_override(source_sha256=digest)])

    inventory = MODULE.build_inventory(
        extraction_root,
        reversed_root,
        MODULE.DEFAULT_PROFILES_PATH,
        overrides_path,
        "all",
        True,
    )
    assert len(inventory) == 1
    assert inventory[0].surface_role == "review_pending"
    assert inventory[0].classification_source == "test_review"
    assert inventory[0].eligible is False
    assert inventory[0].skip_reason == "surface_role:review_pending"

    stale = make_override(source_sha256="0" * 64)
    write_overrides(overrides_path, [stale])
    with pytest.raises(ValueError, match="source hash changed"):
        MODULE.build_inventory(
            extraction_root,
            reversed_root,
            MODULE.DEFAULT_PROFILES_PATH,
            overrides_path,
            "all",
            False,
        )


def test_generation_packs_properties_and_converts_normal(tmp_path: Path) -> None:
    source = tmp_path / "source.tga"
    Image.new("RGBA", (4, 2), (10, 20, 30, 255)).save(source)
    record = make_record(source)
    generated = MODULE.generate_record(
        record,
        tmp_path / "out",
        FakeGenerator(),
        Image.new("RGB", (3, 3), (90, 80, 70)),
        REFERENCE_SHA256,
        1,
    )
    with Image.open(tmp_path / "out" / generated.normal_file) as normal:
        assert normal.size == (MODULE.OUTPUT_RESOLUTION, MODULE.OUTPUT_RESOLUTION)
        pixel = normal.convert("RGB").getpixel((0, 0))
        assert pixel[0] in range(127, 130)
        assert pixel[1] > 175
        assert pixel[2] > 235
    with Image.open(tmp_path / "out" / generated.properties_file) as properties:
        assert properties.convert("RGB").getpixel((0, 0)) == (150, 200, 100)
    metadata = json.loads(
        (tmp_path / "out" / record.material_id / "metadata.json").read_text()
    )
    assert metadata["logical_name"] == "wall.tga"
    assert metadata["source_width"] == 4
    assert metadata["width"] == MODULE.OUTPUT_RESOLUTION
    assert metadata["reference_sha256"] == REFERENCE_SHA256
    assert MODULE.metadata_matches(
        tmp_path / "out" / record.material_id / "metadata.json",
        record,
        FakeGenerator(),
        1,
        REFERENCE_SHA256,
    )


def test_verify_rebuilds_runtime_manifest(tmp_path: Path) -> None:
    source = tmp_path / "source.tga"
    Image.new("RGBA", (4, 2), (10, 20, 30, 255)).save(source)
    record = make_record(source, logical_name="floor.tga")
    output_root = tmp_path / "out"
    MODULE.write_inventory(output_root / "inventory.tsv", [record])
    reference_root, reference, reference_sha256 = make_reference_library(tmp_path)
    MODULE.generate_record(
        record,
        output_root,
        FakeGenerator(),
        reference,
        reference_sha256,
        1,
    )
    count, errors = MODULE.verify_outputs(
        output_root,
        reference_root,
        FakeGenerator.pipeline_sha256,
    )
    assert count == 1
    assert errors == []
    manifest = (output_root / "runtime_manifest.tsv").read_text()
    assert "floor.tga" in manifest


def test_verify_does_not_publish_corrupt_output(tmp_path: Path) -> None:
    source = tmp_path / "source.tga"
    Image.new("RGBA", (4, 2), (10, 20, 30, 255)).save(source)
    record = make_record(source)
    output_root = tmp_path / "out"
    MODULE.write_inventory(output_root / "inventory.tsv", [record])
    reference_root, reference, reference_sha256 = make_reference_library(tmp_path)
    generated = MODULE.generate_record(
        record,
        output_root,
        FakeGenerator(),
        reference,
        reference_sha256,
        1,
    )
    verify_args = (output_root, reference_root, FakeGenerator.pipeline_sha256)
    assert MODULE.verify_outputs(*verify_args)[1] == []
    manifest = output_root / "runtime_manifest.tsv"
    before = manifest.read_bytes()
    (output_root / generated.normal_file).write_bytes(b"corrupt")
    count, errors = MODULE.verify_outputs(*verify_args)
    assert count == 0
    assert any("checksum mismatch" in error for error in errors)
    assert manifest.read_bytes() == before


def test_resume_and_verify_rehash_live_extracted_source(tmp_path: Path) -> None:
    source = tmp_path / "source.tga"
    Image.new("RGBA", (4, 2), (10, 20, 30, 255)).save(source)
    record = make_record(source)
    output_root = tmp_path / "out"
    MODULE.write_inventory(output_root / "inventory.tsv", [record])
    reference_root, reference, reference_sha256 = make_reference_library(tmp_path)
    generated = MODULE.generate_record(
        record,
        output_root,
        FakeGenerator(),
        reference,
        reference_sha256,
        1,
    )
    verify_args = (output_root, reference_root, FakeGenerator.pipeline_sha256)
    assert MODULE.verify_outputs(*verify_args) == (1, [])
    manifest = output_root / "runtime_manifest.tsv"
    before = manifest.read_bytes()

    Image.new("RGBA", (4, 2), (90, 80, 70, 255)).save(source)
    assert not MODULE.metadata_matches(
        output_root / record.material_id / "metadata.json",
        record,
        FakeGenerator(),
        1,
        reference_sha256,
    )
    count, errors = MODULE.verify_outputs(*verify_args)
    assert count == 0
    assert any("extracted source checksum changed" in error for error in errors)
    assert manifest.read_bytes() == before


def test_material_classification_is_conservative_and_finish_aware() -> None:
    assert MODULE.classify_texture("mtl_chrome01.tga", "maps4.vpp", "world", 1)[:2] == (
        "bare_metal",
        "metal_bare",
    )
    assert MODULE.classify_texture("mtl_baserust04.tga", "maps4.vpp", "world", 1)[:2] == (
        "rusted_metal",
        "metal_rusted",
    )
    assert MODULE.classify_texture("mtl_yellwall02.tga", "maps4.vpp", "world", 1)[:2] == (
        "painted_metal",
        "metal_painted",
    )
    assert MODULE.classify_texture("rck_dirt01.tga", "maps4.vpp", "world", 1)[:2] == (
        "dirt_soil",
        "dirt_soil",
    )


def test_semantic_and_specialized_surfaces_do_not_enter_pbr_generation() -> None:
    cases = {
        "mtl_exit_sign01.tga": "asset_uv_atlas",
        "starfield01.tga": "sky_or_atmosphere",
        "snd_sandbag01.tga": "fabric",
        "sld_whiteboard02_a.tga": "asset_uv_atlas",
        "cem_dark_asphalt01.tga": "asphalt",
    }
    for name, profile in cases.items():
        assert MODULE.classify_texture(name, "maps4.vpp", "world", 1)[1] == profile


def test_effect_matching_does_not_consume_physical_or_asset_names() -> None:
    cases = {
        ("elite_chest.tga", "asset"): "skin_flesh",
        ("satelliteputer1.tga", "asset"): "asset_uv_atlas",
        ("cem_stainedyell01.tga", "world"): "concrete",
        ("rck_stainedbrick01.tga", "world"): "masonry",
        ("mtl_supportbeam02.tga", "world"): "metal_painted",
        ("i-beam01.tga", "asset"): "asset_uv_atlas",
    }
    for (name, usage), profile in cases.items():
        result = MODULE.classify_texture(name, "maps4.vpp", usage, 1)
        assert result[1] == profile
        assert result[2] != "filename_effect"

    for name in ("mtl_bluelites01.tga", "mtl_orangelites01.tga"):
        result = MODULE.classify_texture(name, "maps4.vpp", "world", 1)
        assert result[1] == "animated_or_effect"
        assert result[2] == "filename_effect"


def test_ice_and_frost_surfaces_are_specialized_and_disabled() -> None:
    for name in (
        "mtl_merc_icefloor01.tga",
        "rck_co5_frost.tga",
        "rck_icy_flr01.tga",
        "rck_icyco05.tga",
        "rck_icyco06.tga",
    ):
        result = MODULE.classify_texture(name, "maps4.vpp", "world", 1)
        assert result[1] == "ice"
        assert result[4] == "specialized_surface"
    assert MODULE.classify_texture("mtl_admin_office02.tga", "maps4.vpp", "world", 1)[1] == (
        "metal_painted"
    )
    profiles = MODULE.load_profiles(MODULE.DEFAULT_PROFILES_PATH)
    assert profiles["ice"]["enabled"] is False


def test_scan_rejects_stale_inventory_pipeline_and_reference(tmp_path: Path) -> None:
    source = tmp_path / "source.tga"
    Image.new("RGBA", (4, 2), (10, 20, 30, 255)).save(source)
    record = make_record(source)
    output_root = tmp_path / "out"
    MODULE.write_inventory(output_root / "inventory.tsv", [record])
    reference_root, reference, reference_sha256 = make_reference_library(tmp_path)
    MODULE.generate_record(
        record,
        output_root,
        FakeGenerator(),
        reference,
        reference_sha256,
        1,
    )
    assert MODULE.verify_outputs(
        output_root, reference_root, FakeGenerator.pipeline_sha256
    )[1] == []

    MODULE.write_inventory(
        output_root / "inventory.tsv",
        [replace(record, roughness_min=0.25)],
    )
    _count, errors = MODULE.verify_outputs(
        output_root, reference_root, FakeGenerator.pipeline_sha256
    )
    assert any("roughness_min" in error for error in errors)

    MODULE.write_inventory(
        output_root / "inventory.tsv",
        [replace(record, width=5)],
    )
    _count, errors = MODULE.verify_outputs(
        output_root, reference_root, FakeGenerator.pipeline_sha256
    )
    assert any("inventory disagrees on width" in error for error in errors)

    MODULE.write_inventory(output_root / "inventory.tsv", [record])
    _count, errors = MODULE.verify_outputs(
        output_root, reference_root, "0" * 64
    )
    assert any("pipeline checksum is stale" in error for error in errors)

    metadata_path = output_root / record.material_id / "metadata.json"
    metadata = json.loads(metadata_path.read_text())
    metadata["reference_provider"] = "Not Poly Haven"
    metadata_path.write_text(json.dumps(metadata))
    _count, errors = MODULE.verify_outputs(
        output_root, reference_root, FakeGenerator.pipeline_sha256
    )
    assert any("reference provider is stale" in error for error in errors)

    metadata["reference_provider"] = MODULE.POLY_HAVEN_PROVIDER
    metadata["reference_sha256"] = "0" * 64
    metadata_path.write_text(json.dumps(metadata))
    _count, errors = MODULE.verify_outputs(
        output_root, reference_root, FakeGenerator.pipeline_sha256
    )
    assert any("reference checksum is stale" in error for error in errors)

    metadata["reference_sha256"] = reference_sha256
    metadata_path.write_text(json.dumps(metadata))
    manifest_path = reference_root / "reference_manifest.json"
    manifest = json.loads(manifest_path.read_text())
    manifest["provider"] = "Not Poly Haven"
    manifest_path.write_text(json.dumps(manifest))
    _count, errors = MODULE.verify_outputs(
        output_root, reference_root, FakeGenerator.pipeline_sha256
    )
    assert any("Unsupported real-world reference manifest" in error for error in errors)

    manifest["provider"] = MODULE.POLY_HAVEN_PROVIDER
    manifest["assets"]["corrugated_iron_02"]["maps"]["diffuse"]["sha256"] = "0" * 64
    manifest_path.write_text(json.dumps(manifest))
    _count, errors = MODULE.verify_outputs(
        output_root, reference_root, FakeGenerator.pipeline_sha256
    )
    assert any("Reference checksum mismatch" in error for error in errors)


def test_scan_omits_outputs_that_current_inventory_disables(tmp_path: Path) -> None:
    source = tmp_path / "source.tga"
    Image.new("RGBA", (4, 2), (10, 20, 30, 255)).save(source)
    record = make_record(source)
    output_root = tmp_path / "out"
    reference_root, reference, reference_sha256 = make_reference_library(tmp_path)
    MODULE.generate_record(
        record,
        output_root,
        FakeGenerator(),
        reference,
        reference_sha256,
        1,
    )
    MODULE.write_inventory(
        output_root / "inventory.tsv",
        [replace(record, eligible=False, skip_reason="profile_disabled:ice")],
    )
    count, errors = MODULE.verify_outputs(
        output_root, tmp_path / "missing-references", FakeGenerator.pipeline_sha256
    )
    assert count == 0
    assert errors == []
    assert "wall.tga" not in (output_root / "runtime_manifest.tsv").read_text()


def test_image_statistics_preserve_sixteen_bit_data(tmp_path: Path) -> None:
    path = tmp_path / "data.png"
    Image.frombytes("I;16", (2, 1), struct.pack("<2H", 0, 65535)).save(path)
    statistics = MODULE._image_statistics(path)
    assert statistics["p05"] == 0.05
    assert statistics["p95"] == 0.95
    assert statistics["mean"] == 0.5


def test_reference_library_validates_profile_and_checksum(tmp_path: Path) -> None:
    root = tmp_path / "refs"
    image_path = root / "assets" / "corrugated_iron_02" / "diffuse.jpg"
    image_path.parent.mkdir(parents=True)
    Image.new("RGB", (3, 3), (1, 2, 3)).save(image_path)
    digest = hashlib.sha256(image_path.read_bytes()).hexdigest()
    manifest = {
        "schema_version": 1,
        "provider": MODULE.POLY_HAVEN_PROVIDER,
        "profiles": {"metal_bare": {"asset_id": "corrugated_iron_02", "reference_weight": 0.3}},
        "assets": {
            "corrugated_iron_02": {
                "maps": {
                    "diffuse": {
                        "file": "assets/corrugated_iron_02/diffuse.jpg",
                        "sha256": digest,
                    }
                }
            }
        },
    }
    (root / "reference_manifest.json").write_text(json.dumps(manifest))
    source = tmp_path / "source.tga"
    Image.new("RGBA", (4, 2)).save(source)
    image, actual_digest = MODULE.ReferenceLibrary(root).get(make_record(source))
    assert image.size == (3, 3)
    assert actual_digest == digest
