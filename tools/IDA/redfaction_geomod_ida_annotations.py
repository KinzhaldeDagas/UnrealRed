import hashlib
import json
import os
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_name
import ida_nalt
import idautils
import idc


FUNCTION_RANGES = {
    0x004869E0: 0x00486A07,
    0x0049C440: 0x0049C7D4,
    0x0049C7E0: 0x0049CB29,
    0x0062D8F0: 0x0062D911,
    0x0062D920: 0x0062D941,
    0x0062DAA0: 0x0062DAC1,
    0x0062DAD0: 0x0062DAF1,
}

FUNCTIONS = {
    0x0040CFF0: (
        "rf_sqrt_float",
        "Returns single-precision square root through the x87 __CIsqrt helper; the inherited decorated log label is incorrect.",
    ),
    0x004108A0: (
        "rf_cos_float",
        "Returns single-precision cosine through the x87 __CIcos helper; the inherited decorated log label is incorrect.",
    ),
    0x004108E0: (
        "rf_sin_float",
        "Returns single-precision sine through the x87 __CIsin helper; the inherited decorated log label is incorrect.",
    ),
    0x00455F50: (
        "rf_floor_float",
        "Returns floor(value) as a float through rf_floor_float_core; the inherited decorated log label is incorrect.",
    ),
    0x00455F70: (
        "rf_floor_float_core",
        "Calls CRT floor(double) for the supplied float and returns the rounded-down result as a float.",
    ),
    0x00419510: (
        "rf_solid_destroy",
        "Destroys a solid and deletes its allocation when ownership flag bit 0 is set.",
    ),
    0x0041CB90: (
        "rf_face_is_liquid",
        "Returns Face flag bit 0x04. Normal collision-tree insertion excludes these faces, and world sweeps include them only when query flag 0x1000 is set.",
    ),
    0x0042B710: (
        "rf_driller_contact_geomod_update",
        "Sweeps each active drill contact against RF world collision, averages accepted contacts, chooses the single/double driller cutter, and submits one GeoMod operation.",
    ),
    0x0040D030: (
        "rf_vector_add",
        "Adds two three-float vectors; GeoRegion cutter deformation adds the scaled constraint normal to a plane-projected vertex.",
    ),
    0x0040D110: (
        "rf_vector_dot",
        "Returns the dot product of two three-float vectors; GeoRegion compatibility thresholds are 0.95 and -0.1.",
    ),
    0x0040CF10: (
        "rf_vector_subtract",
        "Subtracts one three-float vector from another and returns the result through the caller-provided vector object.",
    ),
    0x0040D1C0: (
        "rf_vector_length_squared",
        "Returns x*x + y*y + z*z without applying a square root.",
    ),
    0x0040D200: (
        "rf_vector_scale",
        "Multiplies a three-float vector by a scalar and returns the result through the caller-provided vector object.",
    ),
    0x0040D480: (
        "rf_vector_accumulate",
        "Adds a supplied vector into the receiver; GeoRegion admission accumulates saved-operation plane corrections into the cutter origin.",
    ),
    0x0040D4C0: (
        "rf_vector_divide",
        "Divides each component of a three-float vector by a scalar and writes the result to the supplied destination.",
    ),
    0x0040D520: (
        "rf_matrix3_copy",
        "Copies the three 12-byte rows of an RF 3x3 orientation matrix; this is not a quaternion normalizer.",
    ),
    0x00418270: (
        "rf_physical_debris_list_init",
        "Initializes the shared physical-debris sentinel list used by extracted GeoMod solids and authored mesh debris.",
    ),
    0x004182C0: (
        "rf_physical_debris_expiry_health_update",
        "Marks physical debris for deferred deletion when its optional timer expires or health reaches zero.",
    ),
    0x00418350: (
        "rf_physical_debris_contact_response",
        "Type-3 contact callback: emits the transient material impact effect when present and otherwise returns response code 2 for rigid-body impulse resolution.",
    ),
    0x00418390: (
        "rf_physical_debris_contact_effect",
        "Selects a size-banded material effect and emits it at the physical debris contact point.",
    ),
    0x00418470: (
        "rf_geomod_debris_update",
        "Updates enabled physical GeoMod debris, deletes pieces below the world floor, and dispatches configured first-contact bounce events or material audio.",
    ),
    0x00418AB0: (
        "rf_geomod_debris_object_create",
        "Creates a type-3 rigid body backed directly by the extracted solid, derives radius and health, registers flag-0x10 dynamic collision, and links the physical-debris list.",
    ),
    0x004190E0: (
        "rf_geomod_debris_object_destroy",
        "Destroys physical GeoMod debris; ownership bit 0x40000000 frees the extracted solid.",
    ),
    0x00419470: (
        "rf_geomod_debris_bounce_event_resolve",
        "Resolves either a shared bounce event or one of ten indexed event entries and its associated count.",
    ),
    0x004194F0: (
        "rf_physics_state_is_enabled",
        "Returns whether physics-state flag bit 0x80000000 is set at state offset 0x120; callers pass object +0x88.",
    ),
    0x00419580: (
        "rf_geomod_debris_spawn_config_init",
        "Initializes the 100-byte physical-debris spawn configuration and its position, orientation, motion, timer, material, flags, and event fields.",
    ),
    0x0041C860: (
        "rf_vector_subtract_in_place",
        "Subtracts the supplied three-float vector from the receiver in place.",
    ),
    0x0041F060: (
        "rf_physics_state_deactivate",
        "Clears enabled bit 0x80000000, sets settled bits 0x18000000, and zeros linear velocity plus both angular-motion vectors.",
    ),
    0x00449C40: (
        "rf_geomod_network_history_append",
        "Copies a 100-byte runtime GeoMod operation into the server history used for synchronization.",
    ),
    0x00449D40: (
        "rf_geomod_operation_init",
        "Initializes vectors at +0x08, +0x14, +0x40, +0x4C, and +0x58 in the 100-byte runtime GeoMod operation.",
    ),
    0x00449EA0: (
        "rf_geomod_execution_queue_clear",
        "Unlinks and destroys every pending GeoMod queue node; level reset and missing-world update paths call this owner.",
    ),
    0x00449EE0: (
        "rf_geomod_execution_queue_node_remove_destroy",
        "Unlinks one 132-byte pending operation, destroys its six optional smoke emitters, frees the node, and decrements the pending count.",
    ),
    0x00449E40: (
        "rf_geomod_execution_queue_global_init",
        "Initializes the GeoMod execution queue sentinel/count and registers process-exit cleanup.",
    ),
    0x00449F90: (
        "rf_geomod_execution_queue_level_init",
        "Resets the level GeoMod queue and resolves the normal/driller GeoMod smoke templates.",
    ),
    0x00449FF0: (
        "rf_geomod_execution_queue_update",
        "Advances one queued GeoMod operation through begin/step and retires completed queue nodes.",
    ),
    0x0044A0D0: (
        "rf_geomod_execution_queue_append",
        "Copies a runtime operation into the queue, evicting the oldest pending node when six already exist, then creates six optional smoke emitters.",
    ),
    0x0044A360: (
        "rf_geomod_execution_queue_count_get",
        "Returns the number of pending GeoMod operations; the currently executing operation has already been removed from this queue.",
    ),
    0x0044A410: (
        "rf_geomod_cutter_registry_init",
        "Registers Holey01, drill single/double, and Holey_APC embedded cutter solids in stable order.",
    ),
    0x0044A550: (
        "rf_geomod_cutter_resolve",
        "Resolves a validated cutter id to its embedded solid.",
    ),
    0x004780B0: (
        "rf_geomod_georegions_apply",
        "Applies maximum containing-region hardness, ice state, and up to two row-1 directional constraints; compatible saved operations can plane-shift the new cutter origin.",
    ),
    0x00478670: (
        "rf_geomod_georegion_contains_point",
        "Uses strict distance < radius for type-2 spheres and the inclusive local oriented-box helper for type 4.",
    ),
    0x0047A200: (
        "rf_pointer_array_remove_first",
        "Removes the first matching pointer from an RF dynamic pointer array; GeoMod uses it to maintain reciprocal vertex-to-face incidence.",
    ),
    0x0047E3C0: (
        "rf_geomod_georegions_load",
        "Loads RFL section 0x200 GeoRegions; modern packed flags hold shape bits 0-2, directional bit 0x20, ice bit 0x40, and hardness bits 16-23.",
    ),
    0x004839A0: (
        "rf_geomod_georegion_init",
        "Initializes the 80-byte runtime GeoRegion record before the RFL loader fills shape, hardness, flags, center, orientation, radius, or dimensions.",
    ),
    0x00483DB0: (
        "rf_geomod_debris_spawn",
        "Spawns zero-velocity, indefinite-lifetime type-3 debris with config flags 0x40000018; radius above 3 selects the large-debris bounce event.",
    ),
    0x00483EC0: (
        "rf_geomod_debris_work_measure",
        "Measures one extracted solid into a 44-byte work record: major-axis unit vector, maximum AABB extent, and maximum/minimum aspect ratio.",
    ),
    0x00483FE0: (
        "rf_geomod_debris_work_enqueue_fifo",
        "Appends a 44-byte record to the active debris tail. The apparent aspect-priority insertion block is unreachable in retail.",
    ),
    0x004846A0: (
        "rf_geomod_operation_runtime_level_init",
        "Resets operation state, links 32 fixed 44-byte debris work records into the free list, and clears saved-operation history for the level.",
    ),
    0x00484090: (
        "rf_geomod_debris_subdivide",
        "Drains extracted solids in FIFO order, applying at most ten thin-slab mode-1 Boolean splits across the complete call before spawning final debris.",
    ),
    0x00484780: (
        "rf_geomod_operation_begin",
        "Initializes material/UV state for a 100-byte operation; servers append history and broadcast packet 0x29.",
    ),
    0x00484920: (
        "rf_geomod_operation_step",
        "Advances terrain Boolean, extracts validated detached shells, optionally subdivides physical debris, and performs post-cut updates. Debris exhaustion cannot roll back committed terrain.",
    ),
    0x00484E60: (
        "rf_geomod_operation_admit",
        "Authoritative GeoMod gate: stores cutter id and containing-room id, rejects same cutter/room at squared distance <= 0.04, and caps saved admission records at 128.",
    ),
    0x004853B0: (
        "rf_geomod_save_history_replay",
        "Reconstructs fixed 32-byte saved operations and executes each synchronously.",
    ),
    0x00485A30: (
        "rf_material_system_init",
        "Registers material shutdown, initializes the bitmap-prefix registry, loads materials.tbl and foley.tbl, and builds material-pair hit sounds when the sound system is ready.",
    ),
    0x00485A70: (
        "rf_material_system_shutdown",
        "Destroys bitmap-prefix entries, all upper-triangle material-pair sound vectors, and custom sound-set entries, then resets their owning vectors.",
    ),
    0x00485B90: (
        "rf_material_tables_load",
        "Loads ten named material records and the 10x10 hit-sound count matrix from materials.tbl, then parses optional custom sound sets from foley.tbl.",
    ),
    0x004863C0: (
        "rf_material_hit_sounds_build",
        "Builds upper-triangle material-pair sound vectors from the 10x10 count matrix, loading both directional Name_hit_Name filename families into each canonical pair.",
    ),
    0x004867A0: (
        "rf_material_name_to_index",
        "Case-insensitively resolves a name through the executable's fixed ten-entry material-name table; unknown names return Default id 0.",
    ),
    0x004867F0: (
        "rf_bitmap_material_to_index",
        "Converts a raw bitmap or face-material identifier to a cached material id; -1 and unresolved names map to Default id 0.",
    ),
    0x00486850: (
        "rf_bitmap_prefix_to_material_index",
        "Extracts the substring before the first underscore, case-insensitively matches the materials.tbl bitmap-prefix registry in insertion order, and returns Default id 0 when absent or unmatched.",
    ),
    0x00486950: (
        "rf_material_restitution_get",
        "Returns record elasticity/restitution for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x00486980: (
        "rf_material_friction_get",
        "Returns record friction for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x004869B0: (
        "rf_material_density_get",
        "Returns record density for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x004869E0: (
        "rf_material_buoyancy_get",
        "Returns record buoyancy for ids 1 through 9 and falls back to Default record 0 for every other id; no direct retail callsite is present.",
    ),
    0x00486A10: (
        "rf_material_traction_get",
        "Returns record traction for ids 1 through 9 and falls back to Default record 0 for every other id.",
    ),
    0x00486A40: (
        "rf_material_debris_bitmap_get",
        "Returns the debris-bitmap handle and opaque loader auxiliary value for ids 1 through 9; invalid or Default id returns handle -1 and auxiliary 0.",
    ),
    0x00486A80: (
        "rf_geomod_debris_material_sound_select",
        "Canonicalizes the material pair and selects index floor(count * (1 - size_factor)), clamped to the pair vector; returns -1 when the vector is empty.",
    ),
    0x004B8670: (
        "rf_geomod_postcut_world_object_update",
        "Updates broad-phase bounds from detached components and removes or resets eligible world objects intersecting the committed cut.",
    ),
    0x004B4420: (
        "rf_physics_work_batch_append",
        "Appends one object pointer to a fixed-capacity 1024-entry physics work batch and returns -1 only when the batch is full.",
    ),
    0x004B73B0: (
        "rf_object_delete_dispatch",
        "Runs object-type-specific destruction; type 3 dispatches physical-debris unlink and owned-solid cleanup.",
    ),
    0x004B7710: (
        "rf_object_environment_interaction_apply",
        "Examines the object's containing room or volume and applies configured environmental impulses, damage, and interaction effects before physics batching.",
    ),
    0x004B7BA0: (
        "rf_object_liquid_state_update",
        "Sets object flag 0x80000 only while the object's current position lies inside its containing liquid room; otherwise clears that flag.",
    ),
    0x004B7E00: (
        "rf_object_create",
        "Allocates a runtime object by type, copies common transform/material fields, initializes embedded physics state from the 152-byte setup, and links room ownership.",
    ),
    0x004B82E0: (
        "rf_object_allocate_by_type",
        "Allocates one runtime object from the type-specific heap or pool; type 3 uses the physical-debris pool only while its in-use count is below 50.",
    ),
    0x004B8C20: (
        "rf_physics_work_batch_execute",
        "Integrates the physics work batch, gathers world and pair contacts, solves responses, and repeats residual-time bodies for an initial pass plus at most ten retries.",
    ),
    0x004B8FB0: (
        "rf_object_physics_frame_update",
        "Runs type-specific movement, resets per-frame physics state, batches eligible objects, executes rigid-body physics, then updates per-type effects and attachment state.",
    ),
    0x004B9420: (
        "rf_object_move_one_type_dispatch",
        "Dispatches pre-physics movement by object type; type 3 runs debris lifetime/health handling followed by environmental interaction.",
    ),
    0x004B9590: (
        "rf_object_type_lists_update",
        "Updates per-type object lists after physics, including physical-debris bounce/contact effects and inactive-state handling.",
    ),
    0x004B9880: (
        "rf_object_physics_should_simulate",
        "Returns whether an enabled object should enter the current physics work batch after ownership, attachment, room, distance, and special-state gates.",
    ),
    0x004BC5B0: (
        "rf_object_contact_response_dispatch",
        "Dispatches collision-contact response by runtime object type; type 3 calls the physical-debris response callback.",
    ),
    0x004BCFD0: (
        "rf_object_mark_for_deferred_delete",
        "Sets the generic object pending-delete flag; actual type-specific destruction occurs in the object delete dispatcher.",
    ),
    0x004BDE40: (
        "rf_physical_debris_pool_allocate",
        "Allocates a 0x2B4-byte type-3 object from the fixed free list or optional heap spill and updates pool usage/high-water counters.",
    ),
    0x004BFDF0: (
        "rf_physics_pair_contacts_solve",
        "Walks generated object-pair contacts, removes invalid entries, and selects character, attached, type-3 solid, or generic rigid-body response.",
    ),
    0x004D2F10: (
        "rf_physical_debris_pair_contact_detect",
        "Sweeps one body's collision samples against a type-3 object's backing solid and writes reciprocal earliest-contact records when appropriate.",
    ),
    0x004D36F0: (
        "rf_physics_world_contacts_sweep",
        "Continuously sweeps body samples against dynamic solids and world faces, retaining up to 16 earliest-time contact candidates and publishing the aggregate contact.",
    ),
    0x004D52B0: (
        "rf_physics_body_commit_full_step",
        "Commits predicted position and orientation when the complete residual timestep is collision-free, then rebuilds bounds.",
    ),
    0x004D5390: (
        "rf_physics_body_resolve_world_contact",
        "Applies normal restitution and tangential friction impulses; ordinary impacts decay restitution by 0.8 and deactivate sufficiently settled bodies.",
    ),
    0x004D7580: (
        "rf_physics_state_initialize_from_setup",
        "Derives missing rigid-body mass, inertia, and collision radius from the 152-byte setup before copying it into embedded runtime physics state.",
    ),
    0x004D7A00: (
        "rf_physics_state_copy_setup",
        "Copies material coefficients, mass/inertia, transforms, motion, collision samples, and flags from object setup into runtime physics state.",
    ),
    0x004D7C90: (
        "rf_physics_state_frame_reset",
        "Loads the runtime frame delta, resets collision fraction/contact state, rolls current-contact bit 0x10000000 into previous-contact bit 0x08000000, and clears transient flags.",
    ),
    0x004D8640: (
        "rf_physics_body_integrate",
        "Predicts linear and angular motion for the residual timestep, applies enabled gravity and liquid-only velocity-dependent drag, caps angular speed at 15, and builds swept bounds.",
    ),
    0x004D9170: (
        "rf_physics_body_finalize_step",
        "Commits either the full predicted step or only the earliest collision-time fraction, dispatches contact response, and subtracts consumed residual time.",
    ),
    0x004C4700: (
        "rf_geomod_impact_fragment_spawn",
        "Creates randomized GeoMod impact fragments after resolving a nearby containing room and generated material.",
    ),
    0x004C4AA0: (
        "rf_geomod_impact_chunk_allocate",
        "Allocates from the bounded 80-entry GeoMod impact-chunk pool, recycling the oldest active entry when full.",
    ),
    0x004C4B40: (
        "rf_geomod_impact_chunk_motion_init",
        "Initializes a GeoMod impact chunk's randomized launch direction and size-dependent motion.",
    ),
    0x004C4C30: (
        "rf_geomod_impact_chunk_mesh_build",
        "Builds the randomized eight-vertex, twelve-triangle textured impact-chunk mesh and one-to-four-second age window.",
    ),
    0x004C5670: (
        "rf_geomod_postcut_fragment_update",
        "Updates existing impact fragments against the committed cut radius.",
    ),
    0x004C5C50: (
        "rf_glass_shard_system_init",
        "Initializes the 384-entry glass-shard pool, 64 room buckets, sounds, and big-glass material.",
    ),
    0x004C5EE0: (
        "rf_glass_shard_system_update",
        "Advances active glass shards, collision damage, lifetime timers, and aggregate glass-drop audio.",
    ),
    0x004C6ED0: (
        "rf_glass_shard_room_bucket_link",
        "Links a glass shard into the bucket keyed by its containing room/solid identity.",
    ),
    0x004C7790: (
        "rf_geomod_postcut_glass_shard_invalidate",
        "Removes pooled glass shards whose centers lie inside the committed GeoMod cutter radius.",
    ),
    0x004C7850: (
        "rf_glass_shard_room_bucket_unlink",
        "Unlinks a glass shard from its keyed room bucket.",
    ),
    0x004C7920: (
        "rf_glass_shard_pool_release",
        "Returns a glass-shard entry to the bounded free pool and decrements the active count.",
    ),
    0x004C85A0: (
        "rf_glass_shard_pool_allocate",
        "Allocates one of 384 glass-shard entries, recycling an existing bucket entry when the pool is full.",
    ),
    0x004F6210: (
        "rf_geomod_saved_position_encode_u16",
        "Quantizes a world point relative to level bounds into three unsigned 16-bit coordinates for the 32-byte saved GeoMod record.",
    ),
    0x004F6360: (
        "rf_geomod_saved_position_decode_u16",
        "Dequantizes three unsigned 16-bit saved coordinates back into a world point using current level bounds.",
    ),
    0x00479A30: (
        "rf_liquid_room_level_update",
        "Interpolates authored room liquid depth and rebuilds its generated surface each frame until complete.",
    ),
    0x00479B30: (
        "rf_liquid_room_depth_query",
        "Returns authored liquid depth and usable room height for a room id.",
    ),
    0x00479CD0: (
        "rf_liquid_room_level_transition_start",
        "Creates or replaces a timed room-liquid depth transition record.",
    ),
    0x00479F20: (
        "rf_level_has_liquid_room",
        "Returns whether any loaded room has its authored liquid-surface flag enabled.",
    ),
    0x0049BDD0: (
        "rf_geomod_live_packet_29_broadcast",
        "Broadcasts packet 0x29: three-byte header plus all 100 runtime-operation bytes (103 total).",
    ),
    0x0049C440: (
        "rf_geomod_live_packet_29_receive",
        "Reconstructs a full 100-byte live operation, creates impact presentation, and appends it to the execution queue.",
    ),
    0x0049C7E0: (
        "rf_geomod_sync_packet_17_receive",
        "Reconstructs a 96-byte history snapshot into a zeroed 100-byte operation, forces flags to 1, and executes synchronously.",
    ),
    0x004AF3F0: (
        "rf_geomod_sync_packet_17_send_history",
        "Sends server GeoMod history as packet 17: three-byte header plus 96 bytes, omitting runtime flags +0x38.",
    ),
    0x00508990: (
        "rf_weapon_definition_parse",
        "Parses one weapon definition; retail consumes but discards the Impact Decal name and two float values.",
    ),
    0x0051ADD0: (
        "rf_geomod_component_extract",
        "Copies one labeled component into a new solid, preserves face/material data, selects room ownership, and removes or boundary-duplicates its source faces.",
    ),
    0x00517470: (
        "rf_liquid_room_surface_rebuild",
        "Rebuilds an authored room's horizontal liquid quad, material/animation, UV dimensions/rotation, and world-face splits.",
    ),
    0x00517AF0: (
        "rf_liquid_room_contains_point",
        "Tests whether a point lies at or below an enabled room's base plus authored liquid depth.",
    ),
    0x00515E70: (
        "rf_geomod_room_face_attach",
        "Moves a face to the supplied authored room, links it through Face+0x5C, and expands the room bounds from the face bounds.",
    ),
    0x00515F80: (
        "rf_room_face_spatial_tree_rebuild",
        "Destroys an authored room's old spatial root at Room+0x3C, allocates a replacement, and rebuilds it from the Room+0x28 face list.",
    ),
    0x00517E40: (
        "rf_geomod_room_face_list_append",
        "Appends a face to an authored room's counted intrusive list through Face+0x5C.",
    ),
    0x00517EC0: (
        "rf_geomod_room_face_detach",
        "Removes a face from its authored room's counted intrusive list through Face+0x5C.",
    ),
    0x00517F90: (
        "rf_pointer_array_append_unique",
        "Returns an existing pointer index or appends the pointer once; GeoMod uses this for each vertex's reciprocal incident-face array.",
    ),
    0x00517FD0: (
        "rf_solid_face_list_remove",
        "Removes a face from a solid's counted intrusive list through Face+0x54 and clears the removed face's next link.",
    ),
    0x005198B0: (
        "rf_solid_bounding_sphere_rebuild",
        "Builds the solid +0x60 bounding radius with an extreme-axis seed pair followed by vertex-order sphere expansion; center is stored at +0x64.",
    ),
    0x00519E60: (
        "rf_solid_finalize_bounds",
        "Rebuilds the solid AABB, applies the 0.0001 geometry tolerance, then rebuilds its vertex-order bounding sphere.",
    ),
    0x00519FF0: (
        "rf_solid_face_allocate_link",
        "Allocates a 96-byte face from copied metadata and appends it to the solid's intrusive face list.",
    ),
    0x0051A020: (
        "rf_solid_face_adopt_link",
        "Registers every ordered-corner vertex in the destination solid's unique vertex array, then appends the existing face to that solid.",
    ),
    0x0051A090: (
        "rf_solid_face_remove_destroy",
        "Removes one face and its corner vertices from solid/spatial indices, unlinks Face+0x54, and destroys the complete ordered loop.",
    ),
    0x0051A280: (
        "rf_solid_vertex_copy_append",
        "Allocates a 44-byte vertex copy and appends it to the solid's vertex array.",
    ),
    0x0051A7C0: (
        "rf_geomod_face_edge_split_insert_vertex",
        "Inserts one shared split vertex between matching edge endpoints in an ordered face loop and interpolates all four per-corner attributes.",
    ),
    0x0051AAA0: (
        "rf_geomod_split_vertex_propagate_to_incident_faces",
        "Collects endpoint incident faces and inserts the shared split vertex into every eligible face containing the split edge.",
    ),
    0x005251A0: (
        "rf_geomod_face_spatial_links_replace_after_split",
        "Removes the original face from its spatial leaves, inserts each replacement fragment, and releases empty leaves after a Boolean split.",
    ),
    0x00525460: (
        "rf_geomod_face_spatial_links_remove",
        "Removes every spatial-leaf backlink rooted at Face+0x4C, releases empty leaves, and clears the face's spatial-link state.",
    ),
    0x00517CC0: (
        "rf_geomod_terrain_component_face_eligible",
        "Accepts terrain connectivity faces only when metadata bits 0x8 and 0x4 are clear and the signed field at Face+0x34 is nonpositive.",
    ),
    0x0051B250: (
        "rf_geomod_component_bounds_build",
        "Unions face AABBs for one component label, or all labels for -1, then expands both bounds by epsilon 0.0001.",
    ),
    0x0051B320: (
        "rf_geomod_terrain_components_classify",
        "Flood-fills eligible world faces through reciprocal vertex incidence, preserves the largest component as terrain, and retains only smaller shells that pass closed-orientation validation.",
    ),
    0x0051B780: (
        "rf_geomod_debris_split_components_classify",
        "Flood-fills every face after a debris slab split. Unlike terrain classification, it has no eligibility filter, largest-component preservation, or shell validator.",
    ),
    0x0051C040: (
        "rf_geomod_component_recenter",
        "Recenters an extracted solid and rebuilds bounds, projections, and bounding radius.",
    ),
    0x00526320: (
        "rf_dynamic_solid_collision_register",
        "Registers a moving solid with position and orientation pointers for dynamic collision sweeps.",
    ),
    0x005263D0: (
        "rf_dynamic_solid_collision_unregister",
        "Removes a moving solid from the dynamic collision registry.",
    ),
    0x0051EAF0: (
        "rf_pointer_array_find_index",
        "Returns the first index of a matching pointer in an RF dynamic pointer array, or -1 when absent.",
    ),
    0x0051EA20: (
        "rf_geomod_spatial_node_face_list_append",
        "Appends a face to a spatial AABB node's counted intrusive list through Face+0x58.",
    ),
    0x0051EB60: (
        "rf_solid_face_list_append",
        "Appends a face to a solid's counted intrusive list through Face+0x54.",
    ),
    0x0052ADC0: (
        "rf_geomod_boolean_advance",
        "Dispatches stages 0 through 7, notifies dependent objects, then marks the Boolean inactive at -1 so the next operation can initialize stage 0.",
    ),
    0x0052ADA0: (
        "rf_geomod_boolean_is_active",
        "Returns whether the Boolean stage is nonnegative; completed and never-started operations use -1.",
    ),
    0x0052AFC0: (
        "rf_geomod_boolean_stage_0_merge",
        "Starts a fresh Boolean by resetting candidate sentinels/count and every face's operand/class scratch, then transforms/copies the cutter and builds its spatial tree.",
    ),
    0x0052B620: (
        "rf_geomod_boolean_stage_1_candidates",
        "Builds the complete current-operation world/cutter candidate-pair list after resetting its live count.",
    ),
    0x0052B900: (
        "rf_geomod_face_bounds_overlap",
        "Tests inclusive overlap of the two face AABBs before creating or refreshing a Boolean candidate pair.",
    ),
    0x0052B9A0: (
        "rf_geomod_candidate_pair_append",
        "Appends one world/cutter face pair to the Boolean candidate list and increments its live pair count.",
    ),
    0x0052BE50: (
        "rf_geomod_boolean_stage_2_split",
        "Removes and frees candidate nodes from the tail while splitting; split refresh may append replacements, so the loop drains the complete evolving list back to its sentinel.",
    ),
    0x0052BEE0: (
        "rf_geomod_split_candidate_pair",
        "Intersects one candidate face pair, uses RF epsilon 0.0001 and at most 128 intersection records, creates shared vertices, splits either face when required, and refreshes all pairs that referenced a replaced face.",
    ),
    0x0052CC00: (
        "rf_geomod_intersection_record_index_find",
        "Finds the first sorted intersection record whose vertex matches the supplied vertex pointer.",
    ),
    0x0052CC40: (
        "rf_geomod_split_vertex_propagate_to_adjacent_faces",
        "Propagates a newly created edge-split vertex to eligible adjacent faces while excluding the selected Boolean operand.",
    ),
    0x0052CD70: (
        "rf_geomod_candidate_pair_remove",
        "Unlinks and frees one Boolean candidate-pair node and decrements the live pair count.",
    ),
    0x0052CDD0: (
        "rf_geomod_candidate_pairs_refresh_after_face_split",
        "Replaces every candidate pair referencing a split face with all AABB-overlapping replacement fragments, preserving unrelated pairs and deleting pairs with no surviving overlap.",
    ),
    0x0052CF80: ("rf_geomod_boolean_stage_3_classify", "Classifies split face fragments."),
    0x0052CFB0: (
        "rf_geomod_fragments_classify_spatial",
        "Classifies and flood-propagates fragments, grafts the temporary cutter spatial tree into the persistent world tree, then clears the temporary root.",
    ),
    0x0052D170: (
        "rf_geomod_fragments_classify_linear",
        "Classifies unclassified fragments without the spatial fast path, resolving coplanar adjacency first and propagating final classes across connected faces.",
    ),
    0x0052D3D0: ("rf_geomod_boolean_stage_4_transfer", "Transfers classified fragments and output data."),
    0x0052D560: (
        "rf_geomod_boolean_stage_5_policy_rooms",
        "Applies Boolean policy, removes deleted faces from collision ownership, repairs room ownership, publishes new faces into Room+0x3C, and rebuilds an affected liquid surface.",
    ),
    0x0052E750: ("rf_geomod_boolean_stage_6_cleanup", "Removes unused vertices after topology mutation."),
    0x0052E7E0: (
        "rf_geomod_boolean_stage_7_finish",
        "When enabled, generates missing lightmaps for room-owned retained faces, then completes the Boolean.",
    ),
    0x0052EE20: (
        "rf_geomod_face_boolean_class_get",
        "Returns the Boolean fragment class stored in face flag bits 28 through 30.",
    ),
    0x0052EE40: (
        "rf_geomod_face_operand_get",
        "Returns source operand identity from face flag bit 23: world operand 0 or cutter operand 1.",
    ),
    0x0052EE70: (
        "rf_geomod_face_boolean_class_set",
        "Replaces face flag bits 28 through 30 with the supplied Boolean fragment class.",
    ),
    0x0052E860: (
        "rf_geomod_boolean_init",
        "Runs legacy 325/1500/1500/50 reserve comparisons through wrappers that all return 0x40000000 in retail, then records live used-count telemetry and initializes stage 0; this is not a cumulative hole cap.",
    ),
    0x0052E970: (
        "rf_geomod_boolean_run_synchronous",
        "Initializes one Boolean and advances it synchronously until inactive; retail does not inspect the initializer return value.",
    ),
    0x0052EF90: (
        "rf_collision_spatial_tree_sweep_faces",
        "Traverses one face AABB tree with a 1024-node local stack, tests overlapping node face lists, and stops early only when the query requests the first hit.",
    ),
    0x0052F1B0: (
        "rf_collision_sweep_face_test",
        "Applies query/face flag filters, intersects a ray or swept sphere against one polygon, and replaces the result only with a nearer accepted hit.",
    ),
    0x0052F8D0: (
        "rf_world_collision_sweep",
        "Queries cached faces or each overlapping room's Room+0x3C spatial root, then related room objects; liquid faces are scanned separately only for query flag 0x1000.",
    ),
    0x005300D0: (
        "rf_collision_face_cache_build",
        "Resets the scoped face cache, collects AABB-overlapping faces from room spatial roots, and switches to uncached traversal if the cache reaches 1024 entries.",
    ),
    0x005302B0: (
        "rf_collision_face_cache_append_if_overlap",
        "Appends one overlapping face to the 1024-entry scoped collision cache; filling the cache sets the bypass flag instead of truncating later collision queries.",
    ),
    0x00530320: (
        "rf_collision_face_cache_collect_tree",
        "Traverses one spatial tree, collecting overlapping faces and pruning child nodes by AABB overlap until complete or cache bypass is requested.",
    ),
    0x005304F0: (
        "rf_collision_face_cache_clear",
        "Clears the scoped collision face count and bypass flag; every cache-building owner has a matching clear call.",
    ),
    0x0052E9D0: (
        "rf_geomod_boolean_mode6_apply_immediate",
        "Runs mode-6 merge, candidate, split, custom classification, face-policy transfer, and unused-vertex cleanup synchronously with the spatial classifier disabled.",
    ),
    0x0052EC40: (
        "rf_geomod_boolean_mode6_face_policy_apply",
        "Applies mode-6 face actions, attaches retained unowned faces to the selected room, rebases cutter UVs, emits reversed copies, and replaces the workspace face list.",
    ),
    0x0052EF60: (
        "rf_geomod_boolean_workspace_face_prepend",
        "Prepends a face to the temporary Boolean workspace list through Face+0x54.",
    ),
    0x005324F0: (
        "rf_geomod_component_shell_validate",
        "For each candidate seed face, casts from centroid plus normal times the component L1 extent back along negative normal; an unambiguous class-1 nearest hit accepts the shell.",
    ),
    0x005307A0: (
        "rf_geomod_face_area",
        "Computes polygon area from its ordered boundary loop and face normal.",
    ),
    0x00530550: (
        "rf_geomod_face_allocate",
        "Allocates a 96-byte face, copies six metadata dwords into Face+0x28..0x3C, and clears ownership and ordered-loop pointers.",
    ),
    0x00530610: (
        "rf_geomod_face_pool_used_count",
        "Returns the current used count for the 96-byte face pool.",
    ),
    0x00530620: (
        "rf_geomod_face_pool_capacity_guard",
        "Returns the retail constant 0x40000000 through the shared capacity-guard helper; it does not count free 96-byte faces.",
    ),
    0x00530630: (
        "rf_geomod_corner_pool_used_count",
        "Returns the current used count for the 28-byte ordered-corner pool.",
    ),
    0x00530640: (
        "rf_geomod_corner_pool_capacity_guard",
        "Returns the retail constant 0x40000000 through the shared capacity-guard helper; it does not count free 28-byte corners.",
    ),
    0x00530650: (
        "rf_geomod_face_destroy",
        "Removes one face from spatial, room, and solid ownership, releases its ordered corner records, and returns the face to its managed free-list pool.",
    ),
    0x00530710: (
        "rf_geomod_corner_allocate",
        "Allocates one 28-byte ordered face-corner record.",
    ),
    0x00530720: (
        "rf_geomod_corner_release",
        "Returns one 28-byte ordered face-corner record to its free list.",
    ),
    0x00530740: (
        "rf_geomod_point_classify_against_face_plane",
        "Classifies signed plane distance with epsilon 0.0001: positive 1, coplanar 2, or negative 3.",
    ),
    0x005308E0: (
        "rf_geomod_face_finalize_geometry",
        "Validates at least three circular corners and nonzero signed area, then computes the face plane and epsilon-expanded bounds.",
    ),
    0x00530E20: (
        "rf_geomod_face_corner_append",
        "Appends a vertex and four surface attributes to a face's circular doubly linked corner loop and adds reciprocal vertex incidence.",
    ),
    0x00530EE0: (
        "rf_geomod_face_corner_move",
        "Moves an existing corner between circular face loops while updating reciprocal vertex-to-face incidence.",
    ),
    0x00530FF0: (
        "rf_geomod_face_copy_to_output",
        "Copies face metadata and ordered boundary vertices into an output solid, reusing each source vertex mapping and rejecting invalid fragments with fewer than three surviving vertices.",
    ),
    0x00531470: (
        "rf_geomod_face_centroid",
        "Returns the arithmetic mean of the ordered face-corner positions.",
    ),
    0x005317F0: (
        "rf_geomod_face_hit_near_boundary",
        "Returns true when a projected hit lies within squared distance 1e-8 of any face boundary edge, making the ray seed ambiguous.",
    ),
    0x00531890: (
        "rf_geomod_point_to_face_edge_distance_squared",
        "Computes squared distance from a point to a face edge's supporting line, with a degenerate-edge endpoint fallback.",
    ),
    0x00531500: (
        "rf_geomod_coplanar_fragment_classify_from_adjacency",
        "Resolves a coplanar fragment from shared opposite-operand adjacency and writes same- or opposite-orientation class 3/4, or plane-front/back class 1/2.",
    ),
    0x00531940: (
        "rf_geomod_fragment_classify_linear_ray",
        "Classifies a fragment against the opposite operand with deterministic ray retries, reducing the direction threshold from 0.9753 by 0.13579 for at most 15 retries.",
    ),
    0x00531E20: (
        "rf_geomod_fragment_classify_spatial_ray",
        "Classifies a fragment through the opposite operand spatial tree using the same deterministic ray-retry schedule as the linear classifier.",
    ),
    0x00532FC0: (
        "rf_geomod_fragment_class_flood_fill",
        "Flood-fills resolved plane-front or plane-back class across connected, unclassified faces belonging to the same Boolean operand.",
    ),
    0x005337E0: (
        "rf_geomod_face_contains_projected_point",
        "Projects a point onto the face's dominant-axis 2D plane and applies odd-even polygon parity to the ordered boundary loop.",
    ),
    0x00534120: (
        "rf_geomod_face_split_between_intersection_vertices",
        "Splits one ordered face loop between two intersection vertices, interpolates per-corner attributes, validates both fragments, and preserves room/spatial ownership.",
    ),
    0x005346B0: (
        "rf_geomod_face_reverse_winding",
        "Reverses a face's circular corner order in place and rebuilds its derived plane geometry.",
    ),
    0x00534840: (
        "rf_geomod_face_clone_reversed",
        "Clones a face and its per-corner attributes, validates the copy, then reverses its winding for Boolean policy output.",
    ),
    0x005357B0: (
        "rf_geomod_face_primary_uv_rebase",
        "Rebases the first per-corner UV pair from its face-average domain before generated cutter faces are copied or reversed.",
    ),
    0x00535B10: (
        "rf_geomod_face_spatial_link_state_clear",
        "Clears Face+0x4C and spatial-link flag bits 20-21 after all leaf backlinks are removed or replaced.",
    ),
    0x00535B40: (
        "rf_geomod_face_ray_query_begin",
        "Initializes a finite face-ray query with start, direction, end, owner, nearest-hit state, and classification flags.",
    ),
    0x00535BF0: (
        "rf_geomod_face_ray_query_accumulate",
        "Prunes by segment bounds, intersects a finite polygon, updates the nearest orientation class, and requests a new seed when a positive hit is near an edge.",
    ),
    0x00535F50: (
        "rf_geomod_face_query_segment_bounds_overlap",
        "Tests the current finite query segment against one face's epsilon-expanded AABB.",
    ),
    0x00535F90: (
        "rf_geomod_face_ray_query_class_get",
        "Returns nearest-hit class 1 or 2, coplanar class 3 or 4, and class 2 when no face was hit.",
    ),
    0x00536000: (
        "rf_geomod_face_ray_query_init",
        "Constructs the reusable 60-byte face-ray query context and its hit-position vector.",
    ),
    0x00536080: (
        "rf_geomod_face_plane_reverse",
        "Negates the face normal and plane scalar after ordered-loop winding reversal.",
    ),
    0x00539280: (
        "rf_geomod_face_lightmap_generate",
        "Allocates and rasterizes missing per-face lightmap data, fills its RGB texels with RF's bounded random baseline, and publishes the lightmap index at Face+0x36.",
    ),
    0x0053AD10: (
        "rf_geomod_embedded_cutter_create",
        "Constructs exact embedded cutter vertices/triangles for the four registered GeoMod cutter names.",
    ),
    0x00547F20: (
        "rf_solid_gridded_box_create",
        "Creates a closed box solid with optional subdivisions on each axis, finalizes bounds, and assigns generated planar UVs and room ownership.",
    ),
    0x005360C0: (
        "rf_geomod_spatial_node_face_list_remove",
        "Removes a face from a spatial AABB node's counted intrusive list through Face+0x58.",
    ),
    0x00536140: (
        "rf_geomod_face_pool_allocate_raw",
        "Pops one of 30,000 embedded 96-byte face records; only an empty free list with heap spill enabled allocates dynamically, otherwise it returns null.",
    ),
    0x00536230: (
        "rf_geomod_face_pool_release_raw",
        "Returns one 96-byte face record to the process-lifetime free list and updates free and used counters.",
    ),
    0x005362C0: (
        "rf_geomod_corner_pool_allocate_raw",
        "Pops one of 150,000 embedded 28-byte corner records; only an empty free list with heap spill enabled allocates dynamically, otherwise it returns null.",
    ),
    0x005363B0: (
        "rf_geomod_corner_pool_release_raw",
        "Returns one 28-byte ordered-corner record to the process-lifetime free list and updates free and used counters.",
    ),
    0x00536440: (
        "rf_geomod_face_pool_construct",
        "Constructs the g_face pool as a 30,000-record embedded free list and clears dynamic, used, and high-water counters.",
    ),
    0x00536520: (
        "rf_geomod_corner_pool_construct",
        "Constructs the g_face_vertex pool as a 150,000-record embedded free list and clears dynamic, used, and high-water counters.",
    ),
    0x00536600: (
        "rf_geomod_face_pool_destroy",
        "Drains the face free list at process exit and deletes only spill records beyond the 30,000 embedded records.",
    ),
    0x005366A0: (
        "rf_geomod_corner_pool_destroy",
        "Drains the corner free list at process exit and deletes only spill records beyond the 150,000 embedded records.",
    ),
    0x005564A0: (
        "rf_geomod_generated_uv_project",
        "Projects generated surface UVs using the configured dominant-axis planar mode.",
    ),
    0x00567F80: (
        "rf_sound_resource_load",
        "Loads a sound resource through the five-argument backend with the final backend option fixed to zero.",
    ),
    0x005692E0: (
        "rf_sound_system_ready_get",
        "Returns the sound-system ready byte used to gate material hit-sound resource construction.",
    ),
    0x00555B80: (
        "rf_solid_reverse_all_faces",
        "Reverses every face winding in a solid and rebuilds each face's derived plane geometry.",
    ),
    0x00556E40: (
        "rf_geomod_spatial_node_pool_used_count",
        "Returns the current used count for the 40-byte spatial AABB-node pool.",
    ),
    0x00556E50: (
        "rf_geomod_spatial_node_pool_capacity_guard",
        "Returns the retail constant 0x40000000 through the shared capacity-guard helper; it does not count free 40-byte spatial nodes.",
    ),
    0x00556E80: (
        "rf_geomod_spatial_node_allocate",
        "Allocates a 40-byte spatial AABB node, clears its child pointers, and initializes its face list.",
    ),
    0x00556EC0: (
        "rf_geomod_spatial_tree_destroy_recursive",
        "Recursively destroys both spatial AABB-node children and returns every node to the managed pool.",
    ),
    0x00556FB0: (
        "rf_geomod_spatial_node_finalize_bounds",
        "Computes one spatial node's AABB from every face in its intrusive face list.",
    ),
    0x00557050: (
        "rf_geomod_spatial_tree_build_recursive",
        "Recursively partitions a spatial node's faces at the longest AABB axis and moves faces into child-node lists when they fit one side.",
    ),
    0x00557450: (
        "rf_spatial_tree_build_from_face_list",
        "Clears one root face list, attaches every supplied face with reciprocal Face+0x48 ownership, finalizes root bounds, and recursively partitions the tree.",
    ),
    0x00557750: (
        "rf_spatial_tree_merge",
        "Grafts one spatial tree into another, reparents face ownership, and may allocate a replacement parent. GeoMod uses it for both cutter/world and new/existing room-tree publication.",
    ),
    0x005578E0: (
        "rf_room_spatial_tree_insert_unowned_faces",
        "Builds a subtree from non-liquid room faces lacking Face+0x48 spatial ownership, then grafts it into the existing Room+0x3C collision root.",
    ),
    0x00557970: (
        "rf_geomod_spatial_node_pool_allocate_raw",
        "Pops one of 5,000 embedded 40-byte AABB nodes; only an empty free list with heap spill enabled allocates dynamically, otherwise it returns null.",
    ),
    0x00557A60: (
        "rf_geomod_spatial_node_pool_release_raw",
        "Returns one 40-byte AABB node to the process-lifetime free list and updates free and used counters.",
    ),
    0x00557AF0: (
        "rf_geomod_spatial_node_pool_construct",
        "Constructs the g_bbox pool as a 5,000-record embedded free list and clears dynamic, used, and high-water counters.",
    ),
    0x00557BD0: (
        "rf_geomod_spatial_node_pool_destroy",
        "Drains the AABB-node free list at process exit and deletes only spill records beyond the 5,000 embedded nodes.",
    ),
    0x00557F50: (
        "rf_geomod_vertex_pool_used_count",
        "Returns the current used count for the 44-byte vertex pool.",
    ),
    0x00557F60: (
        "rf_geomod_vertex_pool_capacity_guard",
        "Returns the retail constant 0x40000000 through the shared capacity-guard helper; it does not count free 44-byte vertices.",
    ),
    0x00557F70: (
        "rf_geomod_vertex_copy_allocate",
        "Allocates a 44-byte vertex, copies its position, clears transient mapping, and initializes its incident-face array.",
    ),
    0x00557FE0: (
        "rf_geomod_pool_capacity_guard_constant",
        "Returns 0x40000000 unconditionally. All four Boolean reserve wrappers call this function, so their retail threshold branches cannot impose a hole limit.",
    ),
    0x00557FF0: (
        "rf_geomod_vertex_pool_allocate_raw",
        "Pops one of 50,000 embedded 44-byte vertices; only an empty free list with heap spill enabled allocates dynamically, otherwise it returns null.",
    ),
    0x005580E0: (
        "rf_geomod_vertex_pool_release_raw",
        "Returns one 44-byte shared vertex to the process-lifetime free list and updates free and used counters.",
    ),
    0x00558170: (
        "rf_geomod_vertex_pool_construct",
        "Constructs the g_vertex pool as a 50,000-record embedded free list and clears dynamic, used, and high-water counters.",
    ),
    0x00558250: (
        "rf_geomod_vertex_pool_destroy",
        "Drains the vertex free list at process exit and deletes only spill records beyond the 50,000 embedded vertices.",
    ),
    0x00558BA0: (
        "rf_face_projection_axes_select",
        "Selects the dominant face-normal axis and signed 2D coordinate axes used by projected polygon tests and material mapping.",
    ),
    0x00559540: (
        "rf_vector_rotate_by_matrix3",
        "Replaces a row vector with its product against a row-major 3x3 orientation matrix.",
    ),
    0x00559730: (
        "rf_random_unit_vector_in_local_cone",
        "Samples uniform azimuth and local z in [minimum_dot, 1], then returns the corresponding unit vector around local positive Z.",
    ),
    0x005597C0: (
        "rf_random_unit_vector_in_cone",
        "Builds a basis whose positive Z follows the supplied direction, samples a local cone by minimum dot, and rotates the sample into world space.",
    ),
    0x0055A710: (
        "rf_matrix3_construct",
        "Runs the no-op default constructor for each of the three vector rows in a 3x3 matrix object.",
    ),
    0x0062D8F0: (
        "rf_geomod_face_pool_static_init",
        "Initializes g_face during CRT startup and registers its process-exit destructor.",
    ),
    0x0062D920: (
        "rf_geomod_corner_pool_static_init",
        "Initializes g_face_vertex during CRT startup and registers its process-exit destructor.",
    ),
    0x0062DAA0: (
        "rf_geomod_spatial_node_pool_static_init",
        "Initializes g_bbox during CRT startup and registers its process-exit destructor.",
    ),
    0x0062DAD0: (
        "rf_geomod_vertex_pool_static_init",
        "Initializes g_vertex during CRT startup and registers its process-exit destructor.",
    ),
    0x0062F570: (
        "rf_geomod_face_pool_static_destroy",
        "Runs the g_face pool destructor from the CRT atexit chain.",
    ),
    0x0062F580: (
        "rf_geomod_corner_pool_static_destroy",
        "Runs the g_face_vertex pool destructor from the CRT atexit chain.",
    ),
    0x0062F5A0: (
        "rf_geomod_spatial_node_pool_static_destroy",
        "Runs the g_bbox pool destructor from the CRT atexit chain.",
    ),
    0x0062F5B0: (
        "rf_geomod_vertex_pool_static_destroy",
        "Runs the g_vertex pool destructor from the CRT atexit chain.",
    ),
    0x0056ACB0: (
        "rf_aabb_overlap_inclusive",
        "Returns whether two axis-aligned bounds overlap inclusively on all three axes; collision and GeoMod room/object publication share this helper.",
    ),
    0x0056C450: (
        "rf_segment_intersects_aabb",
        "Tests a finite segment against an AABB and writes a representative intersection point for broad-phase pruning.",
    ),
    0x005B11F0: (
        "rf_segment_bounds_build",
        "Builds component-wise minimum and maximum bounds from a segment's two endpoints.",
    ),
    0x00559150: (
        "rf_matrix3_rotate_vector",
        "Transforms a vector by the row-major orientation matrix columns when placing embedded cutter vertices.",
    ),
    0x00559300: (
        "rf_vector_normalize",
        "Normalizes a three-float vector in place, using unit X as the zero-length fallback.",
    ),
    0x005593B0: (
        "rf_vector_normalize_get_length",
        "Normalizes a vector in place and returns its original Euclidean length; directional cutter deformation retains that length as its allowance.",
    ),
    0x005594A0: (
        "rf_matrix3_inverse_rotate_vector",
        "Replaces a vector with its dot products against the three row-major matrix rows; oriented-box containment uses this as world-to-local rotation.",
    ),
    0x00559890: (
        "rf_vector_distance",
        "Returns Euclidean distance between two three-float points; sphere GeoRegion containment compares it strictly below radius.",
    ),
    0x005598C0: (
        "rf_vector_distance_squared",
        "Subtracts two three-float points and returns their squared distance; GeoMod admission compares this result to 0.04.",
    ),
    0x00559B70: (
        "rf_point_project_to_plane",
        "Projects a point onto a plane represented by a point and normalized normal; used by directional GeoRegion cutter deformation and saved-operation origin correction.",
    ),
    0x005596A0: (
        "rf_random_unit_vector",
        "Samples a unit vector with uniform z in [-1,1] and azimuth in [0,2*pi), used by default GeoMod cutter orientation.",
    ),
    0x005677D0: (
        "rf_random_float_range",
        "Maps RF's unit random sample linearly into the inclusive floating-point interval supplied by the caller.",
    ),
    0x0055BC00: (
        "rf_random_orientation_matrix",
        "Samples an RF random unit direction and builds the deterministic orthonormal 3x3 cutter basis from it.",
    ),
    0x0055BEA0: (
        "rf_identity_orientation_matrix",
        "Initializes the RF row-major 3x3 identity orientation matrix.",
    ),
    0x0055C050: (
        "rf_orientation_matrix_from_direction",
        "Stores the supplied direction as row 2 and deterministically derives the other two orthonormal matrix rows.",
    ),
    0x0056AD40: (
        "rf_aabb_contains_point_inclusive",
        "Returns true when all point components are inclusively between supplied minimum and maximum vectors.",
    ),
    0x0056ADD0: (
        "rf_oriented_box_contains_point",
        "Subtracts box center, inverse-rotates into local space, and inclusively tests against plus/minus one-half of the serialized full dimensions.",
    ),
    0x005609B0: (
        "rf_string_equals_case_insensitive",
        "Performs an exact null-aware case-insensitive comparison used by the GeoMod post-cut level-name check.",
    ),
}

