"""Merge verified UnrealRed runtime decodes into the canonical retail RF.exe IDB.

This is intentionally conservative:
- the input executable is SHA-256 gated;
- only exact function starts are annotated;
- established non-auto names are preserved;
- existing comments are appended to, never replaced;
- exploratory probe TARGETS labels are not evidence and are excluded.

Run under IDAPython and pass the JSON report path as argv[1].
"""

import hashlib
import json
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import ida_segment
import ida_typeinf
import idautils
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"

AUTO_NAME_PATTERN = re.compile(
    r"^(?:sub|loc|locret|nullsub|unknown_libname|byte|word|dword|qword|flt|dbl|"
    r"tbyte|oword|xmmword|ymmword|zmmword|unk|off|seg|asc|stru|algn)_[0-9A-Fa-f]+$"
)

# address: (safe name or None, evidence tag, verified summary)
FUNCTIONS = {
    # RFL dispatch and section ownership.
    0x0047C6C0: ("rf_rfl_level_load", "rfl-section-dispatch", "Opens an RFL, parses section headers, and dispatches by exact section id."),
    0x0047B8F0: ("rf_rfl_particle_emitters_section_load", "world-uid-ownership", "Loads section 0xA00 particle emitters, resolves each VBM or mesh source, creates its runtime emitter, and registers the result by UID."),
    0x0047BEB0: ("rf_rfl_bolt_emitters_section_load", "world-uid-ownership", "Loads section 0xE00 bolt emitters, constructs each 0x18C-byte runtime record from the authored transform and source data, and registers it by UID."),
    0x0047E800: ("rf_rfl_lights_section_load", "rfl-light-decode", "Loads section 0x300 lights, allocating 0x98-byte runtime records and decoding each authored light."),
    0x0047E990: ("rf_rfl_ambient_sounds_section_load", "world-uid-ownership", "Loads section 0x500 ambient sounds and creates one UID-keyed runtime sound record for every admitted authored entry."),
    0x0047EB20: ("rf_rfl_events_section_load", "rfl-section-dispatch", "Loads section 0x600 mission-event records; individual event-class semantics remain separately owned."),
    0x0047F7A0: ("rf_rfl_multiplayer_respawns_section_load", "respawn-decode", "Loads section 0x700 multiplayer respawn points. This is the respawn parser; 0x004811C0 is the entity parser."),
    0x0047FC70: ("rf_rfl_push_regions_section_load", "world-uid-ownership", "Loads section 0x1100 push regions, derives sphere, axis-aligned-box, or oriented-box bounds, initializes enabled state, and registers each record by UID."),
    0x00480E50: ("rf_rfl_player_start_section_load", "rfl-section-dispatch", "Loads section 0x70000 single-player start records."),
    0x004811C0: ("rf_rfl_entities_section_load", "rfl-section-dispatch", "Loads section 0x30000 entities and gates multiplayer-client entity creation. A stale exploratory probe mislabeled this as respawns."),
    0x00482750: ("rf_rfl_items_section_load", "respawn-decode", "Loads section 0x40000 item instances, resolving authored count and respawn policy before spawn."),
    0x004829E0: ("rf_rfl_clutter_section_load", "rfl-clutter-decode", "Loads section 0x50000 clutter, resolves each class, creates the object, and applies an optional skin."),
    0x00482D10: ("rf_rfl_triggers_section_load", "rfl-trigger-corpus", "Loads section 0x60000 triggers. Version-180 records always consume the length-prefixed key string after the use-key byte, including zero length."),
    0x00545590: ("rf_rfl_lightmaps_section_load", "rfl-section-dispatch", "Loads section 0x1200 lightmaps."),
    0x0047AAC0: ("rf_rfl_light_record_parse", "rfl-light-decode", "Parses one version-180 light placement, raw byte, profile, packed color, and twelve typed tail slots into a 0x98-byte runtime record."),
    0x0047B080: ("rf_rfl_light_runtime_initialize", "rfl-light-decode", "Selects initial intensity and creates the matching point, spot, or tube renderer-light representation."),
    0x0047B7A0: ("rf_rfl_light_set_enabled", "world-uid-ownership", "Applies one enabled byte to the renderer-light handle at +0x94 and mirrors it into the RFL runtime-light state at +0x91."),
    0x0047B7D0: ("rf_rfl_light_profile_decode", "rfl-light-decode", "Decodes the authored light shape, intensity, enabled state, interpolation mode, and category bits; unresolved source labels remain unnamed."),
    0x0047B540: ("rf_rfl_light_update_changing", "rfl-light-decode", "Updates changing modes 3 and 4 with decoded dwell/interpolation behavior, discarding overshoot and toggling at most once per frame."),
    0x00527470: ("rf_renderer_point_light_create", "rfl-light-decode", "Creates a finite-range point light with scaled RGB and cached range squared."),
    0x00527560: ("rf_renderer_spot_light_create", "rfl-light-decode", "Creates a spot light; the optional record byte selects squared versus linear non-world angular contribution."),
    0x00527670: ("rf_renderer_tube_light_create", "rfl-light-decode", "Creates a tube light with runtime range max(slot0 - 0.1, 0.1) and authored length from slot 5."),
    0x005279D0: ("rf_renderer_light_set_enabled", "rfl-light-decode", "Writes the enabled byte, advances the renderer-light change serial, and spatially relinks category-1 lights."),
    0x00527AF0: ("rf_renderer_light_recompute_scaled_rgb", "rfl-light-decode", "Recomputes runtime RGB from authored RGB times scalar, then invalidates and relinks affected caches."),
    0x00527C70: ("rf_renderer_spot_light_precompute", "rfl-light-decode", "Converts cone degrees and caches the inner/outer plane terms and outer base radius."),
    0x005297F0: ("rf_renderer_accumulate_point_spot_light", "rfl-light-decode", "Accumulates non-world point/spot contribution using the decoded attenuation selector and optional squared spot angular factor."),
    0x0052A1E0: ("rf_renderer_compute_object_light_rgb", "rfl-light-decode", "Accumulates object lighting, max-channel normalizes values above one, and emits byte RGB."),
    0x00526100: ("rf_point_light_intersects_aabb", "rfl-light-decode", "Tests a finite point-light volume against an AABB receiver."),
    0x00526250: ("rf_tube_light_intersects_aabb", "rfl-light-decode", "Tests an expanded tube-light segment against an AABB receiver."),
    0x00444D30: (None, "rfl-light-decode", "Broad level-update manager; after its wider gate it iterates runtime lights and supplies frame delta. The whole function is broader than lighting."),

    # Mission event type, allocation, activation, and high-value handlers.
    0x00501E20: ("rf_mission_event_type_from_name", "mission-event-runtime", "Case-insensitively resolves an authored event class name through the exact 90-entry retail event-type table and returns -1 when absent."),
    0x004F7970: ("rf_mission_event_create_by_type", "mission-event-runtime", "Allocates the exact concrete event subclass for a numeric retail event type; unsupported/default types use the base event object."),
    0x004F7780: ("rf_mission_event_create_base_record", "mission-event-runtime", "Creates common-object type 6 for one of the 90 retail mission event ids, initializes its base event state, and links it into the mission-event registry."),
    0x004F76D0: ("rf_mission_event_find_by_uid", "mission-event-runtime", "Resolves an object identifier and returns its enclosing mission-event record only when the common-object type is 6."),
    0x00503CA0: ("rf_mission_event_construct_base", "mission-event-runtime", "Constructs the base event object, installs event::vftable, and initializes its delayed-activation replicator."),
    0x004FB290: ("rf_mission_event_activate", "mission-event-runtime", "Stores activator/context identifiers, rejects disabled events, invokes the forward or reverse vtable handler immediately when delay is nonpositive, or arms one delayed activation; most event types then forward authored targets."),
    0x004FB200: ("rf_mission_event_forward_targets", "mission-event-runtime", "Walks authored target identifiers in order and routes each through the heterogeneous forward or reverse mission-target dispatcher."),
    0x004FB3C0: ("rf_mission_event_auto_forward_after_handler", "mission-event-runtime", "Returns false only for event ids 2, 3, 32, 36, 66, 69, and 89; all other types automatically forward authored targets after their local handler."),
    0x004F73F0: ("rf_mission_target_activate_forward_by_uid", "mission-event-runtime", "Routes a target identifier to a type-6 event, type-5 or type-8 common object, or an RFL ambient sound and invokes that owner's forward activation path."),
    0x004F74A0: ("rf_mission_target_activate_reverse_by_uid", "world-uid-ownership", "Reverse-direction heterogeneous target router: reverses a matching event, invokes owner-specific reverse callbacks, or disables a matching ambient sound; its fourth argument suppresses one common-object family."),
    0x004FB980: ("rf_mission_event_apply_generic_forward", "mission-event-runtime", "Base event forward handler dispatching the generic retail event ids, including type 2 Remove_Object, to their exact local handlers."),
    0x004FCD70: ("rf_mission_event_apply_generic_reverse", "mission-event-runtime", "Base event reverse handler dispatching only the retail event types with a distinct reverse operation; all other types are no-ops."),
    0x004FB470: ("rf_mission_event_update_delayed_and_special", "mission-event-runtime", "Completes an armed delayed activation using its remembered direction/context, performs normal post-handler forwarding policy, then updates the four retail special event families 52, 75, 77, and 78."),
    0x004FC670: ("rf_event_remove_object_apply", "mission-event-remove-object", "Remove_Object type 2: for every authored target, marks a resolved common object for deferred deletion or disables a matching particle emitter, bolt emitter, ambient sound, or RFL light."),
    0x004FBFB0: ("rf_event_particle_state_apply_forward", "world-uid-ownership", "Particle_State type 39 forward handler: resolves every authored target in the section-0xA00 registry and enables the matching emitter."),
    0x004FD150: ("rf_event_particle_state_apply_reverse", "world-uid-ownership", "Particle_State type 39 reverse handler: resolves every authored target in the section-0xA00 registry and disables the matching emitter."),
    0x004FBF40: ("rf_event_bolt_state_apply_forward", "world-uid-ownership", "Bolt_State type 43 forward handler: refreshes each target emitter's saved attachment and derived endpoint state, then enables it."),
    0x004FD0F0: ("rf_event_bolt_state_apply_reverse", "world-uid-ownership", "Bolt_State type 43 reverse handler: resolves every authored target and disables the matching bolt emitter."),
    0x004FBD50: ("rf_event_push_region_state_apply_forward", "world-uid-ownership", "Push_Region_State type 51 forward handler: resolves every authored target and writes enabled byte +0x68 to one."),
    0x004FCFB0: ("rf_event_push_region_state_apply_reverse", "world-uid-ownership", "Push_Region_State type 51 reverse handler: resolves every authored target and writes enabled byte +0x68 to zero."),
    0x004FFFD0: ("rf_event_set_light_state_apply_forward", "world-uid-ownership", "Set_Light_State type 31 forward handler: state -1 is a no-op, while observed states 0 and 1 both enable resolved light targets; no disable mapping is inferred."),
    0x00500090: ("rf_event_switch_apply_targets", "world-uid-ownership", "Applies the Switch object's current state across heterogeneous targets; for ambient sounds and RFL lights, state 0 enables and state 1 disables."),
    0x00500360: ("rf_event_switch_toggle_apply_forward", "world-uid-ownership", "Switch type 32 forward handler: toggles the event's own binary state, enforces its authored terminal modes, then applies the resulting state to targets."),
    0x004FA0F0: ("rf_event_play_animation_build_from_name", "mission-event-play-animation", "Resolves the authored animation token as a canonical body state first, then as a body action, and creates Play_Animation only when one lookup succeeds."),
    0x004FA160: ("rf_event_play_animation_create_resolved", "mission-event-play-animation", "Creates event type 11 and stores the resolved body state/action index, action selector, and authored hold byte."),
    0x00503230: ("rf_event_play_animation_construct", "mission-event-play-animation", "Constructs the base event object and installs event_play_animation::vftable."),
    0x004FE270: ("rf_script_apply_entity_state_or_action", "mission-event-play-animation", "Play_Animation forward handler: resolves entity targets, resets their scripted context, applies the decoded state or action, and uses the authored hold byte for hold-last and runtime bit 8 ownership."),
    0x004FA340: ("rf_event_when_dead_create", "mission-event-when-dead", "Creates event type 16 and stores its one-shot fired byte plus the authored missing-target admission byte."),
    0x00503370: ("rf_event_when_dead_construct", "mission-event-when-dead", "Constructs the base event object and installs event_when_dead::vftable."),
    0x004FE940: ("rf_event_when_dead_update", "mission-event-when-dead", "One-shot monitor: after delayed-event upkeep, waits until no target has common-object flag 0x400000 set, or the authored option admits any missing target, then activates resolvable type-6 events and type-8/type-5 common objects."),
    0x00472AC0: ("rf_item_definition_parse", "respawn-decode", "Parses 80-byte item definitions, including SP/MP counts, respawn milliseconds, ammo-for, gives-weapon, and flags."),
    0x00473280: ("rf_item_instance_spawn", "respawn-decode", "Creates an item instance from the resolved definition and authored level record."),
    0x00473940: ("rf_item_pickup_dispatch", "respawn-decode", "Dispatches pickup ownership: negative timer removes permanently, positive timer schedules reactivation, and weapons-stay is a separate multiplayer branch."),

    # RFL-backed ambient, light, emitter, and push-region UID ownership.
    0x00475830: ("rf_ambient_sound_create", "world-uid-ownership", "Resolves the authored sound, allocates and links a 0x3C-byte ambient-sound record, stores UID at +0x08, position at +0x14, and the authored runtime scalar at +0x2C."),
    0x00475A50: ("rf_ambient_sounds_update", "world-uid-ownership", "Walks the ambient-sound list, lazily creates an admitted runtime sound handle, and otherwise updates each existing handle's position."),
    0x00475C60: ("rf_ambient_sound_find_by_uid", "world-uid-ownership", "Scans the ambient-sound intrusive list and returns the first record whose UID at +0x08 matches the requested value."),
    0x00475CA0: ("rf_ambient_sound_disable_by_uid", "world-uid-ownership", "Resolves an ambient-sound UID and sets its runtime handle scalar to 0.0; returns false when the UID is absent."),
    0x00475CE0: ("rf_ambient_sound_enable_by_uid", "world-uid-ownership", "Resolves an ambient-sound UID and restores its runtime handle scalar from authored record +0x2C; returns false when absent."),
    0x00477D30: ("rf_push_region_find_containing_point", "world-uid-ownership", "Returns the first enabled push-region record containing a point, dispatching exactly across sphere, axis-aligned-box, and oriented-box shape ids 1, 2, and 3."),
    0x00477EC0: (None, "world-uid-ownership", "Returns true when a point lies inside an enabled push region whose raw flags include bit 0x40; the editor-facing meaning of that bit remains unresolved."),
    0x00478760: ("rf_rfl_light_find_by_uid", "world-uid-ownership", "Scans the RFL runtime-light pointer registry and returns the record whose UID at +0x00 matches the requested value."),
    0x004787C0: ("rf_particle_emitter_find_by_uid", "world-uid-ownership", "Scans the section-0xA00 runtime-emitter pointer registry and returns the record whose UID at +0x00 matches the requested value."),
    0x00478820: ("rf_bolt_emitter_find_by_uid", "world-uid-ownership", "Scans the section-0xE00 bolt-emitter pointer registry and returns the record whose UID at +0x00 matches the requested value."),
    0x00478880: ("rf_push_region_find_by_uid", "world-uid-ownership", "Scans the section-0x1100 push-region pointer registry and returns the record whose UID at +0x04 matches the requested value."),
    0x004C1010: (None, "world-uid-ownership", "Rebuilds a bolt emitter's derived endpoint and spatial-owner state from its resolved common-object attachment, falling back to the authored endpoint when unresolved."),
    0x004C1120: ("rf_bolt_emitter_refresh_attachment", "world-uid-ownership", "Resolves the emitter's saved attachment index, copies that record's full object UID into emitter +0x0C, and rebuilds derived endpoint state."),
    0x004C1160: ("rf_bolt_emitter_enable", "world-uid-ownership", "Sets bolt-emitter enabled byte +0x58 to one and resets the embedded runtime deadline/replicator at +0x180."),
    0x004C1190: ("rf_bolt_emitter_disable", "world-uid-ownership", "Clears bolt-emitter enabled byte +0x58 and zeros the four per-bolt runtime values at +0x70 with stride 0x44."),
    0x004CD520: ("rf_particle_emitter_spawn_particle", "particle-emitter-runtime", "Creates one particle using the emitter's randomized authored direction, speed, lifetime, radius, parent, and flags, then rearms its spawn delay."),
    0x004CDAA0: ("rf_particle_emitter_initialize", "particle-emitter-runtime", "Copies one parsed emitter definition into runtime state, resolves its spatial owner, and either emits immediately or arms the first delay according to authored flags."),
    0x004CDF40: ("rf_particle_emitter_process", "particle-emitter-runtime", "Processes one runtime emitter: advances alternate-state timing, emits when active and admitted by continuous/delay policy, and refreshes its parent binding."),
    0x004CE070: ("rf_particle_emitter_enable", "world-uid-ownership", "Transitions emitter enabled byte +0x140 to one and resets its embedded spawn deadline only when it was previously disabled."),
    0x004CE0B0: ("rf_particle_emitter_disable", "world-uid-ownership", "Clears emitter enabled byte +0x140 without destroying the runtime emitter record."),
    0x004CE380: ("rf_particle_emitter_definition_parse", "particle-emitter-runtime", "Parses one 132-byte emitter definition, including source vectors, timing/range values, emitter flags, particle physics, bitmap or VBM source, colors, and particle flags."),
    0x004CEC90: ("rf_particle_emitter_create", "particle-emitter-runtime", "Acquires one emitter from the runtime pool, initializes and links it, computes its conservative vertical extent, increments the active count, and returns null when the pool is empty."),

    # Multiplayer rules and respawn ownership.
    0x0048E0B0: ("rf_multiplayer_rules_parse", "respawn-decode", "Parses $Weapons Stay as game flag 0x10 and $Force Respawn as game flag 0x20."),
    0x00491940: ("rf_respawn_point_safety_score", "respawn-decode", "Returns the minimum distance from a candidate respawn point to every other live player, starting from 1000000."),
    0x00491A50: ("rf_respawn_point_select", "respawn-decode", "Filters team flags at record +60/+61, writes score at +64, sorts ascending, and selects round((N-1)*sqrt(U)) from 68-byte records."),
    0x004AE010: ("rf_client_send_respawn_request", "respawn-decode", "Sends the compact eight-byte packet type 14 respawn request: five-byte payload length, player id, and team byte."),
    0x004ADDE0: ("rf_server_respawn_player", "death-respawn-decode", "Selects a respawn point, creates a fresh miner1 entity, and finalizes the new server-owned player body."),
    0x004DE480: (None, "death-respawn-decode", "Fresh multiplayer player-entity creation entry used by server respawn; the dead entity is not reset in place."),
    0x00499EB0: ("rf_server_broadcast_entity_spawn_to_remote_peers", "death-respawn-decode", "Iterates connection-state-2 remote peers, excludes the local server player, and calls the single-peer entity-spawn sender for each."),
    0x00499F30: ("rf_server_send_entity_spawn_to_peer", "death-respawn-decode", "Builds and sends variable packet type 44 with the fresh entity bootstrap payload to one supplied peer."),
    0x004E1D70: ("rf_player_enter_death_transition", "death-respawn-decode", "Clears interaction and presentation fields and owns multiplayer force/manual respawn admission independently of death-animation lifetime."),

    # Character damage, death, corpse, and authored debris.
    0x004BB070: ("rf_damage_dispatch", "combat-damage-decode", "Central common-object damage dispatcher; applies global and multiplayer scaling and routes by object type."),
    0x00421BA0: ("rf_character_apply_damage", "combat-damage-decode", "Character damage owner; saved incoming damage strictly greater than 5 admits flinch before the single-player damage-type factor."),
    0x00435D80: ("rf_character_try_damage_flinch", "damage-flinch-decode", "Timestamp-gated flinch owner; body fire actions 2 and 3 block it, and success arms an independent inclusive 1000-2000 ms cooldown."),
    0x00435D30: ("rf_character_update_damage_flinch_override", "damage-flinch-decode", "Preserves the entity flinch override while that exact action remains active; otherwise resets it to -1."),
    0x004BAA30: ("rf_damage_apply_radial", "weapon-impact-decode", "Radial-damage broadphase over eligible object bounds intersecting the explosion AABB."),
    0x004BAD10: ("rf_damage_apply_radial_to_target", "weapon-impact-decode", "Applies per-target radial damage with the linear factor 1 - distance / radius."),
    0x004D43E0: ("rf_weapon_trace_character_clutter_contacts", "mp-hit-region-decode", "Finds nearest instant or piercing contacts; multiplayer chooses stock AABB versus multi_mesh_collide VMesh admission."),
    0x0043C180: ("rf_character_classify_weapon_hit_region", "mp-hit-region-decode", "Chooses the animated collision sphere and damage factor; the stock multiplayer branch uses its decoded vertical-only metric."),
    0x00429820: ("rf_entity_handle_death_admission", "death-selector-decode", "First-death owner: selects and stores the death action, then requests it using the custom_corpse hold policy."),
    0x004283B0: ("rf_entity_update_death_completion", "death-respawn-decode", "Retains a dying entity until immediate finalization, no selected action, or action completion, then calls the death finalizer."),
    0x00420140: ("rf_entity_finalize_death", "death-selector-decode", "Finalizes the dead entity, transfers corpse pose, emits configured death side effects, and enters player death transition."),
    0x00420790: ("rf_entity_emit_death_explosion_debris", "death-selector-decode", "Transforms the authored local offset, emits the configured death VClip, and optionally creates authored debris."),
    0x0042AE10: ("rf_entity_select_contextual_death_action", "death-selector-decode", "Selects and validates crouch, cower, directional, or random death actions with generic fallback."),
    0x0042AF70: ("rf_entity_test_directional_death_clearance", "death-selector-decode", "Tests two horizontal obstruction probes, two required floor probes, then nearby clutter in a 45-degree cone."),
    0x0041DD50: ("rf_corpse_render_alpha", "corpse-lifecycle-decode", "Converts a retiring corpse's one-second remaining time to clamp(round(remaining * 255), 0, 255)."),
    0x0041EF60: ("rf_corpse_apply_explosive_damage", "corpse-lifecycle-decode", "Accepts only verified damage type 3 explosive, subtracts corpse life, and removes it only below zero."),
    0x00414EF0: ("rf_clutter_apply_damage", "clutter-damage-decode", "Applies routed damage to a type-4 clutter object and owns its lethal destruction transition."),
    0x00419200: ("rf_clutter_spawn_authored_debris", "clutter-debris-decode", "Iterates real debris V3D submeshes and creates one type-3 piece per submesh with decoded center, velocity, lifetime, material, and sound-set state."),
    0x004187B0: ("rf_physical_debris_piece_create", "clutter-debris-decode", "Creates one physical debris piece and carries spawn vectors through as linear and angular velocity."),
    0x00564E90: ("rf_vmesh_submesh_bounds_get", "clutter-debris-decode", "Returns an authored VMesh submesh center and size used to seed one physical clutter-debris piece."),

    # Entity/body and RFA animation ownership.
    0x00428970: ("rf_entity_update_body_state_transition", "body-state-scheduler", "Advances and promotes current/pending body states and writes their exact linear crossfade weights."),
    0x00438650: ("rf_entity_request_body_state", "death-animation-decode", "Requests one of 23 body states with slot-0 fallback and midpoint-preserving transition retargeting."),
    0x00438750: ("rf_entity_body_state_is_resident", "death-animation-decode", "Returns true when the requested body state is current or pending."),
    0x00436490: ("rf_entity_request_body_action", "body-action-decode", "Validates one of 45 action records and starts its VMesh action with mix, hold-last, and optional sound."),
    0x00436540: ("rf_entity_body_action_is_active", "body-action-decode", "Resolves a body-action slot and tests whether its VMesh action has nonzero remaining time."),
    0x00585670: ("rf_character_instance_initialize", "animation-mix-decode", "Initializes CharacterInstance matrices, 16 active animation records, root offset, counters, and freeze/alone indices."),
    0x005875B0: ("rf_character_instance_start_action", "animation-action-records", "Starts or restarts a non-state animation record and writes mix, start tick, and optional hold-last ownership."),
    0x00585FD0: ("rf_character_instance_evaluate_pose", "animation-mix-decode", "Evaluates normalized per-bone state/action contributions and produces a parent-first composed pose."),
    0x00585A50: ("rf_character_blend_local_transforms", "animation-mix-decode", "Blends weighted translation and ordered quaternion contributions for one local transform."),
    0x00583D20: ("rf_quaternion_interpolate", "animation-mix-decode", "Interpolates quaternions with the decoded shortest-path and degenerate-input handling."),
    0x005BA560: ("rf_rfa_track_weight_at_time", "animation-mix-decode", "Returns raw or ramped and capped track weight using authored ramp-in and ramp-out windows."),
    0x00587C20: ("rf_matrix43_compose_parent_local", "animation-mix-decode", "Performs affine parent-first Matrix43 composition for hierarchy evaluation."),
    0x00586790: ("rf_character_build_skin_transforms", "animation-mix-decode", "Builds final skinning transforms from the evaluated local hierarchy and bind-space data."),
    0x005876A0: ("rf_character_animation_remaining_time", "animation-action-records", "Returns the remaining time for an active CharacterInstance animation record."),
    0x0043B4F0: ("rf_entity_build_animation_tables", "animation-trigger-decode", "Loads canonical body state/action tables and copies state-owned trigger descriptors into animations."),
    0x005884E0: ("rf_animation_registry_load", "animation-trigger-decode", "Loads or resolves an animation registry entry used by entity animation-table construction."),
    0x005885D0: ("rf_animation_trigger_append", "animation-trigger-decode", "Appends a named animation trigger and converts its authored frame to RF ticks."),
    0x00588690: ("rf_animation_trigger_set", "animation-trigger-decode", "Updates an existing named animation trigger or appends it when absent."),
    0x00565060: ("rf_character_trigger_query", "animation-trigger-decode", "Queries a named CharacterInstance animation trigger for the current update."),
    0x004401C0: ("rf_entity_play_footstep_trigger", "animation-trigger-decode", "Consumes left/right footstep triggers and selects the corresponding half of the authored sound-set variants."),
    0x00629B60: ("rf_body_state_names_initialize", "death-selector-decode", "Constructs RF's 23 canonical body-state names."),
    0x00629D60: ("rf_body_action_names_initialize", "body-action-decode", "Constructs RF's 45 canonical body-action names as contiguous eight-byte RF string objects."),

    # First-person gun semantic action/state ownership.
    0x004E6070: ("rf_fpgun_dispatch_semantic_action", "fpgun-action-dispatch", "Local-owner-only dispatcher for 12 semantic slots; resets action context, starts the held VMesh action, and replaces the live action sound."),
    0x004E61D0: ("rf_fpgun_clear_action_sound_handles", "fpgun-action-dispatch", "Stops every valid live action-sound handle in the active fpgun definition and writes -1."),
    0x004E6E30: ("rf_fpgun_request_fire_action", "fpgun-action-dispatch", "Requests alt_fire when admitted and available; otherwise requests fire."),
    0x004E6FB0: ("rf_fpgun_request_fire_fail_action", "fpgun-action-dispatch", "Dispatches fire_fail and arms the decoded idle timestamp gate."),
    0x004E6FE0: ("rf_fpgun_request_reload_action", "fpgun-action-dispatch", "Performs explicit idle cleanup and dispatches reload when admitted."),
    0x004E70A0: ("rf_fpgun_cleanup_idle_actions", "fpgun-action-dispatch", "Cleans idle_1, idle_2, and idle_3 mesh-action and sound records."),
    0x004E71E0: ("rf_fpgun_request_holster_action", "fpgun-action-dispatch", "Requests holster from the weapon-selection path."),
    0x004E72C0: ("rf_fpgun_request_draw_action", "fpgun-action-dispatch", "Requests draw from the frame path and arms its duration gate."),
    0x004EBC30: ("rf_fpgun_action_is_active", "fpgun-action-dispatch", "Resolves a semantic action and tests for nonzero VMesh remaining time."),
    0x004EBFC0: ("rf_fpgun_custom_action_busy", "fpgun-action-dispatch", "Returns custom_start active OR custom_leave active."),
    0x004EBD20: (None, "fpgun-action-dispatch", "Writes a fpgun timestamp gate with raw values 20000 and 40000. Units and stronger gameplay semantics remain unresolved."),
    0x004E62A0: ("rf_fpgun_state_is_resident", "fpgun-state-decode", "Returns true when a semantic fpgun state is current or pending."),
    0x004E73F0: ("rf_fpgun_update_state_transition", "fpgun-state-decode", "Advances and promotes the 0.2-second fpgun state crossfade and writes linear weights."),
    0x004E75D0: ("rf_fpgun_select_state", "fpgun-state-decode", "Selects loop_fire, idle, or run under the recovered priority rules."),
    0x004E7820: ("rf_fpgun_request_state", "fpgun-state-decode", "Resolves and installs the next state with midpoint-preserving 0.2-second retargeting."),
    0x004E8980: ("rf_fpgun_sway_is_eligible", "fpgun-state-decode", "Gates sway on owner, settings, weapon identity, and inactive reload/custom actions."),
    0x004E6880: ("rf_fpgun_assets_initialize", "fpgun-vmesh-decode", "Loads $1st Person Mesh into definition +0x48 and independently loads $Spark VFX into +0x500."),
    0x004EC740: ("rf_fpgun_selected_mesh_resolve", "fpgun-vmesh-decode", "Returns the ordinary selected mesh at definition +0x48, with two verified special-table substitutions; it does not return Spark VFX +0x500."),
    0x00561C50: ("rf_vmesh_type1_v3m_load", "fpgun-vmesh-decode", "Creates a tag-1 VMesh wrapper, copies its filename, and parses the V3M payload."),
    0x00561DE0: ("rf_vmesh_type3_vfx_load", "fpgun-vmesh-decode", "Creates a tag-3 VMesh wrapper and its optional 36-byte Spark-VFX payload."),

    # Weapon/reload/projectile paths closed by final reports.
    0x00508990: ("rf_weapon_definition_parse", "weapon-table-decode", "Parses one weapons.tbl definition and its recovered flags, ammo, action, projectile, zoom, and impact fields."),
    0x00431790: ("rf_weapon_reload_request", "reload-commit-decode", "Stages clip, reserve, and weapon identity; arms independent timers and starts body/fpgun presentation. Multiplayer authority commits immediately."),
    0x00421180: ("rf_entity_weapon_update", "reload-commit-decode", "Owns entity weapon/reload timestamp update, standalone terminal commit or cancellation, clip ejection, and special zero-drain events."),
    0x00421480: ("rf_weapon_present_reload_clip_ejection", "reload-clip-ejection-decode", "Presentation-only clip model and Foley spawn; this path does not mutate ammo."),
    0x00431EF0: ("rf_weapon_decrement_loaded_ammo", "special-clip-drain-decode", "Decrements exactly one loaded unit and clamps at zero."),
    0x00431DF0: ("rf_ai_switch_to_default_primary_after_launcher_exhaustion", "ai-ammo-decode", "Grants and selects the archetype Default Primary and resets active weapon actions; it does not refill the exhausted launcher."),
    0x00403AB0: ("rf_entity_inventory_grant_weapon", "ai-ammo-decode", "Grants a weapon; quantity -1 initializes one full clip only when the weapon is newly owned."),
    0x00511020: ("rf_weapon_is_riot_stick", "special-clip-drain-decode", "Tests exact Riot Stick weapon identity."),
    0x00511040: ("rf_weapon_has_flame_flag", "special-clip-drain-decode", "Tests weapons.tbl Flags2 bit 0x40, whose literal token is flame."),
    0x004365F0: ("rf_entity_add_weapon_ammo", "reload-commit-decode", "Adds reserve ammo; an active matching reload also adjusts staged reserve and may request reload."),
    0x0050C340: ("rf_projectile_object_contact", "direct-target-damage", "Handles direct projectile/common-object contact: hit factor and death preselection, direct damage, then the radial pass."),
    0x004905B0: (None, "piercing-contact-decode", "Separate piercing-contact visitor; applies hit factor, damage, death/flinch override, and returns whether traversal continues. Broader function semantics remain unnamed."),
    0x0050B590: ("rf_projectile_world_contact_response", "weapon-impact-decode", "Handles ordinary projectile contact with static world geometry."),
    0x0050C0C0: ("rf_weapon_present_world_impact", "weapon-impact-decode", "Shared world-impact presentation: decal, material sound, and all authored impact VClips."),
    0x0050BD40: ("rf_weapon_create_impact_decal", "weapon-impact-decode", "Creates the weapon impact decal or scorch presentation."),
}


