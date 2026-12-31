# Unreal combat AI

Enable **Alt AI** in the developer menu to select the enhanced Unreal character AI. It is independent of the Original / Unreal experience selection and defaults off. For Unreal graphics and enhanced AI together, launch with `-RFGraphicsPipeline=Unreal -RFAIPipeline=AltAI`. Turning Alt AI off returns live enemies to the Original backend while retaining their identity, health and inventory.

The enhanced backend uses UE sight, hearing and damage perception, threat memory, navigation and deterministic tactical policies. Its decisions are intentional Unreal upgrades; they are not additional RF.i64 decodes. Original continues to use its decoded admission and behavior contracts.

## Combat decisions

Weapon selection considers distance, blast safety, expected damage, ammunition, reload readiness and the cost of changing weapons. A suitable loaded sidearm can bridge an empty rifle. Active reloads and bursts keep their current weapon.

Primary and alternate launch modes are evaluated before firing. The AI considers the actual mode's ammunition, cooldown, range, blast radius, authored spread and expected hit rate. An active burst keeps its launch mode; an unsafe burst waits. Zoom, scanner and other non-launch alternate actions are not treated as projectiles. The retail Laser's zero blast radius no longer gives it the stand-off distance intended for rockets.

The final clearance check uses the selected launch mode and checks the firing corridor and nearby allied characters at the expected blast impact. Eye-spawned physical weapons use their selected launch origin consistently for lead, clearance and the projectile spawn. Partially depleted magazines can be topped up during a sight gap through the existing reload transaction. Empty-magazine automatic reload remains shared behavior.

During a pending ranged reload, tactics seek reachable, occluding cover while the target remains visible, after the existing survival and minimum-distance checks. Once the character has arrived at owned cover and lost sight, it retains that protected position until the equipped weapon's reload commits. This includes the frame when the reload timer has expired but the shared inventory update has not yet filled the magazine. Cancellation, a different equipped weapon, invalid reload state or lifecycle retirement ends the additional wait; loss of actual protection also releases cover.

These tactical decisions leave shared reload timing, completion and magazine/reserve rules unchanged, and do not change the Original AI backend. Preserving the current UE reload duration does not establish universal parity with RF reload durations determined by body animations.

Before committing an enhanced AI trigger, the firing path now prepares the actual spread directions and hitscan contacts, including the full shot distance and penetration/ricochet chain. An unsafe squad contact vetoes the entire trigger before ammo or fire presentation. Accepted hitscan retains the admitted collision paths for every pellet; Original retains its existing per-pellet execution order. Physical projectile checks also include the launched sphere's movement collision responses while retaining the conservative Visibility veto. Gravity, homing, bounce and whole-fuse prediction remain outside this initial-segment check.

The same pass repairs a shared projectile tick dependency cycle: actor checks for pause, generation, lifetime and homing run before movement, with UE's conflicting automatic reverse prerequisite disabled. This applies to both backends while preserving weapon equations and Original firing admission.

Enhanced melee now requires a real contact along its recorded sight direction before a swing commits. A target that moves away between sight updates can be missed; it receives damage only from the admitted contact. The selected weapon's authored AI reach is preserved, including creature ranges, with a 185 cm fallback when no range is supplied. Melee approaches stop inside that reach without adding the controlled capsule radius to the arrival tolerance. Original's direct-target melee path and the player's separate trace remain unchanged.

## Perception and movement

Current perception and remembered observations have different target scores. Invalid stimulus locations are rejected. Once sight is lost, investigation follows the last admitted observation, retaining its movement request until completion, failure or a new observation. It does not follow the unseen target's live position.

Successful sight now carries a recorded position and velocity into range checks, aiming, launch clearance and projectile lead. Repeated target queries do not refresh the observation's age or sample a silently moved player's health or velocity. Newly accepted sight updates refresh the record even when visibility stays successful; an aged observation uses zero velocity for conservative lead. Unaware idle characters use their route/home interest instead of turning toward unseen players.

