# Native acquisition and evasion continuation — December 18, 2026

Implemented in the active Original bot combat path:

- Acquisition uses native BSP/room point queries plus geometry-only sight
  (4D0220 public mask3), not Unreal Visibility collision. It includes current
  type9 moving-solid transforms, including hidden solids, and the native
  see-through-face rules. Character/clutter collision is not an occlusion source.
- Room lookup returns native known NULL separately from an unavailable query.
  There is no nearest-room fallback. A generation/publication/frame change
  invalidates the result before output is committed.
- Multiplayer Original retreat/strafe admission uses native 518510's already
  squared exclusion threshold, exact start-endpoint escape shortcut, and
  inclusive/unordered comparison. Model/class-derived movement radius feeds the
  existing native sphere-clearance provider; missing dimensions do not become a
  capsule fallback. Rejected movement holds the bot without skipping its weapon
  update. Host move intent and lookahead distance remain approximations.

This is **not full native evasion or full canonical room acquisition**.
The native 40DF30 producer resets its embedded route, publishes the shared
request, sets threshold4 only for a resolved retained target, and calls519040.
That query prepares shared node scratch and searches by strict minimum summed
squared edge cost for the first occluded node. Native route count/indices,
first-four parent output, clocks, reference values and partial failure effects
must survive in the same route owner. Periodic host strafe is not this search.
The current directed update explicitly supports only modes2/10; mode7/12 evade
route update and their dispatcher transitions remain unported.

ROOM+352 is a retained renderer visibility field, not an obstruction boolean.
Native486DE0 only returns cached room DWORD0. The mode2 driver still explicitly
reports unavailable visibility outside secondary1. The new point queries do not
manufacture this cache. Canonical COMMON3C / reference7D4 acquisition also needs
native constructor/snapdown and physical publication receipts. Multiplayer bot
endpoints remain the existing host eye/target pose adapter; no actor transform
is relabeled as a native COMMON receipt. These are remaining implementation
requirements, not completed parity.

Fresh CLI IDA disassembly/decompilation and saved additive comments are in the
HDD working copy `tmp/native_evasion_room_20261218/RF_combat_work.i64`.
`verification.json` verifies original executable SHA-256, native function chunks
against the PE, and reopened saved comments. No changes were made to Samsung's
reversed folder or RF.i64. New source names/types were not invented for unknown
native fields. The exact native contracts and remaining gaps are retained in
`tmp/native_evasion_room_20261218/findings.json`.

Changed implementation: `RedFactionImportedLevelActorGeometry.cpp` and its
public query API; `RedFactionBrowserCharacter.cpp` Original acquisition/movement;
`RedFactionNativeDirectedRoute`'s native segment predicate; the opt-in developer
mode runtime probe. Existing mode, bot-count, readiness and cleanup paths remain
in use.

Validation includes the native segment escape/crossing/equality cases and a
live query where an Unreal box blocks Visibility but native acquisition correctly
ignores it, with known NULL room values outside the RFL. The actual Original
encounter must still acquire the player, move laterally/retreat, and deal weapon
damage. This does not establish complete native evade-route execution, x87
bit-identical behavior beyond the supported finite input domain, or live LAN
peer behavior.

Final validation: standalone Mac Development build `Game_NativeAcquisition_20261218_03`
passed with current source hashes and a valid app signature. The complete
headless probe passed in 11.05 seconds, including native segment and geometry
query regressions, live Original target/movement/damage, mode changes, and bot
counts3→40→0→3. The test process exited normally. Evidence:
`Saved/BuildLogs/NativeAcquisition_20261218/validation.json` and `runtime_excerpt.log`.

Subsequent graph-query implementation and current remaining state/cache limits
are documented in [Native avoidance graph execution](native_avoidance_graph.md).
