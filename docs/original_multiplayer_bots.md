# Original multiplayer bot integration

Multiplayer bodies no longer override the selected AI backend with Unreal.
Spawn, skill configuration, pipeline changes and reconstruction preserve the
selection. Original now uses the live multiplayer roster, team relationship,
strict-minimum target selector, directional test, visibility trace, weapon
readiness/fire path, and existing Original host movement/strafe/retreat path.
Unreal remains selectable through the normal AI pipeline controls.

The multiplayer adapter admits only live, currently possessed, ready roster
participants. It does not reuse authored NPC faction -1 as an eligible faction
or treat a stale player-state/corpse as an opponent. Teams remain protected.

This is integration of the existing Original adapter, not complete native RF
multiplayer AI. Player-class bots do not have an authored RFL NPC AI owner.
Their explicit host adapter uses the existing Original profile's 180-degree
field of view and host locomotion instead of inventing native class operands or
constructor receipts. Strafe/retreat movement is still the existing host combat
approximation, not newly decoded native evasion. Native room visibility, full
mode dispatch, all-common target ordering, and multiplayer association/RNG
ordering remain incomplete. No authored campaign admission is relaxed.

Reused evidence: `tmp/combat_engagement_owner_20261214/report.md` and its saved
verification distinguish native local-player helper 0x402840 from mode2
dispatcher 0x4044B0. Existing AIPipeline target selection/direction/friendliness
helpers retain their evidence and are reused; multiplayer roster/team admission
is an explicit host extension. No new IDA findings were saved. The Samsung
reversed folder and RF.i64 are untouched.

The opt-in Development `RFDevGameModeProbe` adds a live Original encounter after
its mode/resize checks. It places an actual bot/player on a controlled collision
floor, pauses the other bots, and observes actual target/LOS, lateral or retreat
motion, and real weapon damage to the player. It does not inject a target, ammo,
weapon grant, sensory stimulus, or damage. Multi-computer replication, complex
obstacle pursuit, and native evasion parity are not established by that check.

Validation: Mac Development build `Game_OriginalBots_20261218_01` passed,
with unchanged source hashes and a valid signed app. The Original headless
probe passed in 11.07 seconds, observing target acquisition, lateral/retreat
motion, and actual weapon damage, plus mode/resize regression checks. See
`Saved/BuildLogs/OriginalBots_20261218/validation.json` and `runtime_excerpt.log`.
The test process exited; no Editor or interactive game window was launched.