Delayed hearing addressed to an earlier possession or backend is discarded when the listener changes. Cached targets that lose player control are rejected before firing. Investigation cancellation and retries preserve a newer route started by a completion callback. An investigation may submit movement only while its captured character remains alive, active and controlled by the same controller; pause, release and possession changes retire that decision. Cover and recovery use the same controller reset boundary, so completion callbacks cannot acquire replacement movement during reset or teardown.

Unreal combat targets must retain actual player possession and an initialized, finite positive life value. Terminally released bodies and corpse presentations cannot supply sight, threat memory or fire admission even when their actors, PlayerState or collision remain present. Released, unowned or destroyed selected targets release their matching investigation and old cover ownership before completion callbacks; replacement decisions and unrelated routes survive cleanup. Destruction cleanup preserves the selected weak identity, so two different destroyed targets cannot be mistaken for one another when both pointers resolve to null. Reversible stream reentry and ownership roundtrips between observer queries still require separate target-lifetime handling.

An enemy that sees a target tells its squad mates half a second later, but only those in the same room and on the same team. Rooms come from the level's own geometry, and a character whose room cannot be determined is not told. In campaign levels a team is a shared source friendliness code. Characters with code 3 fight everyone and share nothing, and characters friendly to the player raise no alert. Enemies spawned without level data form their own squad. In multiplayer, only bots on the same assigned team in Team Deathmatch count, so Deathmatch bots never alert each other. Dead and mission-inactive characters neither raise nor receive alerts. The alert carries the position and age of the last sighting, never the target's live position. It is recorded as something heard, so the recipient investigates and searches but cannot fire on it or pass it on. Each enemy raises one alert per sighting, and another only after losing sight of that target for longer than combat memory lasts.

After reaching the last known position, or finding that it has no route, the character searches instead of standing there. It looks to both sides, then checks up to three nearby places, for at most 14 seconds. Places out of view and in the direction the target was last seen moving are preferred. Places already checked, or near a squad mate or their search destination, are avoided. The search continues briefly after combat memory expires, then normal behavior resumes. It uses only remembered evidence, never the target's live position. New evidence returns the character to investigation, and combat, cover, scripted movement, pause or another movement request ends the search.

A character runs from a live explosive that has a fuse or detonator, such as a grenade or remote charge. It must first notice it: in its field of view with clear sight, or landing within 5 m with nothing in between. It reacts after 0.35 seconds; LAN bots use their skill's reaction time when that is longer. It then runs to the nearest reachable place outside the blast or behind solid cover, using the same occlusion rule as the damage itself. Routes that pass the explosive are a last resort, and squad mates avoid choosing the same place. If no place is safe, it takes the one farthest from the blast. It keeps shooting at a visible target on the way, then waits in safety until the explosion. The fuse is not read, so it cannot time its escape. After six seconds it ignores an explosive that never went off, so an abandoned remote charge cannot pin it down. Rockets and other contact explosives are not evaded. Scripted movement, pause, death and release take priority over evasion, and evasion takes priority over cover, search, investigation and weapon recovery.

Visible advance follows the admitted sight location instead of a live actor goal. Cover movement owns its completion request and uses matching arrival tolerance; a successful arrival is held only while the character's actual position still provides cover.

Cover must occlude the character's body and eyes. Tactical locations are projected and tested with the controlled pawn's navigation data and movement filter. Complete route cost and length influence the choice, alongside weapon range and squad spacing. If no candidate provides real cover, the controller reports that failure.

Streamed levels supply real runtime box bounds for navigation and use dynamic Recast generation. This shared UE integration allows routes to be generated after RF geometry loads and to update as geometry changes. Bounds updates and retirement flow through UE's navigation tick, avoiding a premature global build against stale bounds. This pass does not claim measured frame-time improvements.

When no cover, retreat or flank position can be reached, the character looks for one to the side (or on the other side) before it stops. It no longer stands still in view of an enemy just because there is no cover nearby.

When a character shoots from a spot without a route of its own, it steps from side to side on walkable ground. Each step keeps the target in view, and the direction changes at irregular times. Melee users, characters holding cover and Original AI do not do this.