# address: (name, optional declaration, evidence tag, verified summary)
GLOBALS = {
    0x006FB208: ("rf_ambient_sound_list_head", None, "world-uid-ownership", "Sentinel/head link for the intrusive list populated by RFL section 0x500 ambient-sound records; each record stores its UID at +0x08."),
    0x006FC3B8: ("rf_particle_emitter_registry", None, "world-uid-ownership", "Vector-like pointer registry populated by RFL section 0xA00 particle emitters; record UID is at +0x00."),
    0x006FC3C4: ("rf_bolt_emitter_registry", None, "world-uid-ownership", "Vector-like pointer registry populated by RFL section 0xE00 bolt emitters; record UID is at +0x00."),
    0x006FC3D0: ("rf_rfl_light_registry", None, "world-uid-ownership", "Vector-like pointer registry populated by RFL section 0x300 runtime lights; record UID is at +0x00."),
    0x006FC3F4: ("rf_push_region_registry", None, "world-uid-ownership", "Vector-like pointer registry populated by RFL section 0x1100 push regions; shape id is at +0x00, UID at +0x04, raw flags at +0x08, and enabled byte at +0x68."),
    0x00663128: ("rf_mission_event_type_names", "const char *rf_mission_event_type_names[90];", "mission-event-runtime", "Exact retail case-insensitive mission event name table indexed from Play_Sound=0 through Reverse_Mover=89."),
    0x00662E10: ("rf_multiplayer_bbox_hit_regions_enabled", "unsigned char rf_multiplayer_bbox_hit_regions_enabled;", "mp-hit-region-decode", "Initialized to 1 and read-only in this image; gates the stock multiplayer AABB hit-region policy."),
    0x00662F74: ("rf_fpgun_state_names", "const char *rf_fpgun_state_names[3];", "fpgun-state-decode", "Fixed semantic state table: idle, run, loop_fire."),
    0x00662F80: ("rf_fpgun_action_names", "const char *rf_fpgun_action_names[12];", "fpgun-action-dispatch", "Fixed semantic action table: fire, alt_fire, fire_fail, idle_1, idle_2, idle_3, draw, holster, reload, jump, custom_start, custom_leave."),
    0x00683328: ("rf_body_action_names", None, "body-action-decode", "Forty-five contiguous eight-byte RF string objects in canonical body-action slot order."),
    0x00666FA4: ("rf_clutter_list_head", None, "death-selector-decode", "Intrusive list root for common-object type-4 clutter; this is not the corpse list."),
    0x00681D84: ("rf_corpse_list_head", None, "corpse-lifecycle-decode", "Intrusive list root for common-object type-7 corpses."),
    0x00704E81: ("rf_multiplayer_runtime_mode", "unsigned char rf_multiplayer_runtime_mode;", "respawn-decode", "Multiplayer runtime-mode byte set during multiplayer initialization and cleared during teardown."),
    0x00704E82: ("rf_multiplayer_server_authority", "unsigned char rf_multiplayer_server_authority;", "respawn-decode", "Persistent multiplayer server/authority byte; the dedicated/server startup route sets it, but it is not dedicated-only or startup-only."),
    0x00704ED8: ("rf_multiplayer_game_flags", "unsigned int rf_multiplayer_game_flags;", "respawn-decode", "Multiplayer game-rule flags; Weapons Stay is 0x10 and Force Respawn is 0x20."),
    0x00757660: ("rf_respawn_point_count", "int rf_respawn_point_count;", "respawn-decode", "Number of loaded 68-byte multiplayer respawn-point records."),
    0x00757BC8: ("rf_respawn_points", None, "respawn-decode", "Base of the loaded 68-byte multiplayer respawn-point records."),
    0x0087C318: ("rf_local_fpgun_player", None, "fpgun-action-dispatch", "Local first-person-gun player owner used by semantic-action dispatcher equality admission."),
    0x0087C688: ("rf_manual_respawn_gate_event", None, "respawn-decode", "Manual-respawn gate event/timestamp handle; this is not evidence of spawn protection."),
    0x00911C94: ("rf_weapon_id_riot_stick", "int rf_weapon_id_riot_stick;", "special-clip-drain-decode", "Resolved Riot Stick weapon id."),
    0x00911CC0: ("rf_weapon_id_rocket_launcher", "int rf_weapon_id_rocket_launcher;", "direct-target-damage", "Resolved Rocket Launcher weapon id used by special damage/death policy."),
    0x00911CA0: ("rf_weapon_id_shoulder_cannon", "int rf_weapon_id_shoulder_cannon;", "direct-target-damage", "Resolved Shoulder Cannon weapon id used by special damage/death policy."),
    0x00911CD8: ("rf_weapon_id_apc_rocket", "int rf_weapon_id_apc_rocket;", "direct-target-damage", "Resolved APC Rocket weapon id used by special damage/death policy."),
    0x00911C70: ("rf_weapon_id_fighter_rocket", "int rf_weapon_id_fighter_rocket;", "direct-target-damage", "Resolved Fighter Rocket weapon id used by special damage/death policy."),
    0x00911CA4: ("rf_weapon_id_heap", "int rf_weapon_id_heap;", "direct-target-damage", "Resolved H.E.A.P. weapon id used by special damage/death policy."),
    0x00911C84: ("rf_weapon_id_shotgun", "int rf_weapon_id_shotgun;", "direct-target-damage", "Resolved Shotgun weapon id used by special damage/death policy."),
    0x00D035E0: ("rf_renderer_light_change_serial", "unsigned int rf_renderer_light_change_serial;", "rfl-light-decode", "Renderer light cache-invalidation generation; this is a serial, not a count."),
    0x00D035E4: ("rf_renderer_object_count", "unsigned int rf_renderer_object_count;", "rfl-light-decode", "Renderer object count, distinct from the adjacent light change serial and active-world-light count."),
    0x00D035E8: ("rf_renderer_active_world_light_count", "unsigned int rf_renderer_active_world_light_count;", "rfl-light-decode", "Active world-light count; the world pass consumes at most 32 entries."),
    0x00663B14: ("rf_renderer_lights_enabled", "unsigned int rf_renderer_lights_enabled;", "rfl-light-decode", "Master light-enable flag; clearing it makes every active-light builder return zero."),
}


