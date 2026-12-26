# Red Faction StableMaterials PBR workflow

This workflow turns eligible Red Faction 1 world textures into complete, mutually aligned PBR sidecar sets for UnrealRed. It does not replace the source files and it does not change the Original graphics pipeline.

The conservative boundary is intentional:

- `Original` always renders the decoded RF TGA/VBM texture and its existing RF-era material behavior.
- `Unreal` uses a generated set only when the logical texture has a complete, valid entry in the cooked PBR library and the active mounted RF texture exactly matches that entry's published source SHA-256 and dimensions. The process-global preview cache is additionally bound to one game-instance install subsystem and one virtual-file mount generation, preventing equal logical names from aliasing across worlds or source epochs. A same-name mod/archive replacement, missing entry, stale entry, or corrupt set falls back as a unit to the existing Unreal lit material; it never mixes arbitrary partial maps and never makes a section disappear. The runtime manifest remains private import provenance, not a shipping dependency.
- Generation is enabled only for opaque textures verified on world geometry and classified with the `seamless_surface` role. Static single-frame VBM is supported; animated/multiframe VBM remains authored. Semantic graphics, one-off objects and trim, unreviewed faces, UI, authored mip images, decals, alpha surfaces, effects, UV atlases, skies, glass, water, ice, flesh, cloth, and emissive lava retain their authored/specialized paths.

