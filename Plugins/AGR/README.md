# Adaptive Geometric Reconstruction (AGR)

Turns old low polygon assets with one painted texture into surfaces with real depth. It reads the picture, finds stones, mortar, planks, cracks and grain, gives each a depth taken from measured scans, and builds that depth as Nanite displacement or as real triangles. Proportions, UVs and the original texture stay. Source assets are never written to.

Checked against Unreal Engine 5.7.4 (changelist 51494982) source.

## Native Nanite and what this plugin adds

| Part | Whose | What it does |
|---|---|---|
| Runtime tessellation and displacement | **Unreal** | Splits triangles into pixel sized pieces on the GPU and moves them by one number along the vertex normal. |
| Displacement fade, LOD, streaming, dicing rate | **Unreal** | Fades displacement between 4 and 1 pixels, picks clusters by screen error. |
| Lumen, Virtual Shadow Maps, Substrate | **Unreal** | Light the result. Self-shadowing comes from the shadow maps seeing the moved surface. |
| Convex hull generation | **Unreal** | Geometry Script. |
| Height, normals, occlusion, roughness, regions, confidence | AGR | `AGRCore`, plain C++ without engine dependencies. |
| Seam weights | AGR | Nanite tears where normals split. AGR stores a weight in vertex alpha that fades displacement out there. |
| Vector displacement | AGR, **offline only** | Nanite cannot move a surface sideways, neither at run time nor in its builder. AGR solves one offset per welded vertex and writes real triangles, so box corners stay closed and joints can undercut slightly. |
| Adaptive refinement | AGR | Conforming longest edge splits until the height error is met or the triangle budget is reached. |
| Microgeometry below one texel | AGR, **shading only** | A repeating normal plate that turns into roughness before it gets smaller than two pixels. |
| Runtime budget | AGR | Chooses which components keep displacement by size on screen and texture memory. It swaps materials; it does not change Nanite. |

Nanite displacement needs hardware and a shader path that support it. On macOS that is Metal SM6, so start with `-sm6`.

## Modes

- **Auto**: shading if confidence or depth is too low, an offline mesh if more than 35 % of the area lies next to tearing edges, otherwise Nanite tessellation.
- **Tessellation**: source triangles plus rows of small ones along seams (a 12 triangle box of 8 by 6 m became 59,000), Nanite displaces at run time.
- **OfflineMesh**: relief wider than four times `MinEdgeMm` becomes triangles, the rest stays in the normal map.
- **Hybrid**: offline mesh, with the finer rest displaced by Nanite.
- **Shading**: no geometry change.

`Fidelity` scales measured depth: Physical 1, Enhanced 2 (default), Dramatic 3.5. The finest grain always keeps its physical size. Real tiles and planks are only 1 to 3 mm deep, which is hard to see at game distances.

## Use

In the editor, right-click static meshes or textures and choose *Reconstruct geometry (AGR)*. Right-click the resulting data asset and choose *Place comparison in level* to see both side by side. Defaults and run time budgets are in Project Settings, Plugins.

In batches:

```bash
Plugins/AGR/Tools/agr-mac.sh batch MyGame.uproject -Meshes=/Game/Props -Textures=/abs/textures -Config=/abs/agr.json -Report=/abs/report
```

```json
{"defaults": {"mode": "Auto", "maxTriangles": 200000},
 "assets": {"wall01": {"fidelity": "Dramatic", "materials": {"*": "brick"}}}}
```

Unknown options are errors. One failing asset does not stop the rest; the exit code is then 1. Results go to `/Game/AGR/<name>_<hash>`. The hash covers source data, options, reference data and algorithm version, so an unchanged request is reused and a changed one never overwrites an older result.

`agr-mac.sh benchmark` renders original, shading and reconstructed at three distances and measures GPU time. `Tools/report.py` turns both outputs into one page. `agr-mac.sh test` runs the automated tests.

## Measured

Apple M3 Pro, 1600 x 900, Lumen, Virtual Shadow Maps and Substrate on, one 8 by 6 m boulder wall. Whole GPU frame in ms; two passes differ by at most 0.2 (0.5 in one view).

| View | Old wall | AGR shading | Nanite tessellation | Offline mesh, 400,000 triangles |
|---|---|---|---|---|
| Near | 17.4 | 18.5 | 20.7 | 19.6 |
| Along the wall | 15.3 | 16.0 | 18.4 | 16.7 |
| Middle | 14.4 | 14.4 | 15.6 | 15.1 |
| Far | 13.1 | 12.6 | 12.9 | 12.8 |
| Near, shadow redrawn every frame | 17.8 | 19.0 | **36.6** | 20.6 |

Displacement at run time is cheap only while its cached shadow is valid. Under a moving light, or on moving objects, prefer OfflineMesh. It costs disk instead: 27 MB against 7 MB for this wall. Building takes 3 to 20 s per asset after the first.

Shape against 94 real Poly Haven scans, each left out of its own reference data. The score is the correlation with the true height; "brightness" is the usual trick of using the picture itself as height.

| Surfaces | AGR | Brightness |
|---|---|---|
| Masonry (5) | 0.38 | 0.11 |
| Polished stone (6) | 0.22 | 0.06 |
| Brick (6) | 0.13 | -0.12 |
| Ceramic (6) | 0.17 | 0.23 |
| Natural stone (8) | 0.06 | 0.11 |
| Wood (6) | 0.12 | 0.23 |
| All laid surfaces, held out half (18) | 0.21 | 0.03 |
| All (94) | 0.06 | 0.05 |

So AGR is clearly better on walls with joints, and no better than brightness overall. The absolute numbers are low: joints land where they should, the shape of each single stone is mostly invented. The held out half is not perfectly blind, because all scans had been looked at once before the split. `Tools/evaluate.py` repeats this.

## Limits

- One picture does not hold its own depth. AGR finds layout well and guesses shape: see the numbers below before trusting it on wood, metal or concrete.
- Curved roof tiles have no scan behind them. Their depth (about 13 mm before `Fidelity`) is an assumption, and their confidence is lowered for it.
- Pictures that mix materials, such as a metal frame around blocks, get one class. Name it per slot with `materials` if the guess is wrong.
- Only opaque materials are rebuilt. Of a layered material only its main colour texture and normal map are used, on the first UV channel. Tiling set inside the old material is not read; set `tileMm` then.
- Displacement stops at the outer edges of a mesh in Tessellation mode. Use OfflineMesh where silhouettes matter.
- Nanite displacement needs static meshes. Red Faction levels in this project are streamed as procedural sections, so AGR covers props and converted meshes there, not level walls.

## Reference data

`Data/priors.tsv` holds numbers measured from Poly Haven and ambientCG scans, both CC0. No scan images are included. MatSynth was only used to cross-check depth, without its noncommercial entries. `Tools/build_priors.py` refuses other licences.
