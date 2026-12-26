# Original and Unreal systems

Project direction updated 2026-09-04, America/New_York.

UnrealRed consists of two experience systems:

- **Original** reconstructs the original Red Faction experience using the decoded evidence in `reversed/ida/RF.i64`. This includes gameplay, graphics, physics, AI, animation, audio and mission behavior. An approximation or undecoded behavior must be identified as such; running in Unreal Engine does not make an approximation retail-verified.
- **Unreal** upgrades that foundation across gameplay, graphics, physics and other systems, pursuing the highest practical visual quality and richer behavior supported by the target hardware. Modern lighting, PBR, enhanced combat AI and Chaos physics belong here. Intentional improvements do not need to mimic every RF renderer or engine limitation.

Both systems read the user's original game install through one shared virtual filesystem and asset-streaming layer. The existing `ERedFactionExperience` profile coordinates graphics, glass, asset destruction, GeoMod and respawn selection. Its label does not establish complete implementation across all gameplay domains. The independent Alt AI developer override remains available for comparison; Original fidelity checks must record its value. A source-file selection, archive mount, mod override, decoding fix or stale-read correction applies to both experiences.

## Implementation rules

1. Keep decoded RF data and behavior identifiable before applying an Unreal enhancement. Preserve source identity, authored values and the decoded ordering needed by Original.
2. Make upgrades explicit at the experience or subsystem boundary. An Unreal setting must not silently change Original material equations, AI admission or physics behavior.
3. Resolve all RF assets from the selected install and active mount generation. A cached logical filename alone is not a source identity. Reject stale asynchronous results after source change or cancellation.
4. Preserve RF's decoded logical-name case folding and mount precedence while respecting the host filesystem's physical-file identity. Source-derived PBR maps require the matching source content.
5. Treat streaming optimizations as changes in scheduling and retention, not permission to mix assets from different installs, mods, worlds or generations.
6. Verify Original changes against concrete RF.i64 addresses, bytes and decoded contracts. Verify Unreal changes for quality, stability and performance independently; retail fidelity is not the acceptance criterion for an intentional upgrade.
7. Record limitations honestly. Headless tests establish logic and data contracts. Visual comparisons, packaged execution and independent network processes establish different properties.

## Shared foundation and experience boundaries

| Area | Shared foundation | Original | Unreal |
|---|---|---|---|
| Asset access | Selected install, RF mount precedence, content identity, cancellation and bounded caches | Authored source assets | Authored source assets plus validated upgrade assets |
| Materials and lighting | Parsed geometry, UVs, textures, authored light records | Decoded RF equations and byte/alpha ownership | Modern lighting, PBR, exposure and atmosphere |
| Characters and missions | Authored identities, geometry, animation data, event ownership | Decoded gameplay/AI contracts | Enhanced gameplay/AI behind explicit selection |
| Physics and destruction | Authored surfaces, source topology, authority and replay identity | Decoded RF admission/lifecycle | Chaos and enhanced physical presentation |
| Validation | Build, decode, source isolation and lifecycle tests | RF.i64 contracts and matched retail observations | Hardware quality, performance and upgraded behavior |

The [correction plan](../reversed/reports/unrealred_correction_pass_plan_rf_i64_20260904.md) remains the work breakdown. The [current implementation result](../reversed/reports/unrealred_correction_implementation_20260905.md) records the completed subset and remaining decode or validation dependencies.

The [Unreal graphics implementation](../reversed/reports/unrealred_unreal_graphics_pipeline_implementation_20260905.md) adds current-pose shading, texture-group sampling, normal-aware roughness processing, corrected modern light transforms and budgets, and hardware-aware indirect lighting. Its report records engine, content and runtime validation separately from RF fidelity.

The Unreal look holds a frame rate by adjusting its internal rendering resolution between 50 and 100 percent of the window; TSR scales the picture up. `RF.UnrealFrameRate` sets the target (60 by default) and 0 renders in full. Original always renders in full. A dynamic-resolution value typed into the console keeps precedence.

The [Unreal combat AI guide](unreal_combat_ai.md) describes the improved Alt AI weapon decisions, perception, tactical movement and synchronization. Its [implementation report](../reversed/reports/unrealred_unreal_ai_implementation_20260905.md) records the shared runtime navigation correction and integrated validation.

The [weapon recovery extension](../reversed/reports/unrealred_unreal_ai_scavenging_implementation_20260905.md) adds visible, reachable dropped-weapon decisions for free-roaming Alt AI enemies and corrects shared drop lifetime and reload/pickup transactions. Authored mission loadouts remain excluded from autonomous recovery.