## Path grid

The navigation mesh answers how to get to a place. The path grid (`URedFactionPathGridSubsystem`) answers which places there are and how far each of them is. It has a place every 3 m or so on the walkable area, on every floor, with the ways between them. Drops and capture-the-flag jump routes are one-way connections. It is built from the level's navigation mesh in steps of 0.5 ms per frame, in 3 to 17 ms altogether, only while the Unreal AI asks for it. It is built again at most every eight seconds after the walkable area has changed, for example by destruction. Original AI does not use it.

What it is used for:

- **Patrols.** LAN bots move through the whole level, prefer places they have not been to lately, and run on without stopping. Campaign guards stay around their post and stop to look around. Characters on the same team leave places to each other.
- **Memory.** The Autonomous AI plugin (`Plugins/AutonomousAI`) gives each roaming character a memory of its own, connected in `RedFactionAutonomy.cpp`. Once a fight, search or order is over, a character first goes to look where it last noticed an enemy, if that place can be reached and, for guards, lies near their post. It looks once. The memory fades with a half-life of one minute, and a dead enemy is forgotten. Places where the character was hurt become less attractive, more so for cautious characters. Without such memories the rules under Patrols decide. `RF.AutonomousAI 0` switches this off. Campaign characters placed by the level hold their post, so they do not use it, and neither does Original AI.
- **Flanks.** A character in a firefight can go round its target. The route prefers places the target cannot see, at least a third of it is hidden, and it ends in view of the target at least 40 degrees to the side. It ends early when the character is hurt, has to reload, or the target has gone elsewhere. There are at least six seconds between flanks.
- **Cover.** Hidden places within a 15 m walk are considered beside the fixed positions around the target.
- **Searches.** Places around the last known position are considered with their real walking distance.

A bot thrown up by a jump pad picks a place to land on and steers towards it. A character that ends up beside the walkable area, for example on a crate, walks back to it.

**Show path grid** in the developer menu, or `RF.ShowPathGrid 1`, draws the grid near the camera: green is walkable, orange is a drop or jump pad, and yellow lines show where characters are heading.

## Doors and blocked routes

The navigation mesh ignores moving geometry, so a route can lead through a closed door. A character opens the doors its level allows it to open by walking into their triggers. Trigger scans accept movement made after the level's tick on the next frame, once; earlier, that movement was discarded and characters never opened a door this way. This applies to every AI pipeline and to the player.

When an Unreal AI character makes no progress for about 1.5 seconds, it gives up the route and marks what is in the way (`ARedFactionAIRouteObstacle`). All Unreal AI routes then avoid the mark. A mark ends when the object moves, for example when somebody opens the door, and otherwise after 60 seconds for doors and 10 seconds for other objects. Characters are never marked. Original AI uses neither the marks nor the shorter time limit.

Known limits: movers do not run in LAN matches, so doors there stay closed and bots go around them. A character learns about a door only by running into it once.

## Dropped-weapon recovery

Free-roaming Alt AI enemies can recover useful weapons dropped in the current imported level. They first see the item within their field of view and an unobstructed 16 m search radius. A complete navigation route, equipment improvement and observation freshness determine whether the trip is worthwhile. A pickup already within UE reach has zero travel cost only when the character also has physical collection contact and clear sight. This prevents an unusable drop just beyond the navmesh from repeatedly beating a collectible alternative. Searches run at bounded intervals, with at most 16 visibility candidates and four route queries per search.

An expiring reservation prevents competing enemies from pursuing the same item. The controller follows the observed location, retains its own movement request, and abandons the trip if combat resumes, progress stalls, the observation expires, or the item's owner/configuration changes. Acquisition also checks ownership again after movement-completion callbacks, preserving newer decisions and retiring only its own provisional claim. Players can still collect a reserved weapon. Collection requires actual capsule/sphere contact and clear sight, followed by an authoritative inventory transaction; the existing combat selector handles equipping.

