# Legacy PBR reconstruction for UnrealRed

## Operating boundaries

The plugin builds alongside StableMaterials. It never rewrites the RF packages or replaces an existing material instance. Generated sets go under a unique `/Game/LegacyPBR/R_<run>` in each publication. Source art and derived files stay private. Keep the source archive on backed-up storage outside a disposable Saved directory for production. All physical quantities and classifications are estimates. Review the result at actual game scale.

The project previously had a cooked StableMaterials triad, dynamic material caches, separate renderer modes, RF archive precedence and hash checks. The integration uses those same eligibility checks and compares the active hash and dimensions **before** changing the material parent. Only a command-line-selected library can supply the parent. Lightmapped surfaces, which are nearly every wall and floor in a level, are supported. Original, animated, alpha, two-sided, full-bright, vertex-shaded, special-world and cut/debris cases keep their existing path. So do lamps, sandbags and the tile textures whose joints the game sinks itself. The plugin also works independently on ordinary UE meshes by assigning a generated MI. Generated instance texture parameters use their own namespace to avoid RF preview overrides.

## Local workflow

From the UnrealRed project root on this Mac, run the following commands. The launcher sets Substrate and Adaptive GBuffer for its process. Set `UE_ENGINE` to the Engine directory on another Mac. Expect a cold shader compile on first use.

```bash
T=Plugins/LegacyPBR/Tools
python3 -m venv .venv
.venv/bin/python -m pip install -r "$T/requirements.txt"
export LEGACYPBR_PYTHON="$PWD/.venv/bin/python"
"$T/launch-mac.sh" build
"$T/launch-mac.sh" editor
```

Use **Tools → Legacy PBR**. Enter an absolute Python executable, a source directory, and optionally a JSON config. Select a profile and intensity, then **Process folder**. The worker runs in a separate process. A selection override writes a new config under `Saved/LegacyPBR/Editor`, pins the source hash, clears review approval and reuses unchanged sets. Clear the class field to resume automatic classification. Open any previous report, select a source and inspect channels. CPU swatches compare a flat baseline to estimated shading under neutral, warm grazing and cool light. Alpha, transmission and multilayer scattering need UE review. **Publish new version** runs on the game thread and can block while shaders compile. Use the commandlet for large libraries.

```bash
T=Plugins/LegacyPBR/Tools
W="$PWD/Saved/LegacyPBR"
python3 "$T/validate.py"
"$T/launch-mac.sh" publish "$W/Library/current.json" -LegacyCapture="$W/Captures" > "$W/render.log" 2>&1
python3 "$T/capture_report.py" "$W/Library/current.json" "$W/Captures" "$W/render.log"
python3 "$T/reconstruct.py" extractedvpp "$W/World" \
  --inventory Content/RedFaction/PBR/Generated/inventory.tsv --profile legacy --bind-inventory
"$T/launch-mac.sh" publish "$W/World/current.json"
```

For the project inventory, only eligible, opaque, single-frame, tileable world surfaces with matching source bytes pass. Single-frame VBM textures are decoded exactly as the game decodes them; animated ones are refused. The optional `--bind-inventory` lets high-confidence inventory entries become candidates, and medium-confidence ones when the class can be neither bare metal nor glass. Nonmetals take the game's own roughness for that texture, with its correction for worn surfaces. Bare rock takes the game's matte rule instead: roughness 0.97 and no specular. Painted metal uses a dielectric coating. The loader ignores the library until explicitly selected. Use the final **Published** object path printed in the log. Select the Unreal graphics pipeline and enable PBR in game.

```bash
"$T/launch-mac.sh" editor -game -RFInstallDir="$PWD/Red Faction" -LegacyPBRLibrary="$LIBRARY_OBJECT_PATH"
```

Restart without the argument to roll back, or select an earlier library. To cook a reviewed version, include its specific package directory using the project's packaging settings and enable the same renderer configuration at cook and runtime. Keep raw input, intermediate maps, other runs, test assets and guides out of the cook. No global cook rule or automatic renderer migration is installed.

