# Lighting upgrade plan (Unreal look)

Analysis of 31 December 2026. The findings come from reading the source and the game's level files.
**Only phase 1 has been checked in a running game**, so every other new value below is a starting
point to calibrate, not a finished setting.

The Original look is not part of this plan: it reproduces the 2001 renderer and should stay as it is.

## Phase 1 status: built, off by default

`RF.LightingPhase1 1` in the console turns it on, 0 turns it off; the picture follows at once. It
affects the Unreal look only. Code: `RedFactionLightingPhase1.cpp`.

- Lamp colours are decoded from sRGB. Room and level ambient get the decoded tint but keep their
  brightness, because exposure and fill light are fitted to it.
- Exact duplicate lights are lit once. If a script turns one of a pair off, the other still shines.
- Dead lights needed no work: disabled and zero-brightness lights were already left out.
- Grade saturation goes from 1.1 to 0.9 while the switch is on. The gain stays at 1.4, since average
  picture brightness changed by less than 1%.

**Measured** on five levels with the final grade, against the Original look from the same cameras.
11 of the 15 views count: the others show a different scene or were not captured again.

- The change is small. Average brightness stays within 1%.
- **On average it does not bring the picture closer to the Original.** Tint error is 0.100 with the
  switch off and 0.104 with it on. dm02 and l5s2 get clearly closer (0.064 to 0.029), while l17s1,
  l8s1 and ctf06 get further away.
- Tests: 131 pass with the switch off and with it on. `OriginalProjectedShadowMovingReceiverWorld`
  fails both ways; it already failed in logs of 22 December.

So finding 1 below was ranked too high. The decode is correct colour handling and makes coloured
lamps richer, but whether it looks better is a matter of taste.

To repeat the comparison, add `-RFAuditSwitch=RF.LightingPhase1 -RFAuditSettle=4` to the audit run
described in `docs/legacy_pbr.md`. Files named `current` have the switch off, `legacy` on.

## Files

| File | Contents |
|---|---|
| [light_audit.csv](light_audit.csv) | One row for each of the 22,293 placed lights: authored values, today's intensity, proposed correction, flags |
| [level_summary.csv](level_summary.csv) | Per level: light count, ambient colour, shadow-eligible lamps, count per class |
| [extract_lights.py](extract_lights.py), [audit_lights.py](audit_lights.py) | Regenerate both CSVs from the game's VPP files |

The extraction matches the engine's own dumps in `reversed/` for all 18,595 lights on the 75 levels
that have one (uid, type, intensity, and range for point and spot lights). The other 19 levels were
read the same way but have no dump to compare with.

## What is placed

No `.umap` holds lights. All of them come from the RFL level files and are spawned at run time by
`RebuildSpawnedLevelLights`.

- 94 levels, 22,293 lights: 12,936 point, 6,946 tube, 2,411 spot.
- Median range 3 m (point), 2.25 m (tube), 9 m (spot).
- 92 levels have more than 32 lights, which is the per-view shadow budget.
- All but 2 lights are authored as constant. The changing-light code has no authored data to drive it,
  so apart from scripted switching, no lamp in the game flickers or pulses by itself.

## Findings, in order of expected visual impact

### 1. Lamp colours are washed out
`Light.Color.ReinterpretAsLinear()` (`RedFactionImportedLevelActor.cpp:50731` and `:50797`) hands the
authored display-space bytes to the renderer as linear light. An amber lamp authored as
(252,176,101) lights a white surface like (254,217,170). 14,469 lights (65%) are saturated enough to
show it. The room ambient colour does the same (`:4304`).

**Fix:** decode sRGB (`FLinearColor::FromSRGBColor`). Median brightness of the lamp colour becomes
0.96 of today's, mean 0.88, so it is mainly a hue change, but saturated lamps get darker. Retune the
colour gain (1.4) and saturation (1.1) in `ConfigureUnrealSourceColorGrade` afterwards.

**Catch:** 3,711 lights are a pale yellow-green such as (248,252,184). Decoding makes the green more
visible. The CSV gives a warmer alternative in `review_linear_rgb`; compare both against the Original.

### 2. Lamp power ignores range above 2.5 m
`ReachIntensityScale` is `clamp((range / 2.5 m)², 0.02, 1)` (`:50659`). Above 2.5 m it is always 1,
so a 3 m wall lamp and a 30 m hall light of the same authored brightness emit the same power. With
inverse-square falloff the large one gives about 1/100 as much light at 10 m as at 1 m, so large
rooms read as a bright spot under the lamp and murk beyond it.

**Fix (column `new_power_factor`):** above 2.5 m multiply by `clamp(range / 4 m, 0.75, 4)`.
2,327 lights gain at least 2x, 3,796 lose up to 25%. A full square law would be 100x at 30 m and burn
out nearby walls, so the linear ramp is a deliberate compromise.

### 3. Fill lights are treated as lamps
534 lights exist only to lift a room (names containing Fill, Ambient, Brightenfaces or Under, or
range of 15 m and more at low brightness). They get an inverse-square hot spot, specular highlights,
volumetric glow and can take shadow slots, although there is no lamp there.

**Fix:** non-inverse-square falloff (exponent 2), no specular, no volumetric, never ranked for
shadows. Their intensity uses a different unit in that mode and must be calibrated by eye.

