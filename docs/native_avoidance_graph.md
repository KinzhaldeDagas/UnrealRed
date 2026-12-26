# Native avoidance graph execution

Original multiplayer bots now execute the recovered519040/518320/518770 query
when direct retreat/strafe admission rejects a segment. The query uses the
shared authored RF navigation scene, native dimension/ground filtering,
50-metre nearest-start bound, optional endpoint hints, native518510 exclusion,
node-to-start sphere clearance, strict minimum squared cumulative edge costs,
and first-occluded-node goal selection. Popped nodes retain queued/closed
semantics. Output retains the first four parent nodes while summing all
cumulative parent costs. Failed searches clear output count and retain the
previous output cost. Source reinitialization or scratch replacement aborts the
query; no Unreal navmesh/AStar path is substituted.

The caller still uses host pose/intent and consumes a graph waypoint through
host movement. Native40DF30 embedded-route reset/request ownership and complete
mode7/12 transitions are not implemented by this query. This is executable
native graph work, not full native evasion parity.

Fresh ownership traces confirmed:

- 51E850 clears only ROOM352 on solid+144 authored rooms.
- 520F70 resets ROOM353 and depth356=255 on world+156 rooms, preserving352.
- 520A70 sets352/353 and updates depth/apertures through portal traversal.
- Mode7 (406360) reacts to route EAX==-1, probes, conditionally rebuilds an
  avoidance route, then follows ordered target/reaction/deadline/speech calls.
- Mode12 (405E00) uses geometry mask17 (internal101), not acquisition mask3.
  Its route result>-1 exits the whole handler before probes/look/fire. Crouch,
  probes,572 deadline,4000 flag and reload effects have independent ordering.

Those cache writers and transition routines were traced and annotated, not
replaced with a blanket visibility cache or a guessed mode switch. ROOM352
publication still needs its renderer/portal-view producer; canonical body room
and COMMON/reference physical receipts remain separate unfinished work.

The HDD working database is
`tmp/native_evasion_room_20261218/RF_combat_work.i64`.
`avoid_ownership_annotations.json` records additive comments and prior text.
`avoid_ownership_verification.json` verifies reopened comments, preserved earlier
analysis, original executable hash, and native bytes. Samsung reversed/RF.i64
were not written.

Implementation files: `RedFactionNativeAvoidGraph.h/.cpp`, navigation scene
friend access in `RedFactionOriginalAIRoute.h`, Original bot movement in
`RedFactionBrowserCharacter.cpp`, and the opt-in runtime probe.

The graph fixture uses five linked nodes, a first occluded goal beyond the
four-node output cap, and independently specified cumulative cost245. It checks
no-cover failure preserving cost, native hint bypass with cost401, and callback
source replacement returning OwnerChanged. The existing probe also exercises
mode changes, bot count3→40→0→3, and live Original player acquisition, movement
and weapon damage. Live obstacle-course avoidance and cross-computer LAN
behavior are not established by this controlled graph fixture.

Validation: Mac Development build `Game_AvoidGraph_20261218_02` passed,
source hashes match and app signature verifies. The extended headless probe
passed in 11.06 seconds and exited with status0. See
`Saved/BuildLogs/AvoidGraph_20261218/validation.json` and `runtime_excerpt.log`.
No Editor, headset session, computer use, or interactive game window was started.

The [December 20 continuation](native_room_visibility_and_evasion.md) updates
the renderer publication and runtime transition coverage described above.