GLOBALS = {
    0x0066282C: "rf_geomod_operation_phase",
    0x0066283C: "rf_material_names",
    0x00662E18: "rf_physics_gravity_acceleration",
    0x00663B40: "rf_geomod_boolean_action_table",
    0x00663C80: "rf_geomod_boolean_stage",
    0x00663EC8: "rf_frame_delta_seconds",
    0x006EDDB8: "rf_geomod_network_history_count",
    0x006EDDC0: "rf_geomod_network_history_head",
    0x006EDDC4: "rf_geomod_network_history_tail",
    0x006EDE48: "rf_geomod_execution_queue_count",
    0x006EDE50: "rf_geomod_execution_active",
    0x006EDE58: "rf_geomod_execution_queue_head",
    0x006EDE5C: "rf_geomod_execution_queue_tail",
    0x006FCCF4: "rf_geomod_save_record_count",
    0x006FCCF8: "rf_geomod_create_physical_debris",
    0x006FCCFC: "rf_geomod_detached_bounds_count",
    0x006FC33C: "rf_geomod_global_hardness",
    0x006FC3DC: "rf_geomod_georegion_registry",
    0x006FCD00: "rf_geomod_save_records",
    0x006FDD18: "rf_geomod_debris_work_active_head",
    0x006FDD1C: "rf_geomod_debris_work_active_tail",
    0x006FEF50: "rf_geomod_debris_work_records",
    0x006FF4D0: "rf_geomod_debris_work_free_head",
    0x006FF4D4: "rf_geomod_debris_work_free_tail",
    0x006FF82C: "rf_geomod_debris_split_offset",
    0x006FF838: "rf_geomod_debris_split_orientation",
    0x006FF85C: "rf_geomod_debris_split_jittered_axis",
    0x006FF874: "rf_geomod_debris_recenter_delta",
    0x006FF880: "rf_geomod_debris_split_scratch_init_mask",
    0x00661684: "rf_geomod_smoke_template",
    0x00661688: "rf_geomod_driller_smoke_template",
    0x006FC420: "rf_world_solid",
    0x00680820: "rf_physical_debris_count",
    0x00680828: "rf_physical_debris_list_sentinel",
    0x00680AB4: "rf_physical_debris_list_head",
    0x00680AB8: "rf_physical_debris_list_tail",
    0x006FFD08: "rf_material_hit_sound_count_matrix",
    0x006FFE98: "rf_material_physics_records",
    0x006FFFB0: "rf_material_hit_sound_pair_vectors",
    0x00700460: "rf_material_custom_sound_sets",
    0x0070046C: "rf_material_bitmap_prefix_registry",
    0x007C8538: "rf_physical_debris_object_pool",
    0x007D0C78: "rf_physical_debris_pool_in_use_count",
    0x00814FA4: "rf_geomod_impact_chunk_count",
    0x00814FB0: "rf_geomod_impact_chunk_active_head",
    0x00814FB4: "rf_geomod_impact_chunk_active_tail",
    0x00815248: "rf_geomod_impact_chunk_free_head",
    0x008220C4: "rf_glass_shard_free_head",
    0x008220C8: "rf_glass_shard_bucket_keys",
    0x008220CC: "rf_glass_shard_bucket_heads",
    0x00822718: "rf_glass_shard_active_count",
    0x0082271C: "rf_glass_shard_bucket_count",
    0x0092DE28: "rf_fixed_pool_heap_spill_enabled",
    0x00D4B7DC: "rf_geomod_boolean_split_face_count",
    0x00D4B7E4: "rf_geomod_boolean_fragment_count",
    0x00D4B878: "rf_geomod_candidate_pair_list_sentinel",
    0x00D4B880: "rf_geomod_candidate_pair_list_tail",
    0x00D4B884: "rf_geomod_candidate_pair_list_head",
    0x00D4B8EC: "rf_geomod_candidate_pair_count",
    0x00D4B900: "rf_geomod_primary_affected_room",
    0x00D4B928: "rf_geomod_intersection_record_workspace",
    0x00D54560: "rf_collision_cached_faces",
    0x00D55568: "rf_collision_query_serial",
    0x00D5556C: "rf_collision_cached_face_count",
    0x00D55570: "rf_collision_cache_bypass",
    0x00D55600: "rf_geomod_fragment_flood_stack",
    0x00D65600: "rf_geomod_spatial_classifier_enabled",
    0x00D65604: "rf_geomod_classification_attempt_count",
    0x00D65608: "rf_geomod_classification_retry_count",
    0x00D65610: "rf_geomod_corner_pool_descriptor",
    0x00D4B7CC: "rf_geomod_boolean_initial_face_used_telemetry",
    0x00D4B7E0: "rf_geomod_boolean_initial_vertex_used_telemetry",
    0x00D4B888: "rf_geomod_boolean_initial_corner_used_telemetry",
    0x00D4B8D8: "rf_geomod_boolean_initial_spatial_node_used_telemetry",
    0x01166C70: "rf_geomod_face_pool_descriptor",
    0x015A7160: "rf_geomod_spatial_node_pool_descriptor",
    0x015D7EC0: "rf_geomod_vertex_pool_descriptor",
    0x01808960: "rf_sound_system_ready",
}