The native commandlet accepts `-run=LegacyBake -Report="<absolute current.json>"`. Use `-AllowCommandletRendering -sm6` for shader checks. `-NullRHI` or the launcher's `check` mode still **writes** a new version and cannot validate shaders. The last saved DA_Library marks completion. A failed version can contain incomplete packages, which cannot be selected as a published library. Remove abandoned folders through the Content Browser after checking references.

### Verify or restore a publication

To audit a saved version from a fresh process, run the following commands. The verifier reloads every instance and checks map packages, compression, source sizes, color flags, Substrate root and approved references. CheckResolver exercises both correct and deliberately mismatched identities. Set LIBRARY_OBJECT_PATH from the publish log.

```bash
"$T/launch-mac.sh" check "$W/World/current.json" \
  -VerifyLibrary="$LIBRARY_OBJECT_PATH" -LegacyPBRLibrary="$LIBRARY_OBJECT_PATH" -CheckResolver
python3 "$T/restore.py" "$W/World/current.json" "$W/Restored"
python3 "$T/reconstruct.py" "$W/Restored/input" "$W/Regenerated" --config "$W/Restored/config.json"
```

Restore verifies source and guide hashes, checks the content address of historical reports, and accepts only a new destination directory. For AI recipes, retain the original model file and path.

### Compare in real levels

The audit loads each level, chooses camera positions, hides characters and measures the usual materials against the library in the order off, on, on, off. Bots cannot hurt the player, resolution and frame limits are fixed, and campaign saves go to the output folder instead of the player's. Close every other Unreal process first.

```bash
SUBSTRATE=0 "$T/launch-mac.sh" audit dm02.rfl,l1s1.rfl "$LIBRARY_OBJECT_PATH" "$W/Audit/run1" -RFLegacyAuditViews=3
python3 "$T/audit_report.py" "$W/Audit/run1"
```

The report lists how much of the picture is covered, why the rest is not, the GPU change beside the difference between repeats, and how far the picture moved beside how far it moves by itself. Look at the screenshots too: averages missed softened tile joints. In a running game, `r.LegacyPBR.Enable 0` and `1` switch the library live.

### Lean material

Opaque legacy-profile sets without relief or emission use a small master with the classic material inputs: color, normal, packed properties, the level's lightmap and one detail plate that is only sampled within 8.5 m. It does not need Substrate, so start the game with `SUBSTRATE=0` when a library has no other masters. The enhanced and maximum masters need Substrate and read the level's lightmap too. Pass `-LegacyClimate` to `publish` to build the full weather-aware Substrate master instead.

## How a material is chosen

1. A material word in the file name wins, such as `wood` or `castlebrick`.
2. Otherwise the game's prefix applies. Choose the table with `--convention generic|redfaction`.
3. `metal` in a name means painted metal unless a finish such as `chrome` or `brushed` is named. Two different materials in one name are left for review.
4. The picture can lower the confidence of a name or show rust on metal, texel by texel. It never turns paint into bare metal.
5. In the legacy profile bare metal is 30% metallic, as in the game's own maps. In the richer profiles 30% is the limit for Red Faction textures; other conventions keep full metal. A full conductor renders black in rooms with little to reflect.
6. Signs, screens, lamps and other pictures of objects are flagged for review.

