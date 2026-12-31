# Physical lamps and the Metal reference

Work of 31 December 2026. Unreal look only, **off by default**.

`RF.LightingPhysical 1` gives the level's lamps candela values and sizes of real lamps, and turns on
the colour handling of `RF.LightingPhase1` with it. 0 turns it off; the picture follows at once.

## How a lamp gets its power

1. The lamp's class comes from its authored name, then its kind and range
   (`RedFactionLightingPhysical.cpp`, same rules as `audit_lights.py`).
2. Candela = authored brightness x 50 lux x range² / 12. That puts as much light into the lamp's
   reach as the original's even falloff does. **The 50 lux is fitted, not measured**: it leaves a
   2.5 m lamp at the 26 cd (about 330 lm) it already had. It is the only free constant.
3. The result is capped at what the real lamp of that class emits.
4. Nearly white lamps with a green or pink cast are moved close to the colours real white lamps have.
   Coloured lamps stay as authored.
5. Fill lights are no fixtures: they keep the power of a 2.5 m lamp and make no glow in fog.

Still not physical: the specular scale (0.06), the dimming of lamps moved off a wall, the 2 cm source
of shadowed lamps, the baked lightmap share (0.40), the ambient light and the exposure range.

`Content/RedFaction/Lighting/LightingProperties.json` holds every figure with its source and how far
it can be trusted. Only the T8 tube comes from a datasheet that was read; the other lamps come from
search summaries of maker and shop pages, and the white-light limit is unverified.
`python3 docs/lighting/validate_photometry.py` checks the file.

## Reference renderer

Unreal's Path Tracer needs ray-generation shaders, which Unreal does not offer on Metal.
`Tools/LightingReference/pathtrace.swift` is a path tracer on Metal ray tracing that takes its place.

```bash
swiftc -O Tools/LightingReference/pathtrace.swift -o /tmp/pathtrace
```

`/tmp/pathtrace --test` checks it against exact answers:

| Check | Result | Exact |
|---|---:|---:|
| 100 cd at 1.5 m | 44.44 lux | 44.44 lux |
| The same from four lamps chosen at random | 44.44 lux | 44.44 lux |
| Closed room, albedo 0.3 | 1.787 cd/m² | 1.786 cd/m² |
| Closed room, albedo 0.7 | 9.733 cd/m² | 9.722 cd/m² |

For a level, add `-RFAuditSwitch=RF.LightingPhysical -RFAuditScene -RFAuditSettle=3` to the audit run
described in `docs/legacy_pbr.md`, then run
`python3 Tools/LightingReference/compare.py <audit folder> "Red Faction" /tmp/pathtrace`.

It traces lamps and their bounced light on diffuse surfaces with one mean colour per texture. It
leaves out sky, fog, glowing surfaces, props and characters. The game's picture is brought back to
light by undoing the fixed colour grade, so its figures are approximate.

## Results

Eight views of dm02, l5s2 and l8s1 (a ninth has no lamps in reach), each compared with a trace of the
same lamps:

| | Off | On |
|---|---:|---:|
| Difference from the reference, after matching exposure | 0.64 stops | 0.81 stops |
| Agreement on which places are brighter (1 is perfect) | 0.76 | 0.73 |

- **The physical lamps are further from the reference**, in seven of the eight views. The game shows
  more contrast than the lamps would really give, and stronger lamps widen that gap.
- **Bounced light is 5 to 17% of the light in dm02 and l5s2, and 25 to 31% in l8s1** with its pale
  walls. Without `RF.BouncedLight` the game has only what screen space provides of it.
- The dark column in dm02's hall is dark in the reference too: there it is the balance between lamps,
  not missing bounce.
- Against the Original look, colour gets closer in l17s1_1, l8s1_0 and ctf06_1 and further away in
  dm02_1, ctf06_0, ctf06_2 and l17s1_2.
- GPU time is unchanged on five levels (within 1.3 ms, 16 to 29 ms a frame).
- Tests: 132 pass with the switch off and 132 with it on. Failing: `OriginalProjectedShadowMovingReceiverWorld`
  (already failing in logs of 22 December).