The implementation is driven by [`tools/stablematerials_redfaction.py`](../tools/stablematerials_redfaction.py), the material profiles in [`Config/StableMaterialsProfiles.json`](../Config/StableMaterialsProfiles.json), the pinned [StableMaterials code](https://github.com/Joey-Jang/StableMaterials/tree/5d053b336bd89a6b019e19f0603a560e604bba47), and the pinned [`gvecchio/StableMaterials`](https://huggingface.co/gvecchio/StableMaterials) checkpoint revision recorded by the generator.

## 1. Private RF extraction prerequisite

Use a legally acquired Red Faction installation. Keep both extracted retail data and generated derivatives private unless you have separate distribution rights.

The PBR driver does not unpack VPP archives. It consumes an existing private extraction at `extractedvpp/` with this structure:

```text
extractedvpp/
  extraction_manifest.tsv
  maps1.vpp/<files>
  maps2.vpp/<files>
  ...
  tables.vpp/materials.tbl
  ui.vpp/<files>
```

`extraction_manifest.tsv` must contain at least `archive`, `entry_index`, `logical_name`, `sha256`, and `extracted_path`. The manifest hash is the source-identity anchor used by deterministic generation and resume checks. When the same case-insensitive logical name occurs in several archives, inventory follows the RF.i64-verified mount plan: fixed retail order (`maps_en` before `maps1`-`maps4`), then sorted `user_maps/single`, sorted `user_maps/multi`, and finally the configured active mod, with later members replacing earlier members. The first case-insensitive archive basename wins, user-map `.tbl` members are not eligible to replace stock tables, and arbitrary top-level VPPs are not mounted.

The checked-out Dash Faction tree includes `tools/vpp` for Linux and `tools/vpp.exe` for Windows, whose extraction syntax is `vpp -x <archive.vpp>`. Those binaries are not native macOS tools and they do not create UnrealRed's extraction manifest. Consequently, the VPP-to-manifest extraction step used for this workspace is currently a prerequisite, not a supported cross-platform command in this repository. Do not regenerate or overwrite a working `extractedvpp/` tree with those binaries unless you also have a manifest-producing extraction process.

Final workspace snapshot (2026-08-27): 3,918 canonical runtime textures were inventoried from the selected retail extraction; 317 are eligible opaque seamless world surfaces and all 317 have validated runtime material bindings. The complete inventory remains useful even for skipped textures because every row records its usage, surface role, physical category, evidence, confidence, profile, and exact skip reason.

## 2. Generation environment

StableMaterials weights are downloaded from Hugging Face on first use; they are not vendored into UnrealRed. Keep the Python environment and model cache below `.external/`:

```bash
cd "/Volumes/Samsung SSD 970 EVO Plus/UnrealRed"

git clone https://github.com/Joey-Jang/StableMaterials.git .external/StableMaterials
git -C .external/StableMaterials checkout 5d053b336bd89a6b019e19f0603a560e604bba47

python3.11 -m venv .external/stablematerials-venv
source .external/stablematerials-venv/bin/activate
python -m pip install --upgrade pip
python -m pip install -r requirements-stablematerials.txt
```

The driver selects CUDA, Apple MPS, or CPU with `--device auto`; an explicit `--device mps`, `--device cuda`, or `--device cpu` is also accepted. Generation processes one material at a time and enables attention/VAE slicing. On Apple Silicon, allow approximately 10–15 GB of free disk for the LCM checkpoint subset, download/cache overhead, references, and generated files. The currently identified LCM components are about 5.5 GB, while checkpoint/download behavior can require more. An 18 GB unified-memory M3 Pro is a reasonable lower-bound development target, not a throughput guarantee. CPU generation is expected to be much slower.

> Validation status: this pinned environment completed the full 317-material generation and verification pass on the current Apple Silicon host. Other Python, accelerator, or driver combinations should still begin with the one-material smoke command below because cross-backend bit identity is not guaranteed.

## 3. Fetch real-world references

Enabled profiles name a real material reference from [Poly Haven](https://polyhaven.com/), whose assets are [CC0](https://polyhaven.com/license). The downloader uses Poly Haven's public API, fetches a 1K Diffuse JPG and a lossless 1K Roughness PNG for every reference plus lossless Displacement/Metallic PNGs when published, verifies the published digest and byte count, and stores the maps plus provenance below `.external/StableMaterialsReferences/`:

```bash
source .external/stablematerials-venv/bin/activate
python tools/stablematerials_redfaction.py references

# An alternate private cache can be selected, but it must remain on the Samsung volume.
python tools/stablematerials_redfaction.py \
  --reference-root ".external/AlternateStableMaterialsReferences" \
  references
```

The RF source and profile's Diffuse reference are encoded separately, then their pooled CLIP embeddings are blended with the profile's `reference_weight`. Roughness and Displacement supply measured statistics used to calibrate or audit the corresponding profile priors; they are not substituted directly for a generated RF map. This is semantic image conditioning, not spatial image-to-image conversion: the result can preserve material character without preserving every RF texel or UV-space feature. For that reason, generated Base Color is used only with its simultaneously generated maps, and authored signs, decals, controls, masks, and UV atlases are excluded.

The reference cache is reproducible evidence, not a runtime dependency. `reference_manifest.json` records each Poly Haven asset id, source page, author metadata, map URL, MD5/SHA-256, byte size, local file, and channel statistics; `ATTRIBUTION.md` records the human-readable credit. If the reference asset or weight changes, regenerate affected material metadata and sidecars.

```text
.external/StableMaterialsReferences/
  reference_manifest.json
  ATTRIBUTION.md
  assets/<poly-haven-asset-id>/
    diffuse.jpg
    roughness.png
    displacement.png    # when published
    metallic.png        # when published
```

Powered by [Poly Haven](https://polyhaven.com/).

> Validation status: the downloader completed successfully in this workspace on 2026-08-27 for 13 unique Poly Haven assets serving 14 enabled profiles, with every published digest checked. A different checkout should still run the command and inspect `reference_manifest.json` before production generation; missing reference provenance blocks generation rather than silently selecting an unrelated image.

## 4. Inventory every RF texture

Run inventory from the project root. Global options must appear before the subcommand:

```bash
source .external/stablematerials-venv/bin/activate

# Canonical record for every extracted TGA and VBM.
python tools/stablematerials_redfaction.py inventory

# Optional narrower report containing decoded world references only.
python tools/stablematerials_redfaction.py --scope world inventory
```

The default all-texture inventory is written to:

```text
Content/RedFaction/PBR/Generated/inventory.tsv
```

Classification evidence is applied in a guarded order: authored mip suffixes; VBM frame count; UI/control/archive use; environment and effect names; semantic graphics such as signs, screens, logos, and keypads; one-off objects and trim; asset and character atlases; specialized glass/liquid/emissive/fabric surfaces; explicit physical-material names; then RF `materials.tbl` prefixes and decoded world use. A VBM with exactly one frame continues through ordinary surface classification and generation, while any multiframe VBM is assigned to `animated_or_effect`. The RF prefixes are collision/acoustics evidence, not proof of the visible PBR layer: for example, an `mtl*` texture defaults to painted dielectric metal unless its name explicitly identifies bare metal or rust.

Every record also receives a `surface_role`, such as `seamless_surface`, `authored_surface`, `unreviewed_surface`, `asset_atlas`, `specialized_surface`, `animated_effect`, `environment`, `technical`, or `unresolved`. An enabled profile alone does not make a texture eligible. Production eligibility requires decoded world use, `seamless_surface`, and an opaque source. This excludes names with semantic/object/trim cues and fails ambiguous constructed/world surfaces closed for review. `--include-non-surfaces` exists for deliberate research runs, but it bypasses the world-use and role gates and is not the production configuration; alpha surfaces remain excluded.

Relevant RF prefix families still inform classification: `rck`/`rch` rock, `mtl`/`steel` metal, `cem` concrete, `pls`/`sld` constructed solid, `snd` sand, `gls` glass, `wtr` water, `lva` lava, `ice` ice, and `fle`/`flesh` flesh. The inventory, rather than a filename assumption, is the authoritative record for every texture.

The final 317 eligible/runtime rows comprise 133 `metal_painted`, 64 `concrete`, 59 `generic_world_surface`, 30 `rock`, seven `metal_bare`, six `ceramic_tile`, four `masonry`, four `metal_rusted`, four `wood`, three `dirt_soil`, two `polished_stone`, and one `asphalt` texture. The sand and plastic/rubber profiles are configured and reference-backed, but no current texture passes every production eligibility gate for them.

## 5. Material profiles and physical priors

StableMaterials sidecars remain at the model's native 512×512 resolution. The source width and height are recorded separately in metadata for identity and QA; they do not resize or distort the generated PBR set back to the usually smaller, sometimes non-square RF dimensions. If a returned normal ever needs resizing to the native output size, its vectors are renormalized before the OpenGL-to-Unreal conversion. Four LCM steps are used for every enabled profile. Guidance, tileability, roughness bounds, metallic policy, height scaling, reference id, and reference blend weight remain per-profile data rather than one global preset.

The numeric priors come from Epic's [Physically Based Materials](https://dev.epicgames.com/documentation/unreal-engine/physically-based-materials-in-unreal-engine?lang=en-US) guidance and Google's [Filament material model](https://google.github.io/filament/Materials.md.html). Real photographs inform material appearance; the profile rules enforce physically meaningful channel ranges. In particular, ordinary dielectrics use Metallic 0, bare metal uses Metallic 1, and intermediate values are reserved for transitions such as exposed metal through paint or rust.

| Profile | Typical RF classification | Steps | Guidance | Tileable | Roughness | Metallic | Height strength | Poly Haven reference | Reference weight |
| --- | --- | ---: | ---: | :---: | ---: | --- | ---: | --- | ---: |
| `metal_bare` | explicit chrome/steel/iron/bare metal | 4 | 10.0 | yes | 0.45–0.60 | one | 1.00 | `corrugated_iron_02` | 0.30 |
| `metal_painted` | default visible layer for other `mtl*` surfaces | 4 | 10.0 | yes | 0.22–0.37 | zero | 0.20 | `blue_metal_plate` | 0.32 |
| `metal_rusted` | names containing rust/oxidation/corrosion | 4 | 10.0 | yes | 0.78–0.91 | binary transition | 1.00 | `rusty_painted_metal` | 0.42 |
| `concrete` | `cem*` | 4 | 9.0 | yes | 0.48–0.57 | zero | 0.40 | `concrete_floor_02` | 0.35 |
| `rock` | `rck*` / `rch*` | 4 | 9.5 | yes | 0.49–0.58 | zero | 1.00 | `rock_06` | 0.35 |
| `dirt_soil` | dirt, soil, mud, earth | 4 | 9.0 | yes | 0.93–0.96 | zero | 0.60 | `dirt` | 0.40 |
| `sand` | `snd*` or sand; sandbags are fabric | 4 | 9.0 | yes | 0.96–1.00 | zero | 1.00 | `sand_01` | 0.38 |
| `wood` | wood, plank, timber | 4 | 9.0 | yes | 0.78–0.90 | zero | 0.25 | `wood_planks_grey` | 0.30 |
| `ceramic_tile` | ceramic, porcelain, tile | 4 | 9.0 | yes | 0.69–0.93 | zero | 1.00 | `ceramic_roof_01` | 0.28 |
| `plastic_rubber` | plastic, rubber, vinyl | 4 | 9.0 | yes | 0.71–0.80 | zero | 0.25 | `rubber_tiles` | 0.32 |
| `asphalt` | explicit asphalt | 4 | 9.0 | yes | 0.64–0.85 | zero | 0.78 | `asphalt_02` | 0.38 |
| `masonry` | brick, cinderblock, masonry, block wall | 4 | 9.0 | yes | 0.69–0.86 | zero | 1.00 | `concrete_brick_wall_001` | 0.35 |
| `polished_stone` | explicit marble | 4 | 9.0 | yes | 0.50–0.54 | zero | 0.25 | `marble_01` | 0.32 |
| `generic_world_surface` | constructed solid / verified world fallback | 4 | 9.0 | yes | 0.45–0.75 | zero | 0.50 | `concrete_floor_02` | 0.20 |

These specialized profiles remain classified but disabled:

| Profile | Why generation is disabled |
| --- | --- |
| `glass`, `water_liquid`, `ice` | Convincing materials need transmission, refraction, opacity, and often a dedicated shader; StableMaterials does not emit those channels. Ice remains disabled, and the five formerly generated ice/frost output directories were removed so they cannot enter the runtime manifest. |
| `skin_flesh`, `fabric`, `asset_uv_atlas` | Character/object atlases need spatially stable UV-aware estimation, and skin/cloth need specialized shading. |
| `lava_emissive` | StableMaterials does not emit an emissive map. |
| `animated_or_effect` | Animated/multiframe VBM, particles, decals, and effects must retain authored frame and alpha semantics. Static single-frame VBM may still use an enabled physical profile. |
| `ui_or_authored_mip` | UI, fonts, controls, and authored mip images are not physical material samples. |
| `sky_or_atmosphere` | Backdrops belong to environment rendering, not a surface BRDF. |
| `unresolved` | Usage or material identity is insufficient to generate without guessing. |

Edit the JSON profile only with physical evidence, then rerun inventory before generation. The inventory snapshots the settings used to decide and process every record.

## 6. Generate, resume, and verify

Start with one known eligible texture or a one-item smoke test:

```bash
source .external/stablematerials-venv/bin/activate

python tools/stablematerials_redfaction.py --scope world generate \
  --device auto \
  --limit 1

# Or select an exact logical filename; repeat --texture for several names.
python tools/stablematerials_redfaction.py --scope world generate \
  --device auto \
  --texture mtl_chrome01.tga
```

After visually reviewing the smoke-test Base Color, tangent normal, roughness, metallic, and height, run the eligible world set:

```bash
python tools/stablematerials_redfaction.py --scope world generate --device auto
python tools/stablematerials_redfaction.py verify
```

Generation is resumable by default. `--no-resume` forces selected records to regenerate. `--seed <integer>` changes the global seed; each actual material seed is derived from that value and the source SHA-256, so different textures do not reuse the same noise seed. Before inference, the driver re-hashes the extracted source and checks the selected reference. Resume also matches the current recipe version, material type/profile, physical settings, reference digest/weight, seed, pinned model revision, and exact `pipeline.py` digest. A failed record is reported without discarding earlier completed records.

> Validation status: inventory completed for all 3,918 canonical textures with 317 eligible; references completed for 13 unique assets and 14 enabled profiles; full checkpoint-backed generation produced all 317 material sets; `verify` published 317 runtime rows; and `python -m pytest -q tools/tests/test_stablematerials_redfaction.py` passes 15/15 focused tests.

## 7. Output contract

```text
Content/RedFaction/PBR/Generated/
  inventory.tsv
  runtime_manifest.tsv
  generation_report.json
  <readable_slug>__<logical-name-hash>/
    basecolor.tga
    normal.tga
    properties.tga
    metadata.json
```

All StableMaterials source, generated output, imported Unreal assets, caches, and verification logs for this project remain on the external Samsung project volume. Do not copy the model checkout, references, generated maps, or imported material library to an internal-drive worktree.

Each generated directory is addressed by a readable filename slug plus a stable hash of the normalized logical name. Files are written atomically, and every generated TGA is 512×512. Metadata records `source_width`/`source_height` separately from the generated `width`/`height`. The final active set contains exactly 951 TGAs: Base Color, Normal, and Properties for each of 317 runtime materials.

`verify` validates safe in-root paths, current inventory eligibility, normalized unique identities, recipe/model/pipeline revisions, dimensions, image modes, and SHA-256 digests. It does not publish `runtime_manifest.tsv` when any currently eligible metadata record or map fails validation. Historical directories that are no longer eligible are omitted from the manifest, preventing an old sidecar from remaining active after a classification/profile change.

Map semantics are:

- `basecolor.tga`: generated 512×512 color, sampled as sRGB. It belongs to the generated map set; it is not used in Original mode. Its alpha is the RF source alpha resized to 512×512, although production generation admits only opaque sources.
- `normal.tga`: 512×512 tangent-space RGB normal, sampled as linear/normal data. Vectors are normalized after any resize; StableMaterials emits OpenGL `+Y`, so the writer then inverts green for Unreal's `-Y` convention.
- `properties.tga`: linear packed data with Roughness in R, Metallic in G, and centered/scaled Height in B. In Unreal mode, eligible lit surfaces use Height for bounded `BumpOffset` parallax. The height seed, visible Properties sample, and generated Normal all use one displaced detail-coordinate domain; the authored RF Base Color remains on its original coordinates for source-preserving recipe-3 bindings.

StableMaterials does not produce ambient occlusion, opacity, transmission, or emissive maps. UnrealRed does not synthesize those missing meanings from unrelated channels.

`metadata.json` and the runtime manifest retain source hash and dimensions, generated dimensions, logical name/material id, material type/profile, recipe version, pinned model revision, exact pipeline hash, seed, LCM steps, guidance, tileability, physical profile bounds/policies, reference provenance/settings, and an SHA-256 for each generated TGA. This makes runs auditable and allows stale or modified outputs to fail closed. The inputs and selection are deterministic, but bit-identical images across MPS, CUDA, CPU, PyTorch, or driver versions are not guaranteed; retain the generation environment and file hashes when exact reproducibility matters.

### Cooked Unreal deployment

The already-generated sidecars are imported once into this shipping-oriented hierarchy:

```text
Content/RedFaction/PBR/
  Data/DA_RFPBRMaterialLibrary.uasset
  Materials/<MaterialFamily>/MI_RF_<material_id>.uasset
  Textures/<MaterialFamily>/BaseColor/T_RF_<material_id>_BC.uasset
  Textures/<MaterialFamily>/Normal/T_RF_<material_id>_N.uasset
  Textures/<MaterialFamily>/Properties/T_RF_<material_id>_Properties.uasset
```

The 12 family folders are `Asphalt`, `BareMetal`, `CeramicTile`, `Concrete`, `ConstructedSolid`, `DirtSoil`, `Masonry`, `PaintedMetal`, `PolishedStone`, `Rock`, `RustedMetal`, and `Wood`. The deployed tree contains 951 texture assets, 317 canonical material instances, and one library asset. Library schema 5 serializes both the generated-map dimensions and the exact RF source SHA-256/source dimensions used to generate each set. Base Color is sRGB/World, Normal is linear/normal-map/WorldNormalMap without another green flip, and Properties is linear/mask/World with Roughness R, Metallic G, and retained Height B. All maps wrap, use trilinear filtering, generate mips, and remain streamable.

`-run=RedFactionImportPBRMaterials` is an idempotent deployment commandlet: before decoding a map or mutating an asset, it requires case-insensitively unique material ids and all derived package/object paths, exact eligible `inventory.tsv` versus `runtime_manifest.tsv` logical/source identity coverage, bounded file snapshots, and each role's published SHA-256. It then derives each canonical decoded BGRA8 `FTextureSource` identity, skips only source-content/settings/metadata-identical assets, repairs missing or stale assets, and publishes the library last. Canonical assets must resolve at their exact paths without redirects. `-run=RedFactionImportPBRMaterials -VerifyOnly` performs the same full integrity/settings/reference audit without writing. Do not rerun StableMaterials generation merely to deploy or verify assets.

Packaging always cooks `/Game/RedFaction/PBR`. It no longer stages `RedFaction/PBR/Generated`, preventing the raw 792.5 MiB TGA source tree from being duplicated beside the cooked assets. Keep `Generated` in the project as private reimport provenance, not as runtime data.

## 8. Unreal runtime behavior and QA

The graphics toggle remains a presentation switch, not an asset mutation:

1. `Original` resolves the original RF texture/material path and never loads the cooked PBR library.
2. Before any decoded texture or material cache lookup, runtime synchronizes the owning install subsystem's virtual-file generation. A different game-instance owner or generation clears the process-global texture/material provenance as one handoff, while already-rendering components retain their UObject references until rebuilt. `Unreal` then looks up the normalized RF logical texture in `DA_RFPBRMaterialLibrary` and synchronously loads the entry's four atomic soft references: its canonical material instance plus Base Color, Normal, and Properties textures. Runtime validation requires the material's expected parent, PBR bindings, response settings, source SHA-256, and source dimensions to agree with the same published texture set. The selected mounted TGA/VBM bytes are hashed at decode time, so lookup is not trusted by filename alone.
3. A compatible one-sided opaque/lit section creates its runtime MID from the canonical per-texture material. Two-sided and baked-lighting sections keep the specialized RF parent permutation they require and bind the same validated maps directly. Roughness reads R and Metallic reads G; tangent data on procedural geometry enables the normal map. Recipe-3 source-preserving maps are semantic micro-detail rather than a spatially registered transform of the RF image, so their normal/properties/height coordinates are retiled independently and aspect-compensated from the RF source dimensions. Their parallax never displaces the authored RF Base Color. Only a separately reviewed `GeneratedReplacement` policy may align and displace a complete generated Base Color/Normal/Properties triad. The Unreal graphics profile applies a shared `1.20` response factor to dielectric specular response. Nonmetal roughness is remapped `0.70 * R + 0.34` in the material graph (see `docs/pbr_material_defects.md`); roughness contrast is no longer widened around `0.5`. Base Color, emissive energy, opacity, and metallic classification are not scaled, and Original remains at the neutral `1.0` response.
4. Any missing library entry, material, texture, source identity, dimension, binding, or sampling-setting mismatch rejects that generated set as a unit and uses the existing Unreal material for the section. This deliberately prevents a same-name replacement supplied by a later-mounted user map or active mod from receiving PBR maps generated from the stock texture. When the cooked library is absent in Editor, the raw TGA path remains a development fallback; packaged builds do not stage that fallback.
5. A live toggle rebinds compatible material instances without replacing level geometry, collision, or physics. Short-lived authored clutter debris retains its isolated visual sections and performs a material-only refresh, so switching pipelines cannot reload the inherited default mesh. Original and Unreal cache identities remain separate.

For each material family, compare at least one representative surface under neutral daylight, grazing light, and an enclosed authored-light area. Check seams, texel scale, normal direction, metal/nonmetal transitions, roughness response, and switch repeatedly between Original and Unreal. All current recipe-3 entries preserve the authored RF Base Color while adding generated physical micro-detail. A future reviewed generated-replacement entry may use its complete aligned generated triad, but signs, decals, alpha edges, animations, and authored effects must remain unchanged because they should never receive a runtime-manifest entry.

## 9. Verified integration result

The final 2026-08-27 validation completed without a known PBR pipeline failure:

- The focused Python inventory/reference/generation/verification run passed 14/14. Generation was not repeated during Unreal deployment; the existing 317 verified sets were reused.
- The deployment contains 951 persistent textures, 317 canonical material instances, and one soft-reference library: 1,269 Unreal assets across the 12 material-family folders.
- `-run=RedFactionImportPBRMaterials -VerifyOnly` audited every source hash, imported setting, material binding, and library entry with zero errors and zero warnings, without rewriting any asset.
- The focused StableMaterials/toggle automation selection passed 5/5. Its runtime fixture selects directly from the cooked library, proves Original does not consult it, binds a complete 512×512 triad only in Unreal, keeps cooked textures out of the decoded-retail LRU, and returns to the independent Original material.
- The combined Unreal `Graphics` plus `PipelineOverrideMaterialRefresh` automation selection passed 12/12.
- Both the Unreal Editor and standalone Game targets built successfully; the Game build verifies the library/texture path with editor-only code removed.
- A clean Mac cook completed with zero errors and zero warnings. Its PBR payload contains exactly 951 textures, 317 material instances, and one library asset; it contains zero raw TGAs and zero development manifests.
- The private generated tree remains at 317 material directories and 951 active TGAs. Five stale ice/frost directories were removed after the ice profile was disabled.

These checks establish source/import integrity, cooked-asset retention, runtime loading, map dimensions and sampling policy, pipeline selection, live material refresh, non-editor build compatibility, and exclusion of raw generation inputs. They do not replace representative physical-GPU visual inspection for artistic quality, seams, scale, and lighting response.

### 2026-08-29 implementation pass

This pass deliberately reused the existing 317 generated material sets and did not run StableMaterials generation or Unreal asset import. Import preflight now derives the canonical decoded BGRA8 `FTextureSource` identity for every map, so unchanged-looking assets with stale source content fail verification. Runtime loading treats the published canonical material instance and its three textures as one validated unit. Compatible one-sided opaque/lit Unreal sections use that instance as their MID parent; two-sided and baked-lighting sections retain the required specialized parent and receive the same validated triad.

Import and runtime validation now also enforce canonical texture cook/streaming settings, exact material parameter arrays and base-property overrides, exact soft-reference targets, and no-redirect library/material/texture loads. A malformed or incomplete cooked binding clears the entire result and cannot consult raw generation provenance or populate the decoded-retail byte cache. Source resume and verification re-hash the live extracted texture instead of trusting its inventory row.

Retained imported meshes keep decoded visual sections for material-only refresh. Imported meshes, authority/client levels, and browser characters record a pending graphics refresh when removed from the world and consume it after reentry, so a pipeline change made while unsubscribed is not missed. Streamed clutter debris retains the exact isolated visual sections and restores collision, transform, velocity, angular velocity, sleep state, simulation, and remaining lifetime after reentry. Original/Unreal toggles no longer risk importing the inherited default mesh, and terminal teardown stops Chaos simulation before disabling collision.

The continuation validation passed all 15 Python tests and all 9 focused Unreal tests with zero per-test warnings, failures, or skips. The focused selection includes atomic cooked-binding rejection, manifest/inventory safety, real canonical PBR triad debris toggling, procedural tangents, cooked-library verification, generated/runtime switching, and mesh/level/character reentry release guards. Strict read-only `-VerifyOnly` verified 317 materials, 951 textures, and the library with zero errors or warnings, without changing any PBR content file. Both the Editor and standalone Mac Game targets built successfully. A clean Development Mac BuildCookRun completed 1,756 discovered packages and 24,315 shader jobs, then produced a 1,749-package IoStore. Container inspection found exactly 317 Base Color, 317 Normal, 317 Properties, 317 canonical material instances, and one library (1,269 PBR assets), with no raw TGAs, inventories, runtime manifests, metadata JSON, or generation reports. The staged application's `PackagedCookedRuntime` client-context test passed 1/1, loaded all 317 bindings from the cooked library, and confirmed packaged runtime does not use raw manifest or retail-byte-cache fallback.

### 2026-09-04 source-contract correction

The cooked material library now publishes the exact source SHA-256 and source dimensions for every binding under schema 5. Runtime hashes the selected mounted RF TGA/VBM bytes when decoding them and admits generated detail only when both identities match. This closes the structural mismatch in which a later-mounted same-name texture could receive a stock PBR set. Source dimensions also drive the generated-detail aspect correction directly, rather than being inferred from an arbitrary transient texture object.

StableMaterials generation was not rerun. The existing 317 generated sets were republished into the schema-5 library and passed strict verification. Focused StableMaterials tests passed 11/11, the full graphics suite completed 35/35 with no failures, both warnings-as-errors targets built, the Mac cook/stage succeeded, and the deployed packaged-runtime test loaded and validated all 317 cooked bindings.

The continuation pass bound the decoded preview cache to the source subsystem plus its mount generation. This closes the multi-world/PIE mismatch where a second install context could otherwise reuse the first context's same-name texture before consulting its own VFS. The handoff clears decoded hashes, textures, material keys, animation bindings, and loaded PBR provenance atomically. The new application-context regression runs in both Editor and packaged Development builds; the focused StableMaterials namespace passed 12/12, the full graphics suite completed 36/36 with no failures, and the deployed app passed both the cooked-library and source-namespace tests.

The source-epoch continuation extends that boundary to the remaining higher-level RF consumers. Process-global weapon, first-person weapon mesh/animation, character, Foley, global-sound, and impact-VClip definition caches now require the normalized install root, synchronized virtual-file generation, and owning install-subsystem identity. Each loader invalidates the former source first, builds a private candidate, rechecks the source epoch after its final read, and publishes only a complete same-epoch result. Per-HUD weapon and scanner texture caches also include the synchronized mount generation, so an active-mod or refresh change at the same path cannot retain old UI textures. The application-context source-isolation test passes in Editor and the deployed Development app, while the selected retail install and broader weapon/HUD/audio/character/graphics suites complete without a failure. StableMaterials generation, import, and cook were not rerun for this source-code-only correction.

## Licensing and distribution gate

- Red Faction retail assets and derivatives are not granted redistribution rights by this workflow. A local installation does not imply permission to commit or ship extracted/generated textures.
- Poly Haven reference assets are CC0. Keep the recorded provenance and the “Powered by Poly Haven” credit for API usage.
- The pinned StableMaterials GitHub checkout currently exposes no clear repository `LICENSE` file, while the Hugging Face metadata identifies an OpenRAIL-family license without resolving the exact applicable text in this workspace. Do not redistribute the checkpoint, generated material pack, or a build containing it until the exact model/code terms have been reviewed and recorded.
- UnrealRed deliberately downloads model weights into a local cache and does not vendor them. Licensing the reference photograph does not grant rights in the RF source texture, and model terms may independently affect generated-output distribution.

These are release blockers, not runtime errors: local experimentation can proceed, but public packaging requires a separate rights review.