Roughness for paint, wood and fabric, and specular for paint and wood, are fitted to the [MERL BRDF Database](https://cdfg.mit.edu/wojciech/brdfdatabase/) by `fit_merl.py`:

| Class | Usable samples | Roughness, median and range | F0 | UE specular |
|---|---|---|---|---|
| Painted metal | 6 of 7 | 0.64 (0.31–0.70) | 0.025 | 0.31 |
| Wood | 7 of 7 | 0.50 (0.38–0.58) | 0.030 | 0.38 |
| Fabric | 12 of 12 | 0.90 (0.82–1.00) | not used, mixed with sheen | |

The polished metals and stones fit badly (error above 0.04) and are not used. The database has no concrete, rock, brick, soil or rust. Those classes and all metals remain estimates. The samples are clean and new, so the game's own roughness still takes precedence for its textures.

> W. Matusik, H. Pfister, M. Brand and L. McMillan. A Data-Driven Reflectance Model. ACM Transactions on Graphics 22(3), 759–769, 2003. [doi:10.1145/882262.882343](https://doi.org/10.1145/882262.882343). Data: [doi:10.5281/zenodo.8101681](https://doi.org/10.5281/zenodo.8101681), CC BY-SA 4.0. The copy on the MIT site is limited to education, research and nonprofit use, so use the Zenodo release. No measurements are included in this project.

```bash
python3 "$T/fit_merl.py" BRDFDatabase.zip fit.json
```

## Real sizes and depths

`Plugins/LegacyPBR/Data/references.json` holds numbers worked out from 131 reference materials and 13 optical constants. It contains no pictures. Every value lists its sources, sample count, a confidence from 0 to 1 and one of these kinds:

| Kind | Meaning |
|---|---|
| measured | instrument data, such as refractive indices and MERL |
| scan | worked out by the source from photographs of a real surface |
| approximated | estimated by the source from one picture |
| procedural | made by an algorithm |

| Source | Used for | Licence |
|---|---|---|
| [Poly Haven](https://polyhaven.com/textures), 95 materials | depth, slopes, roughness, real size | CC0 |
| [ambientCG](https://ambientcg.com/), 36 materials | roughness and metalness; depth for the 16 with a stated size | CC0 |
| [refractiveindex.info](https://refractiveindex.info/), 13 materials | reflectance of metals, minerals, glass and water | CC0 |
| [MatSynth](https://huggingface.co/datasets/gvecchio/MatSynth), text columns only | cross-check of depth; 2,129 of 5,789 entries are left out because their licence is noncommercial | per material |
| MERL | roughness of paint, wood and fabric | CC BY-SA 4.0 |

OpenSVBRDF is not used. Its downloads need a personal account request with name and institution. MERL remains the source of measured roughness.

> M. N. Polyanskiy. Refractiveindex.info database of optical constants. Scientific Data 11, 94, 2024. [doi:10.1038/s41597-023-02898-2](https://doi.org/10.1038/s41597-023-02898-2)
>
> G. Vecchio and V. Deschaintre. MatSynth: A Modern PBR Materials Dataset. CVPR 2024. [arXiv:2401.06056](https://arxiv.org/abs/2401.06056)

**How deep a reference is.** A height map has no unit, but a normal map holds true slopes and the source states the real size. Fitting one to the other gives millimetres. Octaves up to 128 mm come from integrating the normals. If the height map does not fit, only the normals are used, up to 512 mm.

**How a texture gets its height.** The picture is split into octaves of real size, and each octave is scaled to the depth the class has there, leaning towards the references whose contrast is spread alike. An octave that is flat in the picture stays flat. Joints in brick, masonry and tiles are found as lines and sunk, whether painted dark or light. Broad light and dark counts fully only for rock, soil and masonry; elsewhere it is mostly paint. Normals, occlusion, parallax and displacement all come from this one height.

**How far to trust it.** On the scans, brightness hardly follows height: the correlation averages about 0.06. A model that also used tint, contrast and lines did no better on references it had not seen, so it was dropped. The depth of a reference is predicted from the others of its class within a factor of about 3.2, and matching look-alikes improves that only from 3.3. Fabric and leather rest on one scan each. Every bare metal scan with a known size is a ribbed or profiled sheet, so bare metal borrows the grain of painted metal. Treat depth as plausible, not measured.

**Real size.** Pass `--tile-mm` when one repeat covers the same distance everywhere, or `--census` with a file measured from the levels themselves. Without either, the older relative relief is used. Red Faction mostly maps 64 texels to the metre.

```bash
"$T/launch-mac.sh" census dm02.rfl,l1s1.rfl "$W/Census"
python3 "$T/reconstruct.py" extractedvpp "$W/World" \
  --inventory Content/RedFaction/PBR/Generated/inventory.tsv --bind-inventory --census "$W/Census/census.json"
```

**Strength.** Real walls are 3 to 14 times shallower than the relief the game's own look uses. The legacy profile takes the shape from the references and keeps the game's strength, and records the factor as `exaggeration`. The other profiles use real depth. Set `--exaggeration` to choose.

**Metal.** Reflectance of clean metal comes from refractive indices. In the enhanced and maximum profiles a picture darker than clean iron (0.51) is given less metalness, since it cannot be all bare metal. A mask made by a reviewer is final.

**Close-up grain.** One repeating 1024² plate per class covers 512 mm and holds the octaves finer than a texel. It is procedural, with depth, lopsidedness and direction taken from the references.

Rebuild or extend the database with `references.py`. Downloads (about 620 MB) go to a cache outside version control, are checked against the listed size or MD5 where the source gives one, and are only fetched when missing. To add materials, edit the class rules at the top of the script. A changed database gives every set a new identity, and earlier sets and libraries stay as they were.

```bash
.venv/bin/python -m pip install pyarrow   # only for the matsynth step
for step in plan fetch matsynth build; do .venv/bin/python "$T/references.py" $step "$W/References"; done
```

## Arbitrary legacy libraries

Pass a source tree or one image and a disjoint output path to the worker. Paths in the example config are relative to the source root. The loader processes single-frame VBM and static DDS, TGA, BMP, JPEG and PNG images that Pillow can decode, taking the top mip. Treat palette, linear-data, premultiplied-alpha, cubemap and unusual DDS variants as requiring review. Inputs are assumed to be sRGB diffuse color. No model weights, external inference service or game data are bundled.

```bash
python3 "$T/reconstruct.py" "$INPUT" "$OUTPUT" --config "$T/example.json" --jobs 2
python3 "$T/reconstruct.py" "$INPUT" "$OUTPUT" --profile maximum --scale 8 --model "$LOCAL_ONNX"
```

| Profile | Default | Relief and shading |
|---|---|---|
| Legacy Preservation | native, 0.42 | Exact decoded RGBA, one slab, shared detail, no POM |
| Enhanced Fidelity | 2×, 0.7 | POM where eligible, bent normal, fuzz, anisotropy and secondary lobe |
| Maximum Fidelity | 4×, 1.0 | Triplanar detail, vertical coating, film, optional glints, scattering and POM or explicit Nanite |

`--relief none|pom|nanite` is mutually exclusive. UV0 and the source layout are unchanged. POM offsets only the shading lookup. The worker disables relief on non-tileable, low-confidence and non-opaque sets. Keep it disabled on unknown UV islands and hard splits. Image-space seam damping cannot infer arbitrary mesh adjacency. Native height and displacement are separate 16-bit data products. Rendering uses the packed lower precision displacement. Normal strength and exposure require review at the target texel density.

The optional model requires onnxruntime and a trusted local, single-file float32 RGB NCHW graph, batch 1, dynamic spatial axes, range 0–1, one exact integer scale per model. Tiled inference uses 128-pixel interiors, 16-pixel halos and bounded high-frequency residuals. The fallback is periodic Lanczos. Unsupported model shapes fail the texture. Normal and physical maps stay native. Default dimension cap 4096, hard cap 8192, 4 megapixels source and 16 megapixels output, 128 MiB input, 1–8 concurrent jobs. Use one worker for large maps. Keep output on a filesystem supporting hard links.

The JSON keys `defaults` and `textures` accept profile, class, intensity, tile, scale, relief, limit, model, preview, properties and guide paths. Global options precede per-texture overrides. Use absolute paths for L8 guides with the exact source dimensions.

- `mask` uses IDs from report.ids. Value 255 preserves automatic assignment. Use explicit guides for mixed materials, signs, seams or material boundaries that cannot be inferred from diffuse color.
- `illumination` stores reviewed incident exposure. Value 128 means neutral and the range approximates ±1 stop. Only enhanced and maximum apply the correction. Uniform dark paint and baked shadow cannot be reliably distinguished from a single image.
- `emission` stores an explicit L8 mask. Default emission is zero. No white paint is inferred to be a lamp.
- `source_sha256` and `reviewed: true` are both needed for hand-reviewed RF bindings. A flagged set cannot bind. A class override is authoritative, so confidence 1 on an override means manual assignment.
- Per-class fields in `properties` are roughness, relative height, metal, specular, anisotropy, scatter, fuzz, absorption, coat and film, each in [0,1]. See `surfaces.py` for defaults.

Sources and guides are archived by SHA-256 as write-once read-only files. The worker verifies their hashes and never overwrites existing content. These are ordinary local files and the owner can still modify permissions. Use immutable storage for archival guarantees. Each set is keyed by bytes, source path, recipe, worker implementation and library versions. The report includes all output hashes and review flags. On error `report.json` records the partial result and `current.json` keeps the previous complete batch. Historical reports are in `runs/`. To rebuild a damaged cache, rerun with a fresh output root and the same config. Keep the original model and config for regeneration. Do not run concurrent publishers against the same output root.

## Texture and gameplay contracts

| Input | Meaning |
|---|---|
| Base | sRGB color and original alpha, BC1/BC3 target |
| Normal, Bent | Tangent-space unit vectors, normal compression targeting BC5 |
| ORMD | Occlusion, roughness, metal, signed relief centered at 0.5 |
| Effects | UE dielectric specular, anisotropy, SSS, emission |
| Direction | Tangent XY encoded 0–1, cavity, wear |
| Segments, Confidence | Offline class ID and heuristic confidence |
| StateMask or StateRVT | Extra water, solids, abrasion, impact |

Mask textures use linear TC_Masks and automatic platform compression. Actual resident bytes depend on platform, mips and texture groups. Shared 1024² periodic detail plates contain slopes, roughness and pits. Displacement depth is a parameter, with one master per depth range (1, 4, 16 and 64 cm), so textures need no shaders of their own. Quality 1 uses world projection. Quality 2 enables stochastic triplanar sampling. Distance fading and a ten-step POM cap constrain near-field work. Shader statistics may omit samples inside custom HLSL. No static switches are created per texture.

Add one **Legacy Weather** component to the weather controller for each active collection and assign the published MPC_Weather. Set precipitation, humidity, dust flux, temperature and time scale from gameplay. Stateful water, deposits and wood vectors are SaveGame fields. Persist them through the game's save system. SetLocalState accepts a dynamic instance, a linear mask texture and scalar damage. With virtual texturing enabled, pass `-StateRVT=/Game/.../RVT_Name.RVT_Name` to compile a Mask4 receiver instead. Use an existing RVT volume and landscape or decal writer to supply localized state. The plugin does not create world-specific volumes, replicate weather or infer impact positions. Accumulation is a bounded approximation without fluid simulation.

## Engine audit

UE 5.7.4, changelist 51494982. Checked installed MaterialExpressionSubstrate.h, Material.h, MaterialEditingLibrary.h, MaterialExpressions.cpp, MaterialParameterCollection.h, Runtime/RenderCore/Private/RenderUtils.cpp, Mac/DataDrivenPlatformInfo.ini and MetalRHI. The project selects its own Mac lighting paths. This plugin does not force Lumen, change RF mesh representation or enable unsupported hardware paths.

- [Substrate overview for 5.7](https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-substrate-materials-in-unreal-engine?application_version=5.7) describes explicit opt-in for upgraded projects, Adaptive GBuffer on supported SM6 targets and glints. Set r.Substrate=1 and r.Substrate.ProjectGBufferFormat=1. Verify a closure budget of at least two for vertical layers. Optional r.Substrate.Glints=1 must be active when generating maximum masters. Lower-end paths can simplify the shading.
- [Mac requirements for 5.7](https://dev.epicgames.com/documentation/en-us/unreal-engine/macos-development-requirements-for-unreal-engine?application_version=5.7) list M2+ Nanite and VSM as beta and hardware Lumen as experimental. Installed Metal SM6 reports inline ray tracing but no ray tracing shaders. Path tracing requires a separate supported target.
- [Nanite content in 5.7](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-naniteenabled-content?application_version=5.7) mentions r.Nanite.AllowTessellation, which the installed 5.7.4 source does not contain. Only r.Nanite.Tessellation, on by default, is needed. Require a compatible Nanite mesh, evaluate cracks and shadow bounds and keep this opt-in. RF procedural sections should use POM or none.
- [Runtime Virtual Texturing in 5.7](https://dev.epicgames.com/documentation/en-us/unreal-engine/runtime-virtual-texturing-in-unreal-engine?application_version=5.7) documents Mask4. The default graph uses conventional streamed textures. RVT state does not convert these maps to streaming virtual textures.

## Validation

Run `python3 -m unittest discover -s Plugins/LegacyPBR/Tests -v` and UE automation `LegacyPBR.State`. Optional ONNX tests require both onnx and onnxruntime. Use `validate.py` to generate a private eight-case regression set from seven local TGA files and an indexed two-material composite. It checks round-trip color, alpha, normals, seams and segmentation. It outputs metrics.json and comparison.png. The render commandlet can capture 384² spheres with two material states under three lights. Capture timing includes game-thread work, GPU synchronization and readback. It cannot establish a GPU frame budget.

Before deployment, verify in-game toggles with actual equipped assets and replacement archives, cook the selected directory, inspect shader complexity, measure GPU frame deltas and streaming pool pressure on each target, and validate Lumen, VSM, Nanite, RVT, ray tracing and path tracing on compatible hardware. No shipping or cross-platform certification is implied.

### Local validation on UE 5.7.4, M3 Pro, Metal SM6

The editor and standalone runtime module built successfully. Of 48 Python tests, 47 passed and the ONNX one was skipped. The UE groups LegacyPBR, UnrealRed.Graphics, Import and Campaign gave 76 passes and one failure, `OriginalProjectedShadowMovingReceiverWorld`, which has failed since at least 18 December 2026 and concerns the Original look. The ONNX test uses a generated network to check model integration and scale behavior. No trained super-resolution model was evaluated.

| Check | Observed result |
|---|---|
| Unguided worker, native resolution, previews off | 1,000 real TGA inputs in 35.38 s, zero errors, 853 flagged for review |
| Inventory-guided world publication | 317 instances, one lean master of at most 635 pixel instructions, 317 bindings, all verified after reloading. The enhanced library passes the same check |
| Eight validation cases | Exact alpha after round trip, maximum mean absolute RGB error 1.33% of full scale, no increase in measured wrap discontinuity |
| UE comparison | 48 nonblank views, six compiled masters, 2,170,792 bytes of full texture mips excluding shared maps |
| Synchronized 384² capture and readback | Median 6.14 ms and 95th percentile 26.40 ms, including CPU overhead |

#### In levels

Measured on 28 December 2026 at 1600×900 with Substrate on, four cameras per level, with the native library `R_C4ADD2214B4DA3FBAE4DC4AEDDC300A4`, against the game's usual Unreal look.

| Level | Picture covered | GPU change, mean | Largest difference between repeats | Brightness | Why the rest is not covered |
|---|---|---|---|---|---|
| dm02 | 66% | +0.20 ms, then −0.59 ms when repeated | 0.83 ms, 1.36 ms | 0.992–1.000 | tile joints 32% |
| l1s1 | 99.7% | −0.32 ms | 0.64 ms | 0.998–1.002, one view 0.917 | |
| l2s2a | 57% | −0.54 ms | 0.63 ms | 0.961–1.005 | not in the library 38% |
| dm17 | 54% | −0.85 ms | 0.91 ms | 1.000–1.022 | tile joints 34%, not in the library 10% |
| train01 | 51% | −1.34 ms | 1.15 ms | 0.972–1.001, one view 1.106 | not in the library 41%, sky, liquid or see-through 8% |
| l4s2 | 66% | −0.47 ms | 1.20 ms | 1.000–1.031 | not in the library 25%, tile joints 9% |
| l3s2 | 59% | −1.76 ms | 0.99 ms | 1.000–1.005, one view 0.904 | not in the library 25%, models without level materials 14% |

Read the changes as no extra cost: most are no larger than the difference between repeats. The previous library gave dm02 −0.52 ms straight after the repeat above. The three views listed apart have a single odd shot among their four, so they show changing scenes and not the materials. One train01 view is steadily about 2.6% darker, also with the previous library.

**Bare rock is matte.** The game's own material gives bare rock a roughness of 0.97 and no specular, because any shine glares at low angles. The library first missed that rule and gave rock 0.71 and a specular of 0.45, which made the floor and rock in l4s2 visibly lighter. Average brightness of one stretch of that floor, out of 255:

| Usual look | Library before | Roughness 0.97 only | Roughness 0.97, no specular |
|---|---|---|---|
| 32 | 37 | 35 | 32 |

The 30 rock textures use both values. The maps and parameters of the other 287 are unchanged. The enhanced library was rebuilt the same way, and again only the 30 rock textures changed. The same floor went from 39 to 32.

**Enhanced library.** `R_6E11712F504737E75C4F82BF49031D92`, measured 28 to 29 December 2026 with the same settings and cameras:

| Level | Picture covered | GPU change, mean | Largest difference between repeats | Brightness |
|---|---|---|---|---|
| dm02 | 66% | +0.19 ms | 4.98 ms | 0.994–0.998 |
| l1s1 | 99.8% | +0.31 ms | 1.45 ms | 1.002–1.012, one view 0.923 |
| l2s2a | 57% | +0.55 ms | 1.85 ms | 0.972–1.005 |
| dm17 | 54% | +0.16 ms | 0.20 ms | 0.984–1.022 |
| train01 | 51% | +1.41 ms | 2.63 ms | 0.972–1.001, one view 1.092 |
| l4s2 | 66% | +0.66 ms | 0.30 ms | 1.000–1.037 |
| l3s2 | 59% | +0.17 ms | 0.68 ms | 0.997–1.004, one view 0.953 |

Expect roughly 0.2 to 1.4 ms more than the usual look. The views listed apart differ about as much between repeats.

**Bare metal is at most 30% metallic in Red Faction libraries.** The enhanced library first made chrome up to 95% metallic, which left a chrome pillar in dm17 much too dark. The cap changed five chrome textures and nothing else. It applies with `--convention redfaction` and gives way to a reviewer's mask. Average brightness of the pillar, out of 255:

| Usual look | Native library | Enhanced before | Enhanced with the cap |
|---|---|---|---|
| 109 | 108 | 74 | 94 |

The rest of the gap probably comes from the enhanced master, not the maps. It adds the level's baked light to the diffuse color, from which the metallic share has been taken, while the lean master uses the full color.

The report leaves out the top 125 rows, where the HUD and radio messages are. With only 90 left out, a message in one of two pictures looked like half the fine detail was lost.

Substrate itself is the larger cost: with one earlier library in both runs and four cameras, dm02 took 30.9 ms on average with it and 25.2 ms without, and l1s1 21.3 ms and 19.0 ms.

The first published library covered none of either picture, because lightmapped surfaces were refused.

On 100 textures labelled by eye before their names were seen, the classifier accepted the right family for 60 of the 68 with a clear family and a wrong one for 6. It made none of the 100 bare metal, and refused 6 of 8 pictures of objects. On the 27 the earlier rules had also processed, the right answers rose from 11 to 18 of 19 and false bare metal fell from 11 to 0.

Reproduce the unguided pilot with `python3 Plugins/LegacyPBR/Tests/throughput.py`. It selects the first 1,000 decodable, nonempty project map TGAs with dimensions from 3 through 256. Repeated runs reuse cached maps. Timing covers the offline batch through report publication and excludes Unreal asset generation. The high review rate reflects ambiguous artwork. Treat filename and inventory classifications as priors and use reviewed masks for uncertain cases.

The source sphere is a neutral reference material with the source texture. Its glass reference is opaque. Inspect the checkerboard behind reconstructed glass for transmission. The comparison does not reproduce the original game's shader. The Metal shader maps reported maximum pixel instruction counts of 734 for legacy opaque, 1,936 for enhanced opaque, 1,984 for enhanced opaque with POM, 1,928 for enhanced masked, 3,326 for maximum with POM and 7,583 for enhanced glass. These maxima span compiled variants. Profile glass and high-detail surfaces in representative scenes before enabling them broadly.

The local data came from UnrealRed and a constructed mixed-material case. Morrowind-specific art, interactive editor workflows, runtime weather integration in a level, the maximum profile in a level, glints, tessellation, RVT and packaged builds require separate validation.