## Bounced light

`RF.BouncedLight 1` (default 0, Unreal look only) works out the light that walls throw back when
a level loads, and again when walls break or lamps change. It works with either set of lamps. Worker threads trace 128 rays from each point of a
1 m grid, follow five bounces, and hand the result to Unreal as a volumetric lightmap, which level
surfaces and characters read. Open levels get a wider grid, 1.95 m in ctf06.

How close it is:

| Check | Result |
|---|---|
| Closed room, bounced light on the walls | 6.33 lux, exact 6.04 |
| What Unreal draws in that room | 6.29 lux, worked out 6.45 |
| A room behind 1 m of rock | dark |
| Total bounced light against the reference, 8 views of dm02, l5s2, l8s1 | 1.00 to 1.32 times |
| The same with physical lamps | 1.01 to 1.47 times |
| l17s1 and ctf06, which have very little bounced light | 0.56 to 1.80 times |

`compare_bounce.py <audit folder> /tmp/pathtrace` repeats the reference rows. Run `compare.py` first, on
an audit made with `-RFAuditSwitch=RF.BouncedLight -RFAuditScene`.

Difference of the whole picture from the reference, mean of the same 8 views:

| Lamps | Off | On | On, without the glow of the original lightmaps |
|---|---:|---:|---:|
| As before | 0.67 stops | 0.65 stops | 0.96 stops |
| `RF.LightingPhysical 1` | 0.82 stops | 0.78 stops | 0.99 stops |

- **The gain is small.** The Unreal look also shows 40% of the original lightmaps as a glow, which is
  stronger than the bounced light. Without that glow, places no lamp reaches are far too dark, so it stays.
- It is ready 3 to 10 seconds after the lamps are, in the background; the picture has none until then.
  Gathering the level took the game thread 2 to 6 ms on three levels.
- GPU time is unchanged on dm02, l17s1 and ctf06 (medians within 2.1 ms either way).
- 133 of 134 lighting, graphics, import and level damage tests pass with the switch off and on; the
  same old shadow test fails. In the full suite (switch off) 528 of 539 pass.

### During play

The solver remembers what each lamp gives each wall patch, and what each ray hits. A lamp that changes
strength needs no new rays. A broken wall needs them only where they crossed the change. An update ends
up exactly where starting over would: no probe differed in dm02, l17s1 and ctf06 after lamps were
switched and made to flicker, and in dm02 after walls were blown open too.

| Change | On screen after |
|---|---|
| A lamp goes on or off, 6 levels | 0.2 to 1.7 s |
| A wall is blown open, dm02 | 0.5 to 0.6 s (starting over takes 2.6 s) |

- Changes that come during an update wait for the next one. After each there is a rest of 0.25 s, so
  flickering lamps are followed about twice a second, not in every flash.
- Median frame time with 20 lamps flickering is within 0.8 ms of that without. After blasts in dm02 frames
  take about 2 ms longer, with bounced light on or off.
- `-RFAuditChanges`, added to the audit run, repeats these checks. They are the `CHANGE` lines in `run.log`.

Limits:

- Muzzle flashes, explosions and the light let in through blown holes throw no bounced light.
- Light close to a lamp comes out too strong, as the grid is coarse there.
- Sky, glowing surfaces, doors and props neither throw nor block bounced light.
- 45 of ctf06's 70 textures were not found for the reference, which then used grey; its figures are rough.
- Not tried in a packaged build.

## Ray tracing in the game on a Mac

Lamp shadows already use Metal ray tracing on M3 and later. Lumen's hardware tracing stays off: on
Metal it can only read colours from surface cards, which the imported levels do not have.

## Requested but not done

- **Laval, LSPDD, IES Library, Radiance and the two sky models are not used.** Terms were unclear or
  forbid shipping, or the site was unreachable; `reference_datasets` in the JSON lists each.
  Poly Haven, MIT and pbrt have clear terms but are not used yet either.
- Sky, fog, glowing materials, camera exposure and quality tiers are unchanged.
- Spectra are not stored: no measured ones with clear terms were found.