TYPE_DECLARATIONS = r"""
typedef enum RFFpgunSemanticAction {
    RF_FPGUN_ACTION_FIRE = 0,
    RF_FPGUN_ACTION_ALT_FIRE = 1,
    RF_FPGUN_ACTION_FIRE_FAIL = 2,
    RF_FPGUN_ACTION_IDLE_1 = 3,
    RF_FPGUN_ACTION_IDLE_2 = 4,
    RF_FPGUN_ACTION_IDLE_3 = 5,
    RF_FPGUN_ACTION_DRAW = 6,
    RF_FPGUN_ACTION_HOLSTER = 7,
    RF_FPGUN_ACTION_RELOAD = 8,
    RF_FPGUN_ACTION_JUMP = 9,
    RF_FPGUN_ACTION_CUSTOM_START = 10,
    RF_FPGUN_ACTION_CUSTOM_LEAVE = 11
} RFFpgunSemanticAction;

typedef enum RFRflSectionId {
    RF_RFL_SECTION_LIGHTS = 0x300,
    RF_RFL_SECTION_AMBIENT_SOUNDS = 0x500,
    RF_RFL_SECTION_EVENTS = 0x600,
    RF_RFL_SECTION_MULTIPLAYER_RESPAWNS = 0x700,
    RF_RFL_SECTION_PARTICLE_EMITTERS = 0xA00,
    RF_RFL_SECTION_BOLT_EMITTERS = 0xE00,
    RF_RFL_SECTION_PUSH_REGIONS = 0x1100,
    RF_RFL_SECTION_LIGHTMAPS = 0x1200,
    RF_RFL_SECTION_ENTITIES = 0x30000,
    RF_RFL_SECTION_ITEMS = 0x40000,
    RF_RFL_SECTION_CLUTTER = 0x50000,
    RF_RFL_SECTION_TRIGGERS = 0x60000,
    RF_RFL_SECTION_PLAYER_START = 0x70000
} RFRflSectionId;

typedef enum RFMissionEventType {
    RF_EVENT_PLAY_SOUND = 0,
    RF_EVENT_SLAY_OBJECT = 1,
    RF_EVENT_REMOVE_OBJECT = 2,
    RF_EVENT_INVERT = 3,
    RF_EVENT_TELEPORT = 4,
    RF_EVENT_GOTO = 5,
    RF_EVENT_GOTO_PLAYER = 6,
    RF_EVENT_LOOK_AT = 7,
    RF_EVENT_SHOOT_AT = 8,
    RF_EVENT_SHOOT_ONCE = 9,
    RF_EVENT_EXPLODE = 10,
    RF_EVENT_PLAY_ANIMATION = 11,
    RF_EVENT_PLAY_CUSTOM_ANIMATION = 12,
    RF_EVENT_HEAL = 13,
    RF_EVENT_ARMOR = 14,
    RF_EVENT_MESSAGE = 15,
    RF_EVENT_WHEN_DEAD = 16,
    RF_EVENT_CONTINUOUS_DAMAGE = 17,
    RF_EVENT_SHAKE_PLAYER = 18,
    RF_EVENT_GIVE_ITEM_TO_PLAYER = 19,
    RF_EVENT_CYCLIC_TIMER = 20,
    RF_EVENT_SWITCH_MODEL = 21,
    RF_EVENT_LOAD_LEVEL = 22,
    RF_EVENT_SPAWN_OBJECT = 23,
    RF_EVENT_MAKE_INVULNERABLE = 24,
    RF_EVENT_MAKE_WALK = 25,
    RF_EVENT_MAKE_FLY = 26,
    RF_EVENT_DROP_POINT_MARKER = 27,
    RF_EVENT_FOLLOW_WAYPOINTS = 28,
    RF_EVENT_FOLLOW_PLAYER = 29,
    RF_EVENT_SET_FRIENDLINESS = 30,
    RF_EVENT_SET_LIGHT_STATE = 31,
    RF_EVENT_SWITCH = 32,
    RF_EVENT_SWAP_TEXTURES = 33,
    RF_EVENT_SET_AI_MODE = 34,
    RF_EVENT_GOAL_CREATE = 35,
    RF_EVENT_GOAL_CHECK = 36,
    RF_EVENT_GOAL_SET = 37,
    RF_EVENT_ATTACK = 38,
    RF_EVENT_PARTICLE_STATE = 39,
    RF_EVENT_SET_LIQUID_DEPTH = 40,
    RF_EVENT_MUSIC_START = 41,
    RF_EVENT_MUSIC_STOP = 42,
    RF_EVENT_BOLT_STATE = 43,
    RF_EVENT_SET_GRAVITY = 44,
    RF_EVENT_ALARM_SIREN = 45,
    RF_EVENT_ALARM = 46,
    RF_EVENT_GO_UNDERCOVER = 47,
    RF_EVENT_DELAY = 48,
    RF_EVENT_MONITOR_STATE = 49,
    RF_EVENT_UNHIDE = 50,
    RF_EVENT_PUSH_REGION_STATE = 51,
    RF_EVENT_WHEN_HIT = 52,
    RF_EVENT_HEADLAMP_STATE = 53,
    RF_EVENT_ITEM_PICKUP_STATE = 54,
    RF_EVENT_CUTSCENE = 55,
    RF_EVENT_STRIP_PLAYER_WEAPONS = 56,
    RF_EVENT_FOG_STATE = 57,
    RF_EVENT_DETACH = 58,
    RF_EVENT_SKYBOX_STATE = 59,
    RF_EVENT_FORCE_MONITOR_UPDATE = 60,
    RF_EVENT_BLACK_OUT_PLAYER = 61,
    RF_EVENT_TURN_OFF_PHYSICS = 62,
    RF_EVENT_TELEPORT_PLAYER = 63,
    RF_EVENT_HOLSTER_WEAPON = 64,
    RF_EVENT_HOLSTER_PLAYER_WEAPON = 65,
    RF_EVENT_MODIFY_ROTATING_MOVER = 66,
    RF_EVENT_CLEAR_ENDGAME_IF_KILLED = 67,
    RF_EVENT_WIN_PS2_DEMO = 68,
    RF_EVENT_ENABLE_NAVPOINT = 69,
    RF_EVENT_PLAY_VCLIP = 70,
    RF_EVENT_ENDGAME = 71,
    RF_EVENT_MOVER_PAUSE = 72,
    RF_EVENT_COUNTDOWN_BEGIN = 73,
    RF_EVENT_COUNTDOWN_END = 74,
    RF_EVENT_WHEN_COUNTDOWN_OVER = 75,
    RF_EVENT_ACTIVATE_CAPEK_SHIELD = 76,
    RF_EVENT_WHEN_ENTER_VEHICLE = 77,
    RF_EVENT_WHEN_TRY_EXIT_VEHICLE = 78,
    RF_EVENT_FIRE_WEAPON_NO_ANIM = 79,
    RF_EVENT_NEVER_LEAVE_VEHICLE = 80,
    RF_EVENT_DROP_WEAPON = 81,
    RF_EVENT_IGNITE_ENTITY = 82,
    RF_EVENT_WHEN_CUTSCENE_OVER = 83,
    RF_EVENT_WHEN_COUNTDOWN_REACHES = 84,
    RF_EVENT_DISPLAY_FULLSCREEN_IMAGE = 85,
    RF_EVENT_DEFUSE_NUKE = 86,
    RF_EVENT_WHEN_LIFE_REACHES = 87,
    RF_EVENT_WHEN_ARMOR_REACHES = 88,
    RF_EVENT_REVERSE_MOVER = 89
} RFMissionEventType;

typedef struct RFCharacterActiveAnimRecord {
    int animation_index;
    int current_tick;
    float mix_percent;
} RFCharacterActiveAnimRecord;
"""