Discovery rotates through nearby candidates across searches. Unreachable or occluded items consume their current search slot and let later candidates be considered on subsequent searches. The same 16-observation/four-route limits apply, and only freshly observed, useful items with complete routes compete for a reservation.

Recovery applies to unowned weapons on synthetic, free-roaming enemies. Authored mission characters retain their scripted loadouts and disarm/holster behavior. Campaign characters leave the items placed in the map to the player: weapons, ammunition, health and armor. Remote charges and detonators are not recovered. Recovery utility estimates an equipment improvement at a nominal 12 m engagement distance; it does not predict every future encounter.

A multiplayer bot that touches a useful dropped weapon gets it, like a player does, even when another bot was on its way to it.

## LAN bot item collection

LAN bots on Alt AI also collect the items placed in the map: weapons, ammunition for weapons they own, health and armor. The grant, respawn time and weapons-stay rules are the ones a player gets. Running over a useful item collects it at any time, including during a fight.

A bot only makes a trip for an item it can see within its field of view and 16 m. Health is worth more the more it is hurt, a second gun is worth more than a fourth, and ammunition only matters below half a reserve. With no enemy in view the route may be up to 30 m. With an enemy in view only a valuable item within a 10 m route qualifies, and the bot keeps shooting on the way. It does not leave cover for an item, and running from an explosive comes first. Two bots do not run for the same item. One that could not be reached is ignored for 20 seconds. Remote charges are left alone. The combat weapon choice decides what to hold afterwards, and it counts every round of a burst weapon's trigger pull.

Original AI bots do not collect map items.

Dynamic drops now belong to their imported level's lifetime. Level replacement and teardown retire them, while material refreshes and ordinary static pickup rebuilds preserve them. A shared inventory correction also preserves ammunition received from a newly acquired weapon that shares the pool of a pending reload.

## Authority and validation

The server owns AI simulation and synchronizes its selection when a joining player controller has a connection. Applying that selection across a client's game instance suppresses request echoes from every local controller.

Original idle mode no longer claims an explicit Goto frame solely because its native AI value owner is unavailable. This extends the existing idle scheduling correction to constructor/resource waits. Active Goto requests, retained entry/arrival work, retired receipts and client authority exclusion keep their priority. This restores the existing Original host combat adapter; native `4044B0` room visibility, acquisition and whole dispatcher parity remain incomplete. `402840` is its local-player availability helper, not the mode dispatcher.

Unholster initiation retains its animation and authored timing across action/audio acquisition and rejects obsolete timing writes after body, visual, directive, target, controller or weapon-selection replacement. Recursive initiation cannot repeat its sound. The shared body-action path retains the animation and Foley name, preserves a newer nested action, and publishes weapon-holding state only after its server-clock query still belongs to the captured body/action. Previously committed animation or audio effects are not rolled back.

The [December combat correction report](../tmp/combat_engagement_owner_20261214/validation.json) records controlled production-code checks, genuine old-source failures, native builds and remaining limits. Fresh RF instruction evidence and three additive IDA comments were saved in a separate HDD working database; the Samsung reversed folder and `RF.i64` were left untouched. The native activity fields at `7B0/7B4/7B8` and embedded `13FC` deadline retain distinct writers and unresolved runtime ownership; no generic last-shot or elapsed-default substitution was added.

The [combat implementation report](../reversed/reports/unrealred_unreal_ai_implementation_20260905.md) and [weapon recovery report](../reversed/reports/unrealred_unreal_ai_scavenging_implementation_20260905.md) record builds, runtime tests, packaged checks and remaining limits. These passes improve combat and equipment decisions within the existing character and mission systems; they do not add NPC dialogue or squad commands.

The [AI decision and perception continuation](../reversed/reports/unrealred_unreal_ai_decision_continuation_20260905.md) records the subsequent observation, delayed-hearing, search-fairness and investigation-callback corrections.

The [engagement continuation](../reversed/reports/unrealred_unreal_ai_engagement_20260905.md) covers cover arrival, observed advance goals, scavenging callbacks, physical launch origins and live UE sense-query regressions.

