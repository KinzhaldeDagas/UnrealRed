# Original combat follow-up

This pass extends the [room visibility and evasion work](native_room_visibility_and_evasion.md).
The production mode handlers run on authoritative Original characters with authored AI
state, COMMON identities and a published level. The local MP host adapter for
source-free bots remains separate.

## Collision and cover

- 4025D0 and 4033C0 share AI+294 with the target setter. The timer starts at
  Arm(0). A due query uses the shared CRT draw modulo 200 plus 200. Weapon
  DWORD+616 bit 8 selects mask 0x21 and halves the interval. The fourth pointer
  at RF.exe VA 0x663A9C names the Flags2 token no_fire_through. Otherwise
  the mask is 0x27. The two endpoints are target COMMON+3C and entity+7D4
  (COMMON+3C for a non-entity). A failed refresh cannot reuse old bytes.
- 4D0650 uses radius as a candidate size threshold. The directed route endpoint
  query passes 2.5, mask 1 and no exclusions. The combat caller excludes the
  owner and target. The implementation uses the native roster, physics bounds
  and current mover/world queries. For first-hit boolean queries, solid
  obstruction suffices to prove a hit. The model chain still needs 564D20 and
  564BD0 for intersecting entities, clutter and corpses. Authored clutter
  currently prevents certifying a clear path. Inactive state uses the existing
  mission adapter. No Unreal visibility trace fills a missing result.
- 52F1B0 applies the internal 0x400 face-owner rejection to both combat masks.
  A miss against all otherwise eligible faces proves a miss after rejection.
  A possible hit with missing owner type or byte 152 remains unavailable.
  Consequently this pass does not establish full live combat probe coverage.
- 405E00 checks standing obstruction first, then cyclic slots 9/8. Lowering
  uses cached F74 only for matching gameplay and model class names. 436100
  copies crouched XYZ into the retained body and advances its revision.
  Radius, spring values and immutable constructor body remain unchanged.
  This covers the sphere mutation only. Full entity stance bit publication,
  4D9960 support/fall response, action pose and timestamp remain open.

## Route and weapon state

40F320 uses the reached node as a hint. 40DF30 chooses threshold 4 for an
entity target and 0 otherwise. The graph now returns node identities alongside
coordinates. The initial two-node route is valid. A reached-segment rebuild
requires more than two entries to resume with previous/current 1/2. A shorter
result arms AI+230 for 1000 ms and resets the route. The interpolation finish
publishes both hints. Ordinary advance and panic renewal are excluded from this
branch. Movement uses the existing host steering adapter.

Mode 12 stops on a nonnegative route result. Negative results release secondary
and arm AI+23C. When the required probe, facing and stance values are available,
the cover timer uses the recovered 1500–2500 ms interval. Only the clear-to-set
edge of flag 0x4000 requests an equipped weapon reload, after arming the timer.

Open work includes mode 7 reaction and AI+250 expiry, short-route 40ABE0,
mode 12 default-route entry, mover waits, active multiplayer route weapon
dispatch, muzzle corridor 670, activity and range effects, movement-dependent
aim and 401670. Unsupported prefixes may leave the existing host combat path
in control. A controlled branch test does not establish those gameplay effects.

## Evidence

The HDD working copy at `tmp/native_evasion_runtime_20261220/RF_work.i64`
retains new comments for 40F320, 4D0650, 405E00 and 52F1B0. The
`combat_follow_annotations.json` and `combat_follow_verification.json`
files retain prior text and reopened comment and PE byte checks.