### 4. Shadow slots are not reserved for real fixtures
`UpdateRuntimeShadowSelection` (`RedFactionImportedLevelActorShadows.cpp`) gives 32 slots (16, 11 or
7 in the headset) to lights ranked by intensity and reach, whatever they are. Lamps without a slot
pass through walls.

**Fix:** rank only lights marked `new_shadow_eligible` (mine lamps, tubes, panels, spots, floods and
practicals with 3 m range or more). Do not raise the budget: the comment there says more slots cost
frame time without changing the picture on the levels tried.

### 5. Metal and polished floors have almost no highlights
`RuntimeLightSpecularScale` is 0.06. It was lowered to stop white dots on floors, and shadowed lamps
are clamped to a 2 cm source to keep dots off the held gun. Together they flatten the PBR materials.

**Fix:** set specular per class (0.2 to 0.5, column `new_specular_scale`) and prevent the dots with a
roughness floor on level materials. This is the riskiest change: try it on one level first.

### 6. Lamps are moved away from their fixtures
`UpdateUnrealLightPlacements` moves lamps up to 1 m off walls, and moved lamps drop to as little as
35% power. Pools of light and shadows then do not start at the visible fixture.

**Fix:** reduce the clearance to about 25 cm for lamps with a fixture (names ending "- L"), keeping
today's power reduction only for lamps that still produce a burn spot.

### 7. Baked light stays when a lamp goes out
Lightmaps are added as emissive at 0.40 (`ModernLightmapEmissiveFloorStrength`). It hides weak live
lighting, adds light twice, and does not follow a lamp being switched off.

**Fix:** after 1 to 3, lower it step by step (0.40, 0.25, 0.15), checking the dim rooms of dm02.

### 8. Smaller items
- **Exposure:** auto exposure may range from -1 to 10 EV100, which can lift dark mines toward grey.
  Measure on a few levels before narrowing it.
- **Bounce light:** on Mac this is screen-space only, so light from off screen does not bounce. Keep
  the ambient skylight; do not count on bounce to fill rooms.
- **Muzzle flash:** an existing comparison image (`Saved/ScreenshotRecreation/side_by_side.png`,
  24 December) shows a weaker warm tint on the surroundings than the Original. Recheck on the current
  build.
- **Data:** 23 exact duplicate lights (skipped in phase 1) and 5 with zero brightness or disabled
  (already skipped).

Leave alone: the Mars sky and day cycle, level fog, and the baked-lamp glow and halos.

## Correction rules per class

| Class | Lights | Unshadowed source radius | Shadow eligible (3 m+) | Specular | Volumetric |
|---|---:|---:|:---:|---:|---:|
| tube_fixture | 6,808 | 3 cm | yes | 0.5 | 0.2 |
| mine_lamp | 3,769 | 8 cm | yes | 0.5 | 0.6 |
| practical | 3,726 | 12 cm | yes | 0.35 | 0.3 |
| accent | 2,712 | 4 cm | no | 0.2 | 0 |
| signal (red bars, warnings) | 2,242 | 3 cm | no | 0.3 | 0.2 |
| spot_fixture | 1,523 | 6 cm | yes | 0.5 | 0.8 |
| fill | 534 | 40 cm | no | 0 | 0 |
| flood | 529 | 20 cm | yes | 0.5 | 1.0 |
| office_panel | 341 | 25 cm | yes | 0.5 | 0.1 |
| glowstick | 104 | 2 cm | no | 0.3 | 0.3 |
| off | 5 | | no | | |

Classes come from the authored names, then type and range. 10,379 lights are just named `Light`, so
theirs rest on type and range alone and are the ones most likely to be wrong.

## Immersion additions (optional, not in the CSV)
These go beyond the authored level design.

- A 2 to 4% slow variation on mine lamps and lanterns.
- Irregular flicker on a few lamps per mine level, never on the only lamp of a room.
- Pulsing red bars while a level alarm is active.

Changing a light's intensity every frame has a render cost, so cap this to lamps near the player.

## Implementation shape
1. Put the class rules in one function used by `RebuildSpawnedLevelLights`. Do not load the 22,293
   rows at run time.
2. Add a small override file keyed by level and uid for the exceptions found while calibrating.
3. Put each fix behind a console variable so old and new can be compared in place.

| Phase | Findings | Risk |
|---|---|---|
| 1 | Colour decode, duplicates and dead lights | Low; needs grade retune |
| 2 | Power curve, fill class, shadow eligibility | Medium |
| 3 | Fixture placement, lightmap floor, exposure | Medium |
| 4 | Specular and roughness floor | High (dot artefacts) |
| 5 | Immersion additions | Optional |

Automated lighting and graphics tests assert several current values and will need updating with each
phase.

## Verification
For each phase take the same viewpoints in Original, current Unreal and new Unreal on l1s1, l5s2,
dm02, ctf06, one deep mine and one outdoor level. Check hue against the Original, that no doorway
shows light through a wall, that dim rooms stay readable, and frame time on the M3 Pro.

## Not covered
- Light positions were not checked against level geometry, so a lamp buried in a wall would not show.
- Vehicle, creature and weapon effect lights were only skimmed.
- The working tree has uncommitted edits, so line numbers may move.
