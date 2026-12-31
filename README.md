# UnrealRed

UnrealRed is an Unreal Engine 5.7 project with two experience systems. **Original** reconstructs the original Red Faction gameplay, graphics, physics and related systems from decoded `RF.i64` evidence. **Unreal** upgrades those systems to pursue richer gameplay and the highest practical graphical quality on the target hardware. Both stream Red Faction 1 data directly from the selected original game install. The [Original and Unreal system notes](docs/original_and_unreal_systems.md) define the implementation boundary.

The archive and level assumptions follow the layout used by [Open Faction](https://github.com/rafalh/openfaction): a legal Red Faction install, VPP archives such as `tables.vpp`, `meshes.vpp`, `levels*.vpp`, and `.rfl` level files inside the virtual filesystem.

## What is included

- [Legacy PBR reconstruction](docs/legacy_pbr.md) provides a versioned UE 5.7 editor plugin, an offline texture worker and opt-in material libraries that work with or without Substrate. Use the project inventory to restrict automatic binding to matching world surfaces.

- A clean C++ UE project scaffold targeting UE 5.7.
- Live-selectable `Original` and `Unreal` graphics pipelines. Original preserves decoded lightmap input plus authored RF light records with a non-inverse-square source approximation, `ground_detailmap01.tga` direct-light modulation, bilinear base filtering, distance-faded `shadow01.tga` projected character shadows, linear camera-depth fog, and the decoded `0.7-2.2` display gamma LUT, with no synthetic environment sun/skylight. Unreal uses modern lit materials, inverse-square lights, realistic dynamic shadows, volumetric atmosphere, EV100 eye adaptation, and a restrained decoded-lightmap visibility floor for enclosed rooms and live transitions. Non-Mac targets retain Lumen GI/reflections; Mac deliberately uses screen-space GI/reflections because the procedural world has no software-Lumen distance-field representation. Pipeline switches rebind level materials in place without rebuilding level geometry or collision, and a failed Original material commit keeps the modern illuminated environment active until a retry succeeds. Valid decoded lightmaps are sampled per texel through UV1, with a vertex-color fallback when that source stage is unavailable; generated cavity and debris surfaces retain their own shading. Original uses decoded 1x lightmap modulation, while Unreal retains its deliberate compatibility response. Physical-GPU transition capture remains a release gate. Both pipelines retain authored VBM mip chains and generate box-filtered TGA mip chains; Unreal samples base textures trilinearly.
- A live `Alt AI` developer toggle independent of the graphics Experience selection. Off retains the currently decoded Original RF room/anchor, weapon-readiness, authored attack-range, and action-scheduling path. On enables an authority-owned Unreal combat-intelligence backend: AI Perception sight/hearing/damage memory, stable threat scoring and target hysteresis, distance/ammo/DPS/blast-risk weapon selection, last-known-position pursuit, reachable NavMesh cover/flanking with peer spacing, low-health defensive behavior, friendly-fire and explosive safety gates, and bounded projectile intercept lead. It continues to share RF weapons, damage, GeoMod interaction, meshes, and RFA presentation. The game-instance selection updates live non-corpse enemies in place, applies to future spawns and respawns, and is synchronized through the authority in network play.
- Live-selectable `Original Glass` and `Unreal Glass` physics pipelines. Both remove only the exact authored RFL pane face, retain source texture/material identity, route direct and piercing weapon hits plus bounded radial explosions without circular UnrealGeo cuts, and persist the authoritative break ledger across UnrealGeo replay and replication. Original Glass tessellates the live source pane with RF's decoded `floor(edge_length_RF * 4) + 2` vertex rule (16 vertices per axis maximum), renders persistent `big_glassblast_A.tga` cells, and reproduces directional/radial launch, delayed activation, 3-5 collision settle, reliable 1000 cm/s radial reactivation of pre-existing cells, 384-cell/64-bucket ownership, `Glass Smash` foley, and post-GeoMod moving-cell invalidation. The separate RF clutter branch still emits 16 transient `glasshard_A.tga` particles. Unreal Glass source-fractures the removed pane into thin, textured triangular prisms and simulates them as Chaos rigid bodies using RF Glass material id 9 (`0.5` elasticity, `0.2` friction, `750 kg/m3` density); neither mode swaps the mesh for a pre-fractured model.
- `K` opens the level list at any time. During an intro it stops the movie; as host of a match it restarts the match on the picked multiplayer level with the same bots and limits (Capture the Flag falls back to Team Deathmatch on a level without flags); a campaign level leaves the match first. The player is held at the spawn until the level has collision.
- Multiplayer bodies in the Unreal look: two for every bot, oldest first. The campaign keeps 24, the Original look keeps the five of the original game.
- Lamps in the Unreal look glow where their texture is lit, and lamps with a glare in `effects.tbl` and `clutter.tbl` show Red Faction's halo or light cone, with the original's formulas for size, brightness and viewing angle. Characters, items and other models receive the light around them. Live light sources keep one metre clear of walls, so they no longer burn white spots into them. The Original look shows none of this.
- Bullet casings in the Unreal look fall to the floor and stay for half of the round time (15 minutes in free play and in the campaign, at most 4000). They follow blasted floors and are cleared with the level, the round or the Original look.
- Cook-ready RF preview assets under `Content/RedFaction/Materials`: 18 deterministic surface templates (opaque/masked/translucent x unlit/baked-plus-dynamic/lit x one-/two-sided), `M_RFOriginalLinearFog`, `M_RFOriginalGammaRamp`, and the non-sRGB `T_RFLinearWhite` detail default. The rerunnable `-run=RedFactionBuildPreviewMaterials` commandlet rebuilds those same assets in place, and packaging always cooks that directory.
- A deterministic [StableMaterials PBR workflow](docs/stablematerials_pbr_workflow.md) inventories every extracted RF texture, assigns a conservative semantic and physical surface role, and uses 14 material profiles backed by 13 checksummed real-world Poly Haven references. Its 317 validated native 512×512 sets are deployed as 951 persistent `UTexture2D` assets, 317 canonical material instances, and one cooked soft-reference library under `Content/RedFaction/PBR/{Textures,Materials,Data}`. Assets are grouped into 12 real-world material families and BaseColor/Normal/Properties roles. Static single-frame VBM is supported; animated/multiframe VBM, authored graphics, object/trim textures, atlases, effects, specialized shaders including ice, alpha surfaces, and unresolved faces stay on their authored paths. Original never loads the PBR library. Unreal atomically validates each canonical material plus its cooked texture triad, uses that material as the runtime MID parent for compatible one-sided opaque/lit sections, and preserves specialized parents for two-sided or baked-lighting variants while binding the same PBR maps. Raw generated TGAs remain development inputs and are not staged into shipping builds.
- `URedFactionInstallSettings` so the Red Faction install root can be configured in Project Settings.
- `URedFactionInstallSubsystem` for resolving the install path, enumerating files, and reading bytes/text.
- VPP archive indexing so UE can resolve logical Red Faction filenames like `dm01.rfl` or `tables.tbl`, using RF's verified retail/user-map mount order, case-insensitive later-member replacement, and user-map table protection.
- Importable-asset scanning for levels, meshes, tables, and textures discovered in indexed VPP archives.
- A shared stream manifest and bounded virtual-file byte/texture caches. Mounted archive, registered loose-file and directory changes advance source generations; async reads support cancellation and reject stale publication. Level texture prewarm is asynchronous, deduplicated and bounded by cache/file budgets. Mesh, table, animation, level and texture demand paths share the same selected-install ownership. See the [streaming correction](reversed/reports/unrealred_install_asset_streaming_correction_20260905.md) for metadata-detection limits.
- RFL summary parsing for quick inspection of level headers and section layout.
- Runtime importers for `v3m/v3c` meshes, generic `.tbl` documents, typed `strings.tbl` / `items.tbl`, and `.rfl` levels with static geometry, verified geometry-record-cache summaries, level properties, level info, lights, player starts, MP respawns, entities, items, clutters, and triggers.
- A bounded mission slice for exact `Trigger Event` overlaps and resolved door links, including light, Switch/Delay/Message, countdown, skybox and decoded character-action events. Admitted authored humanoid entities spawn independently of multiplayer respawns, with generation-owned source UIDs, source loadouts/AI fields and RF-verified Life/Armor overrides. Standalone `Remove_Object` supports owned live characters and unambiguous retained ambient/light records. Unsupported owners and event graphs fail before mutation; this is not full campaign ownership.
- A replicated imported-level descriptor publishes the canonical logical RFL, topology-affecting import options, bounded GeoMod replay policy, and a monotonic generation after a successful authority import. Clients reconstruct that level locally and quarantine light/UnrealGeo overlays until the matching descriptor generation is ready; fire, interaction, respawn, burst continuations, and projectile gameplay are generation-gated.
- Server-authoritative weapon admission for remote players: client fire RPCs carry trigger intent only, while the server owns authored burst continuations, cooldown/ammo/reload admission, weapon cycling, the 2.75-second Rocket Launcher lock timeline, and final homing-target selection. A bounded replicated combat snapshot reconciles life, armor, death, multiplayer-rule state, equipped/custom-mode identity, inventory, shared reserves, clips, and reload state; explicit correction also cancels rejected or completed predicted bursts.
- Replicated projectile presentation for remote clients: immutable mesh, glow, trail-emitter, looping flight-audio, decoded impact assets, and the bound level generation accompany movement replication. Sequenced contact/liquid/explosion snapshots drive material Foley, VClips, particles, and decals through a hidden one-second terminal event carrier. Visual presentation no longer waits on a shooter audio host, Foley retries independently, and stale sticky contacts expire; damage, collision, homing, lifetime, and GeoMod remain authority-only.
- `ProceduralMeshComponent` builders so imported meshes and room geometry can be instantiated before writing custom asset factories.
- Every gameplay RFL load now imports the complete non-sky room set into one persistent, spatially partitioned UnrealGeo topology. The destruction developer toggle gates operations without discarding that topology, and imports fail closed if any representable RF-eligible source face is absent. RF GeoRegions, hardness, and decoded face/portal exclusions still decide where and how cuts are admitted; this does not make every rendered polygon destructible.
- `URFReadInstallFileAsyncAction` so Blueprints can stream raw file bytes on a background thread.
- `ARedFactionInstallProbeActor` for quick validation in a test level.
- A Play-mode asset browser UI that can browse for the install folder, scan archives, and spawn level/mesh previews in PIE.

The project is currently a decoding and preview runtime, not a complete campaign or multiplayer replacement. The prioritized implementation boundary is tracked in [the overall gap audit](reversed/reports/unrealred_overall_implementation_gap_audit.md).

The [2026-10-21 trigger Use pass](reversed/reports/unrealred_trigger_use_20261021.md) adds ordered all-trigger Use scanning and standalone auto targeting for captured, living authored sentient characters with the decoded friendliness/range/facing checks. It follows the shared InsideTime and attachment work; runtime-enabled nonsentient/vehicle targets, native multiplayer Use ordering, and full campaign ownership remain open.

## Install path resolution order

The subsystem resolves the Red Faction install root in this order:

1. A runtime override set through `SetRuntimeInstallRootOverride`.
2. Command line argument: `-RFInstallDir="D:/Games/RedFaction"`
3. Environment variable: `RED_FACTION_INSTALL_DIR`
4. Project Settings -> Game -> Red Faction Install

If the selected folder contains a `Data` child with the archive files, the subsystem resolves that child automatically. In practice, the browser can now accept either `Red Faction` or `Red Faction/Data`.

A folder that was chosen and scanned in the browser panel is remembered in `Saved/RedFactionInstall.ini`. With `Auto-Load Last Red Faction Folder At Start` on in the Dev menu (the default), the next start loads that folder directly and continues with the intro movies and the main menu. With it off, the browser panel opens first. `-RFInstallDir` and the environment variable still come before the remembered folder.

To mount an RF mod after the retail and user-map packs, set `ActiveModName` under **Project Settings → Game → Red Faction Install**, or launch with `-RFActiveMod=<directory-name>`. The value resolves only beneath the selected install's `mods/` directory.

## Quick start

Red Faction movies use Bink 1. UnrealRed uses a Bink-capable FFmpeg executable when `UNREALRED_FFMPEG`, the project platform decoder path, or a supported system installation is available, and reuses its decoded cache. Movie playback is optional: a missing movie/decoder, decode failure, timeout, or media-open failure now logs a warning and continues through the same menu, campaign-intro, or trailer completion path. Startup decoding is bounded to 30 seconds; optional movies are bounded to 300 seconds.

1. Open the project in Unreal Engine 5.7.4 and let it generate project files.
2. Press Play. The project now boots into `ARedFactionBrowserGameMode`, which opens the browser overlay automatically.
3. Use `Browse...` or paste either the main Red Faction folder or the `Data` folder, then press `Scan Assets`.
4. Double-click a level or mesh to preview it in the current PIE world, or inspect a table from the right-hand column.
5. When a level has parsed spawn data, the PIE player is moved onto the imported map at a usable spawn point and can walk it with `WASD`, mouse look, `Space`, and `Left Control` to crouch.
6. The browser character now resolves multiplayer characters from `pc_multi.tbl`, loads their meshes from `entity.tbl`, and drives CPU-skinned procedural bodies with Red Faction `*.rfa` state and action clips when available. The player uses the default stock character. Admitted authored humanoids spawn at their own transforms with source identities and loadouts, independently of multiplayer respawns. Additional multiplayer preview enemies use the remaining respawn points and auto-equip random RF weapons and play the decoded stock `respawn.vfx`, weapon pickups from level item spawns can be collected into a real runtime inventory, and parsed level lights now spawn as runtime UE lights during level preview. Multiplayer player respawn allocates a fresh replicated body; an expiring, level-generation-stamped snapshot delivers the age-corrected stock effect to every observer while retaining retail's local first-person suppression. Unpossessed old bodies are retained under RF's decoded global-five ordinary-corpse cap, replicate selected death/corpse action and authoritative animation age, accept explosive-only corpse damage, and share a replicated one-second retirement clock.
7. When a level preview is active, use `Left Mouse Button` or `G` for primary fire and `Right Mouse Button` or `H` for the current weapon's authored alternate mode. Ordinary `alt_fire` launches the alternate shot; `alt_zoom` on the Sniper Rifle and Precision Rifle toggles scoped FOV, look sensitivity, viewmodel suppression, and the authored zoom sound without firing or consuming ammo. Hold fire for repeating weapons; weapons marked `semi_automatic` in `weapons.tbl` require a fresh press. Continuous modes honor the authored startup delay and stream their start, launch-loop, and stop Foley envelope. Burst modes emit their authored round count at the authored delay and consume ammo per round; in network play, the server schedules those continuation rounds and validates reload/cooldown state instead of accepting a client-supplied continuation flag. Use the `Mouse Wheel` or `Q` to cycle collected weapons, and `E` to use imported scene interactions. The first-person camera uses decoded bind/crouch eye anchors and authored pitch limits instead of following the live animated head. The current weapon now influences the UE-native geomod shot size and impulse as a first-pass RF gameplay profile.
8. Use `Hide Panel` or `Tab` to toggle the browser while exploring the spawned preview.
9. Press `M` to choose the unified `Unreal` or `Original` Experience and to use the independent `Alt AI` checkbox. Alt AI is off by default; turning it on changes live and future enemies to the advanced Perception/threat/weapon/tactical-NavMesh combat backend without changing graphics, glass, destruction, or respawn presentation. The Original Experience exposes RF's decoded live `0.7-2.2` gamma control. `Visible GeoRegions` draws RF's decoded region bounds over the current level in green and carries the setting into future imports; dark-green outlines are spheres and bright-green outlines are oriented boxes.

10. The Dev menu restarts the current multiplayer level as Deathmatch, Team Deathmatch or Capture the Flag (console: `RFGameMode 0-3`, 0 is Free Play). Capture the Flag needs a level with flags, `ctf01` to `ctf07`; `RFHostLAN <level> <port> <players> 3` hosts it on the local network. The rules, scores, sounds and messages are the original ones, with two differences: each dropped flag keeps its own 25 second clock, and bots play the mode. Their routes include jump pads and drops, and match bots run at the 6 m/s of `entity.tbl`.

The default can be changed in Project Settings -> Game -> Red Faction Graphics,
or per launch with `-RFGraphicsPipeline=Original` / `-RFGraphicsPipeline=Unreal`.
Original gamma can be set in the same project settings panel or per launch with
`-RFOriginalGamma=1.0`.

The AI default can be changed in Project Settings -> Game -> Red Faction AI,
or per launch with `-RFAIPipeline=Original` / `-RFAIPipeline=AltAI`.
The legacy `Unreal` and `UnrealAI` command-line values remain accepted aliases.

The glass default can be changed in Project Settings -> Game -> Red Faction Glass,
or per launch with `-RFGlassPipeline=Original` / `-RFGlassPipeline=Unreal`.

You can still set a default install path in Project Settings -> Game -> Red Faction Install, and the Play-mode browser will pick it up automatically.

## Bounded mission runtime

The production allowlist contains `Set_Light_State`, `Switch`, `Delay`, `Message`, `Countdown_Begin`, `Countdown_End`, `Load_Level`, `Skybox_State`, `Set_Friendliness`, `Set_AI_Mode`, `Goto`, `Holster_Weapon`, `Drop_Weapon`, standalone `Play_Animation`, bounded `When_Dead`, bounded `Remove_Object` and the effect types in `RedFactionImportedLevelActorMissionEvents.cpp`: sound and music, damage, `Slay_Object`, `Explode`, `Heal`, `Armor`, items, view shake and fade, gravity, player teleport, goals, `Cyclic_Timer`, the `When_*` monitors, `Enable_Navpoint`, and the character orders `Goto_Player`, `Attack`, `Shoot_At`, `Shoot_Once`, `Look_At` and `Follow_Waypoints`, and `Monitor_State` and `Force_Monitor_Update` for security screens and mirrors (`RedFactionSecurityMonitorComponent.cpp`). In multiplayer only sound, music and `Continuous_Damage` of these run. `Particle_State`, `Bolt_State`, `Cutscene`, `Endgame`, `Set_Liquid_Depth`, `Detach`, `Headlamp_State`, `Activate_Capek_Shield`, `Go_Undercover`, `Defuse_Nuke` and the vehicle types run in single player (`reversed/reports/unrealred_campaign_vehicles_menus_20261226.md`, with what is still missing). Each handler still checks its own target and ownership rules. Graphs retain cycle, depth and node limits; Trigger Event and manual-use admission reject paused worlds and dead characters. Event/clutter links preserve authored order and duplicate targets. Standalone `Load_Level` stages a replacement before retiring the current level. A trigger or event skips a linked event that has no runtime yet, logs it once, and still runs its other links; only a trigger with nothing left to run keeps its activation. `Remove_Object` also deletes events and triggers.

Security cameras are objects of their own (`RedFactionSecurityCameraActor.h`): they turn, notice the player, call the guards linked to them and can be shot, after which their screens show static. Using a screen looks through its cameras. A camera whose guards are left out of the level, because of the limits in the next paragraph, only sounds the alarm; `l3s1` is an example.

Admitted authored humanoids use their own class, UID and transform even when the level has zero MP respawns. Multiplayer preview enemies remain separate. Authored skins, held items, bodies lying in the level from the start and authored waypoint routes are applied. Creatures, drones, `admin_bot` and turrets have their own actors; classes that `entity.tbl` does not know are rejected rather than silently replaced. `Remove_Object` preserves character-before-auxiliary lookup, defers common-character destruction and disables supported retained auxiliary records. Opaque emitter sections prevent an unsafe lower-priority auxiliary fallback.

Standalone `Play_Animation` supports canonical state/action names and the second-string filename branch used by captured campaign events. Held actions, cyclic weights and custom loops retain their distinct decoded ownership rules. [Route cleanup](reversed/reports/unrealred_ai_script_animation_release_20261013.md) now follows retained animation ownership and preserves held endpoints. Replication, retail preload ownership, full combat-transition cancellation and save/restore remain open; see the [implementation evidence](reversed/reports/unrealred_mission_play_animation_20261013.md).

Standalone [When_Dead](reversed/reports/unrealred_mission_when_dead_20261013.md) now monitors admitted entity/event targets automatically. Dying entities remain blockers until deferred common-object retirement; explicit activation, authored delays, duplicate targets and one-shot ownership retain separate behavior. The [clutter/trigger continuation](reversed/reports/unrealred_mission_when_dead_targets_20261013.md) adds admitted clutter lifetimes and ordinary mission-trigger enablement, including actors already inside a disabled trigger. Logical source retirement keeps its RF delay independently of destruction visuals. The [moving-group decoder](reversed/reports/unrealred_mission_mover_layout_20261013.md) now imports all 695 captured groups and 1,364 keys, retaining first-key mover identity and authored parameters. The [moving-solid continuation](reversed/reports/unrealred_mission_mover_geometry_20261013.md) retains all 762 captured live solids and extracts their meshes with independent authored poses. The [mover motion core](reversed/reports/unrealred_mission_mover_motion_core_20261013.md) implements RF-derived timing, waits, reversal and multi-mover pose calculations. The [moving-geometry world owner](reversed/reports/unrealred_mission_mover_world_20261013.md) now constructs the authored solid meshes during full-level import, moves their collision before physics, preserves multiple contributors and supports pause, graphics refresh and cleanup. The [mover effect continuation](reversed/reports/unrealred_mission_mover_effects_20261013.md) delivers key events, independent pickup collection gates and positional sound, with looping recovered from `bluebeard.bty`. The [mission activation continuation](reversed/reports/unrealred_mission_mover_activation_20261013.md) connects admitted standalone event/trigger links to motion, preserves context through delays and implements Switch stop/start. The [door occupancy continuation](reversed/reports/unrealred_mission_mover_occupancy_20261020.md) connects retained trigger volumes to live entity positions, closing reversal and endpoint corpse retirement, including RF fast-distance boundaries and logical body lifetimes. The [specialized event continuation](reversed/reports/unrealred_mission_mover_events_20261020.md) adds directional Reverse_Mover, pause/resume and percentage-based travel-time modification with their distinct forwarding rules. The [startup and trigger-field correction](reversed/reports/unrealred_mission_startup_20261020.md) separates startup from auto-Use, restores numeric NPC policy, signed activation limits, cooldown/reset ownership and box half-extents, and runs supported startup actions before mover child binding. The [Invert continuation](reversed/reports/unrealred_mission_invert_20261020.md) adds both opposite-direction handlers, direct mover stopping, trigger/ambient control and deferred nested context. The [mission protection continuation](reversed/reports/unrealred_mission_protection_20261020.md) implements Make_Invulnerable flags, duration/rearm rules, named-player behavior and damage admission, and records the deferred UnHide lifecycle in IDA. Protected-corpse flags and general common-object attachments remain open. Item, dedicated-auto-trigger and other unresolved target ownership also remain open. Broader common-object deletion, dedicated `Trigger Auto`, mover/particle/bolt ownership, and general common-object ownership remain open; saved games and returning to a level work (see the campaign report). Replicated descriptors, content identity, readiness acknowledgement and generation-stamped light/clutter/Switch/ambient/pickup state exist; complete mission/object transactions and independent two-client convergence remain unvalidated. See the [current correction implementation](reversed/reports/unrealred_correction_implementation_20260905.md) for evidence and remaining work.

Validation snapshot: the earlier release pass built both Editor and Game, completed 103/103 selected-install tests, and launched the packaged IoStore application under NullRHI (`Saved/Automation/NetworkOwnershipRespawnFinal/index.json`). The 2026-08-20 respawn follow-up builds the Editor and passes all focused respawn/RFL-respawn/stock-VSFX regressions. Its selected-install full run completed 108 tests with 106 clean successes, one expected-warning success, zero not-run, and one unrelated stale trigger-corpus count failure after that corpus grew from 33 to 51 files (`Saved/Automation/RespawnAllObserverFullSelectedInstall_20260820/index.json`).

The 2026-08-23 AI pipeline pass builds both Editor and standalone Game, completes an iterative Mac cook with zero errors and warnings, passes all 5 focused AI tests, and passes all 184 selected-install UnrealRed tests (175 clean plus nine intentional warning fixtures, zero failed or skipped) in `Saved/Automation/AIPipelineFullSelectedInstallFinal/index.json`.

The 2026-08-23 decoded world-glass pass builds both Editor and standalone Game, completes an iterative Mac cook with zero errors and warnings, passes all 5 focused glass tests, and passes all 189 selected-install UnrealRed tests with zero failed or skipped tests in `Saved/Automation/GlassOriginalDecodedFullFinalV2_20260823/index.json`.

The 2026-08-27 StableMaterials PBR pass inventories 3,918 canonical textures, publishes 317 validated runtime bindings backed by 951 generated TGAs, and removes five stale ice/frost outputs after disabling the ice profile. All 317 sets are imported into 951 persistent textures, 317 canonical material instances, and one cooked library. The focused Python run passes 14/14; the final StableMaterials/toggle selection passes 5/5 and the combined Unreal graphics plus `PipelineOverrideMaterialRefresh` selection passes 12/12. The read-only import audit verifies all 1,269 assets with zero errors or warnings, both Editor and standalone Game targets build, and a clean Mac cook completes with zero errors or warnings while retaining exactly those 1,269 PBR assets and excluding all raw TGAs/manifests.

The 2026-08-29 PBR implementation and continuation passes reuse that verified asset set without regeneration or reimport. Import preflight now requires case-insensitively unique material and asset identities, exact eligible-inventory/runtime-manifest coverage, bounded snapshots, current live-source and per-map SHA-256 identities, canonical texture/material settings, and exact no-redirect published paths. Runtime treats each canonical material instance plus Base Color, Normal, and Properties triad as one atomic binding, uses the canonical instance for compatible one-sided Unreal sections, and preserves specialized parents while binding the same maps. Retained imported meshes, levels, characters, and clutter debris refresh presentation after streamed-world reentry; debris keeps its isolated geometry, collision, transform, lifetime, and Chaos state across Original/Unreal toggles. Python passes 15/15, the focused Unreal selection passes 9/9, the staged IoStore client-context test passes 1/1, and strict `-VerifyOnly` reports 317 materials, 951 textures, and one library with zero errors or warnings. Both Editor and standalone Game targets build, and a clean Mac BuildCookRun ships exactly 1,269 PBR assets with no raw TGAs or development manifests.

## Blueprint entry points

- `Has Valid Install Root`
- `Get Resolved Install Root`
- `Enumerate Install Files`
- `Read Install File Bytes`
- `Read Install File Text`
- `Enumerate Known Archives`
- `Enumerate Virtual Files`
- `Read Virtual File Bytes`
- `Build Asset Stream Manifest`
- `Get Streamable Virtual Files By Kind`
- `Read Virtual File Bytes Cached`
- `Read Cached Virtual File Bytes`
- `Cache Virtual File Bytes`
- `Clear Virtual File Cache`
- `Set Virtual File Cache Budget Bytes`
- `Get Virtual File Cache Stats`
- `Summarize Virtual Rfl`
- `Load Virtual Mesh`
- `Build Procedural Mesh From Virtual Mesh`
- `Load Virtual Table`
- `Load Virtual Strings Table`
- `Load Virtual Items Table`
- `Load Virtual Level`
- `Load Virtual Level Static Geometry`
- `Build Procedural Mesh From Virtual Level`
- `Read Red Faction Install File Async`
- `Stream Red Faction Virtual File Async`
- `Stream Red Faction Virtual Files Async`

## Runtime import actors

- `RedFactionImportedMeshActor` builds a `UProceduralMeshComponent` from a virtual `*.v3m` or `*.v3c`.
- `RedFactionImportedLevelActor` builds combined room geometry from a virtual `*.rfl`, keeps rebuildable section data for runtime geomod edits, supports tunnel-style geomod carving with fragment debris, spawns weapon pickups and derived runtime lights, builds bounded scene interactions, owns the supported event/light mission graph and Message presentation state, and visualizes parsed starts, respawns, lights, entities, items, clutters, and triggers in PIE.
- `RedFactionBrowserPlayerController` adds the Play-mode browser, spawn handoff, preview-spawn workflow, alternate respawn enemy spawning, geomod fire input, authoritative manual scene use, and deferred standalone Load_Level replacement.
- `RedFactionBrowserCharacter` provides walk/jump/crouch collision-based PIE movement on imported levels, loads RF multiplayer character bodies from `pc_multi.tbl` / `entity.tbl` with CPU-skinned `RFA` state/action playback, anchors the owning camera to executable-decoded standing/crouched eye caches while keeping the world body visible to other actors, tracks collected RF weapons in runtime inventory, supports cycling/equipping them, prewarms first-person arm/held-weapon meshes, fpgun texture overrides, section textures, compatible weapon/character animation clips, and executable-decoded scoped FOV behavior, gives preview enemies player-aware combat movement/firing behavior, and exposes the equipped weapon as the current geomod fire profile.
- `RedFactionRespawnFxActor` streams the stock VSFX 4.6 `respawn.vfx`, advances its three decoded geometry frames at the authored 5 FPS rate, follows the spawned character, respects imported-world pause, and retires at the retail half-second lifetime or immediately on source death.
- `RedFactionWeaponPickupActor` is the runtime overlap pickup used for RF weapon spawns parsed from `items.tbl` + level item placements.
- `RedFactionGraphicsPipelineSubsystem` owns the game-instance-wide `Original` / `Unreal` selection so every runtime importer builds compatible materials and texture filtering.
- `RedFactionAIPipelineSubsystem` owns the game-instance-wide Original / `Alt AI` selection; `RedFactionAIController` provides the alternate Unreal perception and path-following backend while the character retains decoded RF decisions for switching back.
- `RedFactionGlassPipelineSubsystem` owns the game-instance-wide `Original Glass` / `Unreal Glass` selection. The server applies it to current and future imported levels, while each durable break record preserves the pipeline that presented that event.

## Reverse outputs

- Every successful `Load Virtual Level` call now writes reverse-engineering output under `reversed/<level_name>/`.
- `summary.txt` captures parsed metadata, suspicious values, "unknown" notes, warnings, and the full RFL section inventory.
- The largest formerly opaque RFL payloads, sections `0x02000000` and `0x00002000`, are decoded only as verified geometry-record caches: record transforms, texture tables, geometry/lightmap counts, footers, source-section tags, and unique streaming texture references. Their higher-level gameplay semantics remain unknown.
- `raw/*.bin` stores one binary dump per RFL section so undecoded or partially decoded payloads can be inspected outside the importer without re-reading archives manually.
- `reversed/reports/rf_exe_graphics_pipeline_decode.md` records the RF.exe rendering evidence and the boundary between vanilla fidelity and the modern Unreal interpretation.

This makes the current unknowns visible during normal level loading instead of hiding them behind log spam alone, and lets level loading prewarm texture bytes referenced by both normal room geometry and the decoded geometry-record caches.

## C++ example

```cpp
if (URedFactionInstallSubsystem* RFSubsystem = GetGameInstance()->GetSubsystem<URedFactionInstallSubsystem>())
{
    TArray<uint8> Bytes;
    FString Error;

    if (RFSubsystem->ReadVirtualFileBytes(TEXT("tables.tbl"), Bytes, Error))
    {
        UE_LOG(LogTemp, Log, TEXT("Loaded %d bytes"), Bytes.Num());
    }
    else
    {
        UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
    }
}
```

```cpp
FRedFactionMeshAsset MeshAsset;
if (URedFactionImportLibrary::LoadVirtualMesh(this, TEXT("driller01.v3m"), MeshAsset, Error))
{
    UE_LOG(LogTemp, Log, TEXT("Loaded %d submeshes"), MeshAsset.Submeshes.Num());
}
```

## Next steps

This project now handles install-path discovery, direct file streaming, VPP virtual file lookup, `.rfl` inspection, `v3m/v3c` mesh parsing, generic/typed table parsing, textured runtime previews, and level extraction that includes static geometry plus core metadata and authored lights, entities, items, clutters, triggers, starts, and MP respawns. Imported levels build blocking collision, decode the verified geometry-record-cache sections for reverse summaries and stream prewarm, hand the PIE player off to parsed spawns, build persistent partitioned UnrealGeo topology with all-level source-face coverage checks, and execute the bounded event/light mission slice described above. The next mission layer is stable heterogeneous-object UID ownership and decoded target behavior, followed by the remaining auto-target owner families and native Use dispatch, remaining event families, persisted/replicated mission state, and a stock controller-level campaign fixture. Deeper destructible-material and dynamic-world fidelity remains open in parallel.