The [movement and recovery correction](../reversed/reports/unrealred_unreal_ai_recovery_20260905.md) covers investigation ownership and arrival, pause/release cleanup, controller retirement and reentry, and pickup contact admission at navmesh edges.

The [reload tactics continuation](../reversed/reports/unrealred_unreal_ai_weapon_tactics_20260905.md) adds pending-reload cover selection and retention. Both Development builds passed, along with 372 full-suite tests (36 with warnings), 14 targeted Metal tests, cooking/staging, both packaged menu startups and the existing network AI-selection smoke. Full campaign combat and audio remain unverified; the report records the test scope and preserved RF timing limitation.

The [shot admission continuation](../reversed/reports/unrealred_unreal_ai_shot_admission_20260905.md) adds actual-shot validation, collision matching and the shared projectile tick repair. Both Development builds passed, along with 374 full-suite tests (38 with warnings), 16 targeted Metal tests, cooking/staging, both packaged menu startups and the existing network AI-selection smoke. The report retains the initial fixture failure, its correction, and the campaign and trajectory limitations.

The [melee contact continuation](../reversed/reports/unrealred_unreal_ai_melee_contact_20260905.md) requires actual observed-direction contact and corrects the approach stopping gap while preserving authored AI reach and Original behavior. Both builds, 375 full-suite tests (39 with warnings), 17 targeted Metal tests, cooking/staging, both packaged menu startups and the network AI-selection smoke passed. The report retains fixture corrections and the unresolved RF melee timing/contact and campaign limits.

The [target retirement correction](../reversed/reports/unrealred_unreal_ai_target_retirement_20260905.md) rejects terminally released bodies and stale PlayerState-only ownership, prunes ineligible threat memory and preserves replacement movement during cleanup. Original admission remains unchanged. Both builds, 377 full-suite tests (40 with warnings), 19 targeted Metal tests, cooking/staging, both packaged menu startups and the network AI-selection smoke passed. The report preserves the initial fixture correction and the remaining reversible-reentry and campaign limits.

The [destroyed-target correction](../reversed/reports/unrealred_unreal_ai_destroyed_target_20260920.md) extends that cleanup to selected targets whose weak pointer no longer resolves. Exact object index/serial matching preserves unrelated destroyed identities and callback-created routes. Both Development builds, 378 full-suite tests (40 with existing warnings), 20 targeted Metal tests, cooking/staging, both offscreen packaged menu startups and the network AI-selection smoke passed. The new regression is clean; same-actor reversible reentry remains separate work.

## LAN Deathmatch bots

The LAN Create Game form supplies optional bots and Easy/Normal/Hard combat skill. These host-owned participants use the enhanced AI independently of the preview AI selector. In the implemented Deathmatch mode, currently possessed living human and bot participants are opponents. A retired body or a retained PlayerState alone cannot establish that relationship.

Target selection, damage awareness, blast collateral and tactical squad spacing use the same explicit Deathmatch relationship. Damage from another bot supplies a normal damage-sense observation and recent-fire response, while the selected reaction delay still gates firing. A nonselected enemy hit by the prepared hitscan path is not treated as a protected squad member. Physical obstacles, conservative non-target projectile obstruction and self-blast checks still apply. Other modes and ordinary preview enemies retain their existing rules.

The original executable accepts resolved non-player damage sources and has separate numeric-friendliness and multiplayer-mode gates. The LAN bot relationship and difficulty profiles are explicit UnrealRed adaptations; they do not establish recovered retail multiplayer bot behavior.

The [LAN bot combat continuation](../reversed/reports/unrealred_lan_bot_combat_relationships_20261028.md) records the native relationship/damage boundaries, final regression results and real bot duel checks.

The [LAN match-flow continuation](../reversed/reports/unrealred_lan_match_flow_20261028.md) adds configurable native frag/time limits and a ten-second results intermission. Human and bot identities survive same-map restart, while their bodies/loadouts, scores and content readiness are rebuilt for the next round.
