# PBR material defects (Unreal pipeline)

Audit of the generated StableMaterials PBR sets (317 materials, `Content/RedFaction/PBR`)
and the preview material graph in `RedFactionImportLibrary.cpp`. Only defects are listed.

## 1. Roughness contrast pushed glossy and rough surfaces to opposite extremes (fixed)
The graph scaled roughness around 0.5 by `ModernPBRResponseStrength` (1.20):
`R' = saturate((R - 0.5) * 1.2 + 0.5)`. A painted wall at 0.26 became 0.21 (glossier), dirt/rock at
0.95 became 0.99 (fully matte). This is the "too shiny or matte" report.
**Fix:** roughness no longer uses the response factor (it still scales dielectric specular).

## 2. 42% of materials are glossy painted-metal enamel (fixed)
133 of 317 sets use profile `metal_painted` (roughness band 0.22-0.37, nonmetal). That band comes from a
clean photographed reference plate; on worn RF walls and ceilings it reads as wet enamel. Measured mean
roughness per profile: painted metal 0.30, concrete 0.55, rock 0.56, generic solid 0.66.
Concrete and rock at ~0.55 are also too smooth.
**Fix:** nonmetal roughness is remapped `R' = saturate(0.70 * R + 0.34)` in the material graph
(`PreviewPBRNonmetalRoughnessScale/Bias`), giving painted metal ~0.55, concrete/rock ~0.73-0.74,
dirt ~1.0 (clamped to 1). Metallic texels (bare/rusted metal) keep their generated roughness.

## 3. Generated roughness has almost no per-texel variation (not fixed)
Per-texture roughness standard deviation is 0.002-0.018 (range 0.01-0.13), so every surface of a profile
shares one roughness. Surface detail (scuffs, wear) never appears in the highlights. Fixing this needs
regeneration with StableMaterials or a derived roughness detail map; the remap above does not add detail.

## 4. No local reflection sources for glossy or metallic surfaces (not fixed)
Reflections are screen-space plus one real-time sky capture for the whole level (Metal exposes no ray
generation shaders, so Lumen hit lighting is unavailable; see lighting notes). The code spawns no reflection
captures. Fully metallic bare-metal surfaces (7 sets, metallic 1.0) therefore reflect only on-screen content
and the sky, and look dark in interiors. Needs interior reflection probes.