INSTRUCTION_COMMENTS = {
    0x00418B87: "Type-3 GeoMod debris starts with physics flags 0x8000003F: enabled plus gravity, drag, collision, and contact-processing bits 0 through 5.",
    0x00483E1D: "GeoMod's extracted-solid spawn path uses config flags 0x40000018; bit 0x10 registers the backing solid for dynamic collision.",
    0x00484001: "LEA of the stack local is always non-null, so retail always jumps to tail append; the aspect-priority insertion block below is unreachable.",
    0x00484295: "Ten-split budget is initialized once before the active FIFO loop, so this is ten Boolean attempts across the entire subdivision call, not per piece.",
    0x00484318: "Samples the slab normal in a unit-vector cone around the measured major axis with minimum dot 0.95, then builds the slab orientation from that result.",
    0x004844C5: "If all 32 work records are busy, this detached child is destroyed as physical debris only; terrain topology was already committed.",
    0x00484B32: "This 32-entry cap stores detached AABBs only for the subsequent world-object interaction pass; it does not cap extraction or future GeoMod cuts.",
    0x00484BF2: "An empty debris work free list destroys this extracted physical copy. The world Boolean and terrain shell extraction have already committed.",
    0x00485D58: "Write elasticity/restitution at record +0x00 using material_id * 0x1C.",
    0x00485D82: "Write friction at record +0x04.",
    0x00485DAC: "Write density at record +0x08.",
    0x00485DB2: "Retail table token is misspelled '$bouyancy:'; compatibility loaders must preserve this spelling.",
    0x00485DD6: "Write buoyancy at record +0x0C.",
    0x00485E00: "Write traction at record +0x10.",
    0x00485F0F: "An empty debris-bitmap token stores handle -1 and auxiliary 0; it does not allocate replacement geometry.",
    0x00486027: "Write one authored count at [resolved_row_material][resolved_column_material]; both labels are mapped through the executable's fixed name table.",
    0x0048648B: "For canonical pair i<=j, Name[i]_hit_Name[j] uses directional count matrix[j][i].",
    0x0048660E: "The reverse Name[j]_hit_Name[i] family uses matrix[i][j] and appends to the same canonical pair vector.",
    0x00486ADB: "This call is floor(float), not logarithm: variant index = floor(count * (1 - size_factor)) before clamping.",
    0x004B838A: "Hard type-3 rigid-body allocation limit is 50 in-use pool objects. This limits physical debris actors, not GeoMod Boolean cuts or detached-shell discovery.",
    0x004B8ED4: "Retry index starts at zero for the initial solve, so this test permits at most ten additional residual-time passes after the first.",
    0x004D3BD9: "Dynamic-solid contact scratch retains no more than 16 earliest-time candidates for one body pass.",
    0x004D4078: "World-face contact scratch shares the same 16-candidate cap before aggregate contact publication.",
    0x004D558B: "Ordinary world impacts multiply the body's current restitution scalar by 0.8 before evaluating sleep thresholds.",
    0x004D55EC: "Deactivate when restitution is below 0.05, or when linear speed squared is below 0.25 and angular speed squared is below 0.5.",
    0x004D874E: "Quadratic linear drag requires object flag 0x80000, which rf_object_liquid_state_update sets only while the object is inside a liquid room.",
    0x004D87EE: "When physics-state flag bit 0 is set, subtract the mutable gravity acceleration from the first linear-acceleration evaluation.",
    0x00532688: "A near-edge ray hit is ambiguous. Reject only this seed and continue with the next component face.",
    0x005326A6: "Only nearest-hit class 1 accepts the smaller component as a consistently closed and outward-oriented shell.",
    0x0052D6E7: "Scale operand identity by 0xA0: eight Boolean modes times five classes times four-byte actions.",
    0x0052D6F0: "Scale Boolean mode by 0x14: one five-class action row.",
    0x0052D6F3: "Resolve the action row in rf_geomod_boolean_action_table before room-owner selection.",
    0x0052D700: "Read class 0..4 from face flag bits 28..30 for action-table indexing.",
    0x0052D705: "Action 1 marks this classified fragment for deletion policy.",
    0x0052D8A8: "Select world operand row 0 or inward-cutter operand row 1.",
    0x0052D8B3: "Select the active Boolean mode's five-class row.",
    0x0052D8B9: "Resolve the complete source/mode row; policy never derives an action from one preferred axis.",
    0x0052D8C6: "Read the split fragment's stored class after complete opposite-operand classification.",
    0x0052D8CB: "Load the source/mode/class action used by the stage-5 retain/delete/reverse switch.",
    0x00531B9C: "Linear classifier permits at most 16 total seeds: the initial ray plus 15 deterministic retries.",
    0x00531BB9: "Reduce the linear retry-direction threshold by the decoded 0.1357900053 step.",
    0x00531C3E: "Rebuild the next deterministic linear retry direction from the face seed and reduced threshold.",
    0x005321C8: "Spatial classifier uses the same at-most-16-seed limit as the linear path.",
    0x005321EE: "Reduce the spatial retry threshold by the same decoded 0.1357900053 step.",
    0x00535EF8: "Return retry for a positive-distance polygon hit within 1e-4 of an edge; callers choose another ray seed.",
}