The [engine lifecycle correction](../reversed/reports/unrealred_ue_integration_correction_20260905.md) preserves consumed pickup state and respawn progress across stream reentry, initializes dropped-weapon replication at the correct actor boundary, and preserves character movement and tick ownership across pause, death, respawn and controller reuse. These corrections apply to both experiences.

The [Unreal AI decision continuation](../reversed/reports/unrealred_unreal_ai_decision_continuation_20260905.md) adds fair bounded weapon searches, decisions from admitted sight snapshots, delayed-hearing listener cleanup and protection for replacement investigations submitted during movement callbacks.

The [Unreal AI engagement continuation](../reversed/reports/unrealred_unreal_ai_engagement_20260905.md) corrects cover arrival ownership, observed advance goals, callback-safe weapon acquisition, stationary pickup recovery and projectile-origin consistency, with real engine perception coverage.

The [Unreal AI movement and recovery correction](../reversed/reports/unrealred_unreal_ai_recovery_20260905.md) binds investigations to their active character and request, preserves controller retirement through nested callbacks, restores perception on world reentry, and prevents unusable navmesh-edge drops from blocking collectible alternatives.

The [Unreal AI reload tactics continuation](../reversed/reports/unrealred_unreal_ai_weapon_tactics_20260905.md) adds cover selection during exposed ranged reloads and retains already reached cover while it still protects the character, until the equipped weapon's pending reload commits. Shared reload timing, ammunition and completion rules remain unchanged, as does the Original AI backend. This tactical upgrade does not establish universal parity with RF reload durations determined by body animations. Both builds, 372 full-suite tests (36 with warnings), 14 targeted Metal tests and both packaged menu startups passed; the report records the remaining campaign and timing limitations.

The [Unreal AI shot admission continuation](../reversed/reports/unrealred_unreal_ai_shot_admission_20260905.md) validates actual spread and hitscan contacts before fire commits and adds projectile movement collision responses to clearance. Original keeps its existing firing admission and shared weapon rules. The pass also repairs a shared projectile tick dependency cycle so actor admission runs before movement on both backends. Both builds, 374 full-suite tests (38 with warnings), 16 targeted Metal tests and both packaged menu startups passed. Gravity and whole-fuse projectile prediction remain separate work.

The [Unreal AI melee contact continuation](../reversed/reports/unrealred_unreal_ai_melee_contact_20260905.md) prevents damage to a target that silently moved away and closes the melee stopping gap. It retains authored AI reach, shared damage scaling and Original melee behavior. Both builds, 375 full-suite tests (39 with warnings), 17 targeted Metal tests and both packaged menu startups passed; full RF delayed melee/contact parity and campaign battles remain unverified.

The [Unreal AI target retirement correction](../reversed/reports/unrealred_unreal_ai_target_retirement_20260905.md) rejects terminally released targets and PlayerState-only ownership while preserving movement decisions created by cleanup callbacks. Original admission and shared weapon rules remain unchanged. Both builds, 377 full-suite tests (40 with warnings), 19 targeted Metal tests and both packaged menu startups passed. Same-actor reversible stream reentry and possession cycles between observer queries still require coordinated target-lifetime handling.

The [destroyed-target continuation and build](../reversed/reports/unrealred_unreal_ai_destroyed_target_20260920.md) preserves the selected target's weak identity after destruction so its owned movement can retire without canceling unrelated or replacement routes. This remains an Unreal integration correction; Original rules are unchanged. Both Development builds, 378 full-suite tests (40 with existing warnings), 20 targeted Metal tests and both offscreen packaged menu startups passed. The report links the packaged Mac application and preserves the incomplete first windowed startup attempt.

The [mission animation implementation](../reversed/reports/unrealred_mission_play_animation_20261013.md) adds standalone canonical and filename `Play_Animation` dispatch from fresh RF.exe evidence. The 48 captured campaign events all use the filename branch. Scheduler suppression, action reset and persistent custom-loop ownership are kept distinct; retail preload ownership, AI cancellation, save/restore and network replay remain separate work.

The [AI route animation ownership correction](../reversed/reports/unrealred_ai_script_animation_release_20261013.md) distinguishes retained filename and automatic-idle owners during Goto/navigation cleanup. It releases custom loops, preserves inactive owners and held endpoints, and restores all four idle slots with the retail AI deadline. The separate combat-transition suppression release remains open pending its full admission context.

The [When_Dead implementation](../reversed/reports/unrealred_mission_when_dead_20261013.md) adds standalone autonomous monitors for admitted entity/event owners. Source object retirement is distinct from combat-dead state, reversible streaming removal and the visible corpse handoff. Explicit activation follows normal forwarding/delay rules independently of the one-shot monitor. Clutter, trigger, mover and unresolved target ownership remain open.