# Exact instruction-level label. It is not a function start and must not rename 0x41FCB0.
INSTRUCTIONS = {
    0x0041FDC0: (
        "rf_player_death_extension_stub",
        "death-fpgun-boundary",
        "Retail RF.exe implements this extension point as a one-byte ret with no side effects. Dash Faction hooks it; that hook behavior is not retail behavior.",
    ),
}


# Superseded exact lines are removed before the current verified summary is appended.
# This keeps corrected contracts additive without leaving contradictory historical text.
RETIRED_FUNCTION_COMMENTS = {
    0x004F73F0: (
        "UNREALRED VERIFIED [mission-event-runtime]: Routes a target identifier across mission events and three auxiliary authored-runtime registries, invoking each owner's forward activation path when found.",
        "UNREALRED VERIFIED [mission-event-runtime]: Routes a target identifier to a type-6 event, type-5 or type-8 common object, or one auxiliary authored-runtime registry and invokes that owner's forward activation path.",
    ),
    0x004FC670: (
        "UNREALRED VERIFIED [mission-event-remove-object]: Remove_Object type 2: for every authored target, marks a resolved common object for deferred deletion or invokes the matching removal/disable path in four auxiliary UID registries.",
    ),
    0x004FE940: (
        "UNREALRED VERIFIED [mission-event-when-dead]: One-shot monitor: after delayed-event upkeep, waits until no target has common-object flag 0x400000 set, or the authored option admits any missing target, then activates resolvable event, mover, and auxiliary-runtime targets.",
    ),
}