def hex_ea(ea):
    return "0x%08X" % ea


def ensure_functions(results):
    for start_ea, end_ea in FUNCTION_RANGES.items():
        existing = ida_funcs.get_func(start_ea)
        if existing and existing.start_ea == start_ea:
            status = "existing"
        else:
            ida_funcs.add_func(start_ea, end_ea)
            existing = ida_funcs.get_func(start_ea)
            status = "created" if existing and existing.start_ea == start_ea else "failed"
        results.append(
            {
                "address": hex_ea(start_ea),
                "end_address": hex_ea(end_ea),
                "status": status,
            }
        )


def apply_annotations():
    function_results = []
    range_results = []
    global_results = []
    instruction_results = []
    ensure_functions(range_results)

    for address, (name, comment) in sorted(FUNCTIONS.items()):
        function = ida_funcs.get_func(address)
        named = ida_name.set_name(address, name, ida_name.SN_FORCE)
        commented = bool(function and ida_funcs.set_func_cmt(function, comment, True))
        function_results.append(
            {
                "address": hex_ea(address),
                "name": name,
                "function_start": hex_ea(function.start_ea) if function else "",
                "named": bool(named),
                "commented": commented,
                "code_refs": [hex_ea(ea) for ea in idautils.CodeRefsTo(address, False)],
            }
        )

    for address, name in sorted(GLOBALS.items()):
        if address == 0x006EDE48 and not ida_bytes.is_data(
            ida_bytes.get_flags(address)
        ):
            idc.create_dword(address)
        named = ida_name.set_name(
            address, name, ida_name.SN_FORCE | ida_name.SN_PUBLIC
        )
        resolved = idc.get_name_ea_simple(name) == address
        global_results.append(
            {
                "address": hex_ea(address),
                "name": name,
                "named": bool(named),
                "resolved": resolved,
            }
        )

    for address, comment in sorted(INSTRUCTION_COMMENTS.items()):
        instruction_results.append(
            {
                "address": hex_ea(address),
                "commented": bool(ida_bytes.set_cmt(address, comment, True)),
                "comment": comment,
            }
        )

    return {
        "function_ranges": range_results,
        "functions": function_results,
        "globals": global_results,
        "instruction_comments": instruction_results,
    }


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected report path.")

    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()
    executable_path = ida_nalt.get_input_file_path()
    with open(executable_path, "rb") as executable_file:
        executable_sha256 = hashlib.sha256(executable_file.read()).hexdigest()
    expected_sha256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
    if executable_sha256 != expected_sha256:
        raise RuntimeError(
            "RF.exe hash mismatch: expected %s, got %s"
            % (expected_sha256, executable_sha256)
        )
    report = apply_annotations()
    report["input_path"] = executable_path
    report["input_sha256"] = executable_sha256
    ida_auto.auto_wait()

    with open(report_path, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)

    if hasattr(idc, "save_database"):
        idc.save_database(idc.get_idb_path(), 0)

    failed = sum(
        1
        for entry in report["functions"]
        if not entry["function_start"] or not entry["named"] or not entry["commented"]
    )
    failed += sum(
        1 for entry in report["globals"] if not entry["named"] or not entry["resolved"]
    )
    failed += sum(
        1 for entry in report["instruction_comments"] if not entry["commented"]
    )
    print(
        "UNREALRED_GEOMOD_ANNOTATE ranges=%d functions=%d globals=%d instructions=%d failed=%d"
        % (
            len(report["function_ranges"]),
            len(report["functions"]),
            len(report["globals"]),
            len(report["instruction_comments"]),
            failed,
        )
    )
    if failed:
        raise RuntimeError("One or more consolidated GeoMod annotations failed.")


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
