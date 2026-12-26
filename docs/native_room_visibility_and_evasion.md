# Room visibility and Original evasion, December 20

## Renderer ownership

`RedFactionRoomVisibilitySubsystem` attaches a view extension to each game world.
It uses the submitted game view, level transform and native BSP start room.
`RedFactionNativeRoomVisibility` holds the authored portal graph and per-room values.
A world, level generation, geometry publication or transform change prevents reuse.
The subsystem drops retired levels and releases its extension and states on shutdown.

- 442950 and 51E850 clear byte 352 across authored rooms once per render group.
  UnrealRed uses the engine frame as its group. Additional contributing views
  accumulate visits. NullRHI has no publication.
- 520950, 520F70 and 520FE0 clear per-pass visitation, depth and portal scratch.
  A known null start or a single ordinary room takes the native ordinary-list branch.
  Portal traversal is enabled in this adapter. Sky and detail visits stop before writes.
- 520A70 tests the expanded portal bounds, caches projection per pass, intersects
  each portal with the incoming aperture and restores child depth on return.
  57EBF0 clips all six box faces. The adapter uses UE view matrices and homogeneous
  clip planes. Projection failure invalidates the whole group until its next clear.
- 515AB0 clears the traversal stop byte 64. The loader 545B30 stores liquid in
  byte 388. The adapter only represents the initial stop value. The direct-store
  scan does not rule out other writes via aliases. Scene captures are excluded,
  so the native monitor-world contribution remains open.

`RedFactionBrowserCharacterFacing.cpp` admits a constructor room assignment only
during its verified birth phase. `RedFactionBrowserCharacterPanic.cpp` uses
4044B0's secondary 1 bypass, known null admission, and invisible-room idle deadline
refresh on the explicit Goto path. Later physics room assignments need their own
publication. The current camera query cannot supply a character's cached room.

## Combat transitions

`TickDecodedOriginalAIEvasion` is limited to authoritative Original characters
with an authored AI owner. Existing source-free MP bots retain their graph and
host movement adapter. No additional numeric mode is forced on spawn.

- 406360 uses the retained flinch action, COMMON identity resolution and
  saved-state restore on a missing target. The animation adapter checks the
  resolved action's active record. 437F00 checks the movement descriptor,
  vehicle classification and ground material before the represented 4355A0
  movement reset. The reset still lacks region and reference-matrix writes.
  The route reader distinguishes invalid cursor from a wait with no facing.
  Full motion, 4025D0 probes, 40DF30 route installation, 40B2D0 reaction,
  AI+250 expiry and 405030 follow-through remain open.
- 405E00 requires an ENTITY target. Secondary 1 uses retained 7D4 endpoints
  and public mask 17 over current movers and world geometry. The shared native
  sphere sweep uses flags 0x101 plus the local-coordinate bit. An admitted
  face 0x80 requiring missing texture alpha returns unavailable. Standing
  obstruction sets AI+24C to 2, resets the route, sets flag 0x4000, releases
  secondary and arms the shared AI+23C deadline for 2000 to 5000 ms.
  A failure after a committed write is reported. Interrupted effects have no
  general resume transaction in this handler.
- 4354D0 reads active cyclic registry slots 9 and 8 at entity+974 and +964.
  42F6C0 computes model F74 from standing and crouched sphere Y differences.
  405E00 reads gameplay class F74. The two class pointers may differ.
  Lowered cover, crouch physics, live signed route result handling, firing
  and reload still require their native owners. Mode 12 arrival 409950 calls
  409B90, whose 40EBF0 route request leaves the avoidance threshold zero.

The development probe checks entry and route result decisions, mask separation,
missing alpha, portal traversal, grouped clear/union, failed projection, and
null-start sky/detail exclusions. The live multiplayer encounter tests host
combat. It does not exercise complete authored mode 7 or 12 transitions.

## Evidence

The saved HDD database is `tmp/native_evasion_runtime_20261220/RF_work.i64`.
The renderer, projection and stance annotation manifests retain prior comments.
Their corresponding verification files record 16 reopened comments and 19
function chunks compared against the installed RF.exe. The Samsung reverse
engineering folder and database were left untouched.

## Validation

Mac Development build `Game_RoomModes20_02` succeeded. All 335 captured input
hashes matched and deep strict code signature verification passed. Both
standalone dm01 probes exited normally. NullRHI left visibility unavailable
(11.05 s). Offscreen Metal published three visible rooms out of 66 at the
sampled frame (13.07 s). Both runs exercised the controlled geometry and room
fixtures, bot count changes and Original bot acquisition, movement and damage.
See `Saved/BuildLogs/RoomModes20/validation.json` and the runtime excerpts in
`Saved/BuildLogs/RoomModes20Final` and `Saved/BuildLogs/RoomModes20Metal`.