def hex_ea(ea):
    return "0x%08X" % ea


def is_auto_name(name):
    return not name or bool(AUTO_NAME_PATTERN.match(name))


def verified_comment(tag, summary):
    return "UNREALRED VERIFIED [%s]: %s" % (tag, summary)


def append_comment(existing, addition):
    existing = existing or ""
    if addition in existing:
        return existing, False
    return ((existing.rstrip() + "\n" + addition).lstrip(), True)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as input_file:
        for chunk in iter(lambda: input_file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def name_conflict(ea, requested_name):
    if not requested_name:
        return ""
    existing_ea = idc.get_name_ea_simple(requested_name)
    if existing_ea != idc.BADADDR and existing_ea != ea:
        return hex_ea(existing_ea)
    return ""


def apply_missing_name(ea, requested_name, flags):
    current_name = idc.get_name(ea)
    if current_name == requested_name:
        return "already_named"
    if not is_auto_name(current_name):
        return "preserved_existing"
    if name_conflict(ea, requested_name):
        return "desired_name_conflict"
    if not ida_name.set_name(ea, requested_name, flags):
        return "name_failed"
    return "named" if idc.get_name(ea) == requested_name else "verification_failed"


def preflight_targets():
    failures = []
    for ea, (requested_name, _, _) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea:
            failures.append("missing exact function start at %s" % hex_ea(ea))
        elif requested_name and is_auto_name(ida_funcs.get_func_name(ea)):
            conflict = name_conflict(ea, requested_name)
            if conflict:
                failures.append(
                    "desired function name %s at %s is already used at %s"
                    % (requested_name, hex_ea(ea), conflict)
                )
    for ea, (requested_name, _, _, _) in sorted(GLOBALS.items()):
        if ida_segment.getseg(ea) is None:
            failures.append("unmapped global target at %s" % hex_ea(ea))
        elif is_auto_name(idc.get_name(ea)):
            conflict = name_conflict(ea, requested_name)
            if conflict:
                failures.append(
                    "desired global name %s at %s is already used at %s"
                    % (requested_name, hex_ea(ea), conflict)
                )
    for ea, (requested_name, _, _) in sorted(INSTRUCTIONS.items()):
        if not ida_bytes.is_loaded(ea):
            failures.append("unloaded instruction target at %s" % hex_ea(ea))
        elif is_auto_name(idc.get_name(ea)):
            conflict = name_conflict(ea, requested_name)
            if conflict:
                failures.append(
                    "desired instruction name %s at %s is already used at %s"
                    % (requested_name, hex_ea(ea), conflict)
                )
    if failures:
        raise RuntimeError("Annotation preflight failed: " + "; ".join(failures))


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path as argv[1].")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    executable_path = ida_nalt.get_input_file_path()
    executable_sha256 = sha256_file(executable_path)
    if executable_sha256 != EXPECTED_SHA256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (EXPECTED_SHA256, executable_sha256)
        )

    preflight_targets()

    report = {
        "database": idc.get_idb_path(),
        "database_saved": False,
        "input_path": executable_path,
        "input_sha256": executable_sha256,
        "functions": [],
        "globals": [],
        "instructions": [],
        "type_declaration_errors": idc.parse_decls(TYPE_DECLARATIONS, ida_typeinf.PT_SIL),
    }

    for ea, (requested_name, tag, summary) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(ea)
        exact_start = bool(function and function.start_ea == ea)
        current_name = ida_funcs.get_func_name(ea) if exact_start else idc.get_name(ea)
        name_status = "comment_only" if requested_name is None else ""
        if requested_name is not None:
            if not exact_start:
                name_status = "not_function_start"
            elif current_name == requested_name:
                name_status = "already_named"
            elif is_auto_name(current_name):
                name_status = apply_missing_name(
                    ea,
                    requested_name,
                    ida_name.SN_NOWARN | ida_name.SN_PUBLIC,
                )
            else:
                name_status = "preserved_existing"

        addition = verified_comment(tag, summary)
        comment_status = "not_function_start"
        final_comment = ""
        if exact_start:
            old_comment = ida_funcs.get_func_cmt(function, True) or ""
            retired = RETIRED_FUNCTION_COMMENTS.get(ea, ())
            normalized_comment = old_comment
            for retired_line in retired:
                normalized_comment = normalized_comment.replace(retired_line, "")
            normalized_comment = "\n".join(
                line for line in normalized_comment.splitlines() if line.strip()
            )
            normalized = normalized_comment != old_comment
            if normalized and not ida_funcs.set_func_cmt(function, normalized_comment, True):
                raise RuntimeError("Failed to retire superseded comment at %s" % hex_ea(ea))
            old_comment = ida_funcs.get_func_cmt(function, True) or ""
            new_comment, changed = append_comment(old_comment, addition)
            comment_ok = True if not changed else bool(ida_funcs.set_func_cmt(function, new_comment, True))
            comment_status = (
                "replaced_and_appended"
                if normalized and changed and comment_ok
                else "replaced"
                if normalized and not changed
                else "appended"
                if changed and comment_ok
                else "existing"
                if not changed
                else "failed"
            )
            final_comment = ida_funcs.get_func_cmt(function, True) or ""

        report["functions"].append(
            {
                "address": hex_ea(ea),
                "requested_name": requested_name or "",
                "current_name_before": current_name or "",
                "current_name_after": ida_funcs.get_func_name(ea) if exact_start else idc.get_name(ea),
                "exact_function_start": exact_start,
                "name_status": name_status,
                "comment_status": comment_status,
                "comment_verified": addition in final_comment,
                "prototype_preserved": idc.get_type(ea) or "",
                "code_refs": [hex_ea(ref) for ref in idautils.CodeRefsTo(ea, False)],
            }
        )

    for ea, (requested_name, declaration, tag, summary) in sorted(GLOBALS.items()):
        current_name = idc.get_name(ea)
        name_status = apply_missing_name(
            ea, requested_name, ida_name.SN_NOWARN | ida_name.SN_PUBLIC
        )

        final_name = idc.get_name(ea) or requested_name
        applied_declaration = (
            declaration.replace(requested_name, final_name, 1)
            if declaration and final_name != requested_name
            else declaration
        )
        existing_type = idc.get_type(ea) or ""
        if not applied_declaration:
            typed = True
            type_status = "not_requested"
        elif ida_nalt.is_userti(ea):
            typed = True
            type_status = "preserved_existing"
        else:
            typed = bool(idc.SetType(ea, applied_declaration))
            type_status = "applied" if typed else "failed"
        addition = verified_comment(tag, summary)
        old_comment = ida_bytes.get_cmt(ea, True) or ""
        new_comment, changed = append_comment(old_comment, addition)
        comment_ok = True if not changed else bool(ida_bytes.set_cmt(ea, new_comment, True))
        final_comment = ida_bytes.get_cmt(ea, True) or ""
        report["globals"].append(
            {
                "address": hex_ea(ea),
                "requested_name": requested_name,
                "current_name_before": current_name or "",
                "current_name_after": idc.get_name(ea),
                "name_status": name_status,
                "declaration": applied_declaration or "",
                "typed": typed,
                "type_before": existing_type,
                "type_after": idc.get_type(ea) or "",
                "type_status": type_status,
                "comment_status": "appended" if changed and comment_ok else "existing" if not changed else "failed",
                "comment_verified": addition in final_comment,
            }
        )

    for ea, (requested_name, tag, summary) in sorted(INSTRUCTIONS.items()):
        current_name = idc.get_name(ea)
        name_status = apply_missing_name(ea, requested_name, ida_name.SN_NOWARN)
        addition = verified_comment(tag, summary)
        old_comment = ida_bytes.get_cmt(ea, True) or ""
        new_comment, changed = append_comment(old_comment, addition)
        comment_ok = True if not changed else bool(ida_bytes.set_cmt(ea, new_comment, True))
        final_comment = ida_bytes.get_cmt(ea, True) or ""
        report["instructions"].append(
            {
                "address": hex_ea(ea),
                "requested_name": requested_name,
                "current_name_after": idc.get_name(ea),
                "name_status": name_status,
                "comment_status": "appended" if changed and comment_ok else "existing" if not changed else "failed",
                "comment_verified": addition in final_comment,
            }
        )

    failures = 0
    failures += sum(
        1
        for entry in report["functions"]
        if not entry["exact_function_start"]
        or entry["name_status"] in (
            "name_failed",
            "not_function_start",
            "desired_name_conflict",
            "verification_failed",
        )
        or not entry["comment_verified"]
    )
    failures += sum(
        1
        for entry in report["globals"]
        if entry["name_status"] in (
            "name_failed",
            "desired_name_conflict",
            "verification_failed",
        )
        or not entry["typed"]
        or not entry["comment_verified"]
    )
    failures += sum(
        1
        for entry in report["instructions"]
        if entry["name_status"] in (
            "name_failed",
            "desired_name_conflict",
            "verification_failed",
        )
        or not entry["comment_verified"]
    )
    failures += int(report["type_declaration_errors"] or 0)

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    if failures:
        print(
            "UNREALRED_RUNTIME_ANNOTATE functions=%d globals=%d instructions=%d "
            "type_errors=%d failures=%d"
            % (
                len(report["functions"]),
                len(report["globals"]),
                len(report["instructions"]),
                report["type_declaration_errors"],
                failures,
            )
        )
        raise RuntimeError("One or more verified runtime annotations failed; inspect the JSON report.")
    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save the canonical database; inspect the JSON report.")
    report["database_saved"] = True
    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_RUNTIME_ANNOTATE functions=%d globals=%d instructions=%d "
        "type_errors=%d failures=0"
        % (
            len(report["functions"]),
            len(report["globals"]),
            len(report["instructions"]),
            report["type_declaration_errors"],
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