The [clutter/trigger mission continuation](../reversed/reports/unrealred_mission_when_dead_targets_20261013.md) extends `When_Dead` to admitted type-4 source clutter and ordinary type-5 mission triggers. A separate logical timer preserves the 75 ms corpse branch across visual pipelines. Forward enablement clears only disabled state and preserves limits, cooldowns and exhaustion, including existing occupants. The shattering visual selector now follows RF's damage-index-above-two branch. Mover and unresolved target ownership remain open.

The [moving-group decode and import](../reversed/reports/unrealred_mission_mover_layout_20261013.md) adds verified version-180 mover records, raw parameters, sound pairs and ordered UID lists. First-key identity blocks incorrect auxiliary-object fallback. All 253 captured `When_Dead` target edges now resolve to a source family; five point to movers. Geometry binding, moving collision, RF timing and runtime mover admission remain open.

The [moving-solid import continuation](../reversed/reports/unrealred_mission_mover_geometry_20261013.md) retains type-9 geometry from live section `0x00002000` and extracts mesh sections with the verified solid-local pose conversion. All 762 captured solids and 770 mover attachment edges are accounted for, including eight solids with two mover contributors. Runtime component construction, composed movement and collision remain open.

The [mover motion core](../reversed/reports/unrealred_mission_mover_motion_core_20261013.md) implements linear/rotating timing, frame-order arrival rules, waits, trigger reversal and additive multi-mover offsets with last-contributor orientation. It emits ordered key-event, sound and pickup-gate requests. The following world-owner and effect-delivery passes integrate these outputs; the activation continuation below connects ordinary standalone event and trigger links.

The [moving-geometry world owner](../reversed/reports/unrealred_mission_mover_world_20261013.md) connects full-level imports to registered procedural solid meshes, a separate pre-physics actor, generation-scoped motion and effect queues, graphics refresh, pause and teardown. Engine-world checks cover transformed triangle collision and character movement-base tick ordering. Runtime motion can be exercised through this owner; startup trigger integration, general object attachments and portal effects remain pending.

The [mover effect continuation](../reversed/reports/unrealred_mission_mover_effects_20261013.md) delivers ordered key events, pickup eligibility and positional sound through the current imported level generation. Pickup gating survives rebuilds and rechecks existing player overlaps on the next timer tick. RF sound resource byte `+0x3E` is a looping selector derived from `bluebeard.bty`, correcting the earlier streaming interpretation. Mover audio uses that metadata; shared voice-pool parity and audible output remain unverified.

The [mission activation continuation](../reversed/reports/unrealred_mission_mover_activation_20261013.md) admits current-generation movers into existing standalone event graphs and direct spatial-trigger links. Switch off calls the decoded stop operation; Switch on starts motion. Delayed events retain the originating trigger UID, and arrival events carry the mover UID. The [door occupancy continuation](../reversed/reports/unrealred_mission_mover_occupancy_20261020.md) supplies live entity and ordinary-corpse inputs from the retained trigger, independently of interaction eligibility. It preserves RF fast-distance sphere tests, inclusive boxes, entity-first endpoint checks, closing reversal and one-second corpse retirement. The [specialized event continuation](../reversed/reports/unrealred_mission_mover_events_20261020.md) implements Reverse_Mover, Mover_Pause and Modify_Rotating_Mover, including delayed reverse handlers, direct-only targets and duplicate percentage changes. The [startup correction](../reversed/reports/unrealred_mission_startup_20261020.md) fixes serialized trigger fields and runs supported startup actions after entity initialization and before final mover child composition. Protected-corpse flags, unsupported startup event domains and activating-object side effects remain separate work.

The [Invert event continuation](../reversed/reports/unrealred_mission_invert_20261020.md) implements RF type 3 in both directions. Direct disabling stops movers; ordinary reverse propagation through a nested event still suppresses mover stopping. Ordered duplicate targets, delayed inversion and source context clearing are retained. Unsupported downstream event families still prevent admission of their full chains.

The [mission protection continuation](../reversed/reports/unrealred_mission_protection_20261020.md) adds Make_Invulnerable common flags, ordinary damage rejection with forced-damage bypass, persistent expiry, player-name handling and wrapped millisecond deadlines. Explicit protection overrides survive clutter presentation rebuilds. The same decode pass establishes UnHide's deferred 500 ms visibility checks and common-object reactivation dependencies; UnHide execution remains pending.
