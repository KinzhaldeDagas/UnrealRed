"""Current owners for annotations that supersede the original merge tables.

The aggregate verifier imports this literal table without executing IDAPython.
Each entry is address: (current name, required current comment substring).
"""

CURRENT_ANNOTATION_OWNERS = {
    0x00442BC0: (
        "rf_player_render_view",
        "VERIFIED CORRECTION: Player-view frame renderer fog selection. An eligible liquid room uses its RGB, zero start, and room end. Outside that branch, enabled global fog first applies fixed RGB (92,61,27), then eligible level-custom RGB/start/end can override it in the same frame. Selected RGB also becomes clear color. Fog is disabled before later presentation overlays.\nUNREALRED VERIFIED [authored-sky-renderer] Player rendering passes no sky transform while angular speed is nonpositive and passes the current axis-rotation matrix while speed is positive.\nUNREALRED VERIFIED [correction-pass-20260903]: Root player-view frame renderer for one player/view; owns camera and FOV setup, world and authored-sky presentation, first-person weapon work, and ordered gameplay HUD/overlay dispatch.",
    ),
    0x00568A20: (
        "rf_music_play_owned_filename",
        "Registers and lazy-loads one filename as music, multiplies caller gain by the configured music channel-group gain, selects resident or streaming start from resource byte +0x3E, and stores the owned resource and backend voice handles.",
    ),
    0x004AE010: (
        "rf_client_send_respawn_request",
        "Sends packet 14 with payload length 5: int32 selected multiplayer character at bytes 3-6 and uint8 network player id at byte 7. The final byte is not team.",
    ),
    0x004F7780: (
        "rf_world_object_create_base_record",
        "Creates a common world-object record from position and caller type. Mission events pass type 6; RFL target markers pass type 0x1B, correcting the former mission-event-only label.",
    ),
    0x0050BD40: (
        "rf_weapon_create_impact_decal",
        "VERIFIED [impact-glass-render]: Selects ricochet, glass, or ordinary weapon decal data; projects geometry-face marks when possible; otherwise offsets 0.001 RF units and orients ordinary marks from the supplied contact normal before allocating a 0x100-lane render object.",
    ),
    0x00526100: (
        "rf_point_light_intersects_aabb",
        "VERIFIED: Tests a finite point-light receiver volume against an AABB. The light range expands the receiver bounds and the selected current/alternate light position must lie inside the expanded box.",
    ),
    0x00526250: (
        "rf_tube_light_intersects_aabb",
        "VERIFIED: Expands the receiver AABB by the tube range and tests the selected current/alternate tube segment against that expanded box.",
    ),
    0x00527C70: (
        "rf_spot_light_set_cone_angles",
        "VERIFIED: Updates a renderer spot light's authored full inner/outer angles. It stores -cos(angle / 2) for both angular terms and cos(outer angle / 2) * range for receiver-volume endpoint extent, increments the light-change serial, and refreshes active receiver coverage when required.",
    ),
    0x005D09C0: (
        "rf_renderer_apply_packed_render_state",
        "UNREALRED VERIFIED [detail-toggle-lifetime-20260903]: Corrected detail-option lifetime. Equal packed descriptors return before all state writes. A changed descriptor always restores stage-0 LOD bias -0.75. Texture modes 10 and 11 explicitly force stage-1 MIPFILTER LINEAR, while no packed mode writes stage-1 LOD bias.",
    ),
    0x005875B0: (
        "rf_character_instance_start_action",
        "Starts/restarts the record for an exact resolved VMesh animation index: clears global hold, writes mix and authored start tick, assigns freeze only when hold==1, and leaves an older freeze designation unchanged on a non-held start.",
    ),
    0x00D035E8: (
        "rf_light_active_world_count",
        "VERIFIED: Number of entries currently stored in rf_light_active_world_records. The world additive polygon pass derives min(count, 32); this global itself is not capped to 32.",
    ),
    0x0051A7C0: (
        "rf_geomod_face_edge_split_insert_vertex",
        "Inserts one shared split vertex into every matching oriented edge in the face loop, interpolates all four corner attributes, registers reciprocal face incidence, and dirties destructible faces.",
    ),
    0x0051AAA0: (
        "rf_geomod_split_vertex_propagate_to_incident_faces",
        "Unions both endpoint incident-face arrays, then inserts the new shared vertex into every eligible face that contains that endpoint pair as an edge.",
    ),
    0x0052ADC0: (
        "rf_geomod_boolean_advance",
        "Dispatches ordinary terrain Boolean stage 2 as rf_geomod_boolean_stage_2_split(workspace, 0, 0), reaching stage 2's final overlap-vertex reinsertion path.",
    ),
    0x0052BEE0: (
        "rf_geomod_split_candidate_pair",
        "For each finite overlapping face pair, creates shared intersection vertices, propagates them through endpoint-incident faces before face division, then inserts remaining overlap vertices into every resulting face edge that spans them.",
    ),
    0x0052CC40: (
        "rf_geomod_split_vertex_propagate_to_adjacent_faces",
        "Unions both endpoint incident-face arrays and propagates the new shared edge vertex to eligible adjacent faces except the selected Boolean operand.",
    ),
    0x00512C50: (
        "rf_projected_shadow_clip_solid_polygons",
        "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Solid-face counterpart of 0x00512A10. It walks the solid face collection through its alternate iterator, applies the same portal/0x44/Face+0x04 admission and six-plane clip, computes projector UV and view-fade alpha, optionally transforms surviving positions back from solid-local space, and emits every surviving polygon.",
    ),
    0x00410810: (
        "rf_vector_cross",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Computes the exact three-component cross product. The projected-shadow builder uses global up cross the entity orientation row to complete its orthonormal lateral basis.",
    ),
    0x004110C0: (
        "rf_acos_float",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Single-precision acos wrapper. Its inherited decorated log label was false; the core calls __CIacos.",
    ),
    0x0041CA80: (
        "rf_plane_construct_from_normal_point",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Constructs a plane from a supplied normal and point; the scalar is -dot(normal, point).",
    ),
    0x004ED780: (
        "rf_tan_float",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Single-precision tan wrapper. Its inherited decorated log label was false; the core calls __CItan.",
    ),
    0x00512A10: (
        "rf_projected_shadow_clip_polygon",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: After six-plane clipping, subtracts the +3R cone point, rotates the survivor into the entity-oriented basis, and derives unclamped U/V from local X/Z, scale 1.65, and denominator 2*5.5R*(3-2*sqrt(2)).",
    ),
    0x00512FD0: (
        "rf_projected_shadow_build_and_submit",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Builds a downward square cone from the +3R point to the -2.5R plane. Four entity-oriented side normals use slope tan(0.5*asin(1/3)) = 3-2*sqrt(2); top and bottom supply the other two planes, and the UV scale is exactly 1.65.",
    ),
    0x00513B10: (
        "rf_projected_shadow_build_entity_packet",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Copies entity radius, render/model handles, world position, and the 3x3 entity orientation into the projected-shadow source packet.",
    ),
    0x00513B70: (
        "rf_plane_copy",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Copies one complete four-float plane (normal XYZ plus scalar W).",
    ),
    0x0056CDD0: (
        "rf_projected_shadow_compute_cone_extent",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Given two axis points distance D apart and radius R with 0<R<D, computes the tangent-circle terms sqrt((D/R)^2-1)/(D/R), R/(D/R), and full angular diameter 2*acos(sqrt((D/R)^2-1)/(D/R)). The shadow builder calls it with D=3R.",
    ),
    0x00559200: (
        "rf_vector_normalize_reciprocal_sqrt",
        "UNREALRED VERIFIED [projected-shadow-cone-20260903]: Normalizes a three-float vector by reciprocal square root of its squared length.",
    ),
    0x005C8BD0: (
        "rf_clip_polygon_against_plane",
        "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Clips one cyclic 3D polygon against one 16-byte plane. It retains vertices on the classifier's accepted side and linearly inserts an intersection vertex whenever an edge crosses the plane, returning the new vertex count.",
    ),
    0x005C8E30: (
        "rf_clip_polygon_against_planes",
        "UNREALRED VERIFIED [projected-shadow-receiver-20260903]: Generic convex-volume polygon clipper. It rejects input counts of 32 or more, ping-pongs the vertex list through each consecutive 16-byte plane via 0x005C8BD0, rejects as soon as fewer than three vertices survive, copies the final buffer when needed, and returns the surviving polygon count. Projected shadows call it with six planes.",
    ),
    0x0040D660: (
        "sub_40D660",
        "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Exact two-float minimum helper. Returns a2 when a2 <= a1, otherwise returns a1.",
    ),
    0x005292C0: (
        "rf_renderer_light_distance_and_direction",
        "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Subtracts the sample position from the selected light position, returns the vector length, and optionally writes the normalized sample-to-light direction.",
    ),
    0x005297F0: (
        "rf_renderer_accumulate_active_light_rgb",
        "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Corrected scope: iterates active light records of types 1 through 4, applies their type-specific directional, point, spot, or tube contribution rules and optional per-light byte weights, and accumulates floating RGB. The former point/spot-only name was incomplete.",
    ),
    0x00529E90: (
        "rf_renderer_compute_point_light_surface_terms",
        "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Computes sample-to-point-light distance and a positive surface term inside the light range, using normalized N dot L when a normal is supplied and the legacy smoothed fallback otherwise.",
    ),
    0x00529F40: (
        "rf_renderer_compute_spot_light_surface_terms",
        "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Computes the spot sample distance, positive surface term, and sample-direction dot spot-axis value used by cone admission and interpolation.",
    ),
    0x0052A000: (
        "rf_renderer_compute_nonworld_diffuse_rgb8",
        "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Produces non-world ambient/diffuse RGB8. It optionally seeds ambient RGB, accumulates all active light types, max-channel normalizes values above one, then applies the caller scale. Scale <= 1 floors each channel at ambient; scale > 1 caps each at one. Finally it multiplies by 255 and truncates toward zero.",
    ),
    0x0052A1E0: (
        "rf_renderer_compute_mesh_vertex_specular_rgb8",
        "UNREALRED VERIFIED [v3d-specular-fields-20260903]: Resolves the former V3D unknown floats exactly. Runtime material +0x84 is specular strength. Field +0x88 is the reflection-alignment cutoff c.",
    ),
    0x005D78B0: (
        "rf_d3d8_submit_mesh_faces",
        "UNREALRED VERIFIED [reflection-binding-20260903]: Corrected reflection texture lifetime: material +0xB4 is only a positive presence gate. The reflection branch never passes or selects that handle; immediate drawing binds stage 0 from pending primary handle 0x0187CCE8, left by the last base-slot bind (slot 0 for type 0, slot 1 for type 1, and potentially prior state for untextured type 2). This is retail behavior, not an inferred environment-map bind.",
    ),
    0x00605F00: (
        "__ftol2_sse",
        "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: Converts the x87 input to an integer with truncation toward zero: the enabled fast path uses CVTTSD2SI, while the disabled path jumps to __ftol2 at 0x00605F36.",
    ),
    0x00605F36: (
        "__ftol2",
        "UNREALRED VERIFIED [nonworld-byte-rgb-20260903]: x87 fallback used by __ftol2_sse; compensates the current x87 integer conversion result using the fractional remainder to implement truncation toward zero.",
    ),
    0x0052A870: (
        "rf_renderer_compute_reflection_uv",
        "UNREALRED VERIFIED [reflection-uv-20260903]: Computes retail spherical reflection-map UV for one mesh vertex. With V = normalize(view_position - vertex_position) and unit surface normal N, it forms and normalizes R = 2*N*dot(N,V) - V, then writes U = 0.5*(atan2(R.z,R.x)/pi + 1) and V = 0.5*(1 - R.y). Its sole caller is mesh-face submission at 0x005D78B0.",
    ),
    0x0052AA50: (
        "_atan2f",
        "UNREALRED VERIFIED [reflection-uv-20260903]: Corrected CRT wrapper identity: forwards two floats through 0x0052AA70 to the atan2 intrinsic dispatch descriptor at 0x00665D60. The former _hypotf label was inconsistent with both the dispatcher descriptor and every angular caller.",
    ),
    0x0052AA70: (
        "sub_52AA70",
        "UNREALRED VERIFIED [reflection-uv-20260903]: Loads both float arguments onto the x87 stack, invokes the atan2 intrinsic dispatcher at 0x0060ACBA, and returns its floating result.",
    ),
    0x0060ACBA: (
        "sub_60ACBA",
        "UNREALRED VERIFIED [reflection-uv-20260903]: Tail-dispatches the two x87 inputs through CRT descriptor 0x00665D60. That descriptor begins with the length-prefixed name 'atan2' and references __fFATN2/_rtforatn20 handlers.",
    ),
    0x00567830: (
        "rf_round_nonnegative_float_to_int",
        "UNREALRED VERIFIED [self-illumination-20260903]: Rounds a nonnegative float to the nearest integer by adding 0.5 and invoking the truncation-toward-zero helper __ftol2_sse. The self-illumination consumer supplies a clamped 0..255 value and retains the low byte.",
    ),
    0x005B82C0: (
        "sub_5B82C0",
        "UNREALRED VERIFIED [v3d-specular-fields-20260903]: Corrected V3D source-field meanings: the float following SelfIllumination is specular strength and is stored at runtime material +0x84; the next float is the reflection-alignment cutoff and is stored at +0x88; ReflectionAmount follows at +0x8C.",
    ),
    0x005C9690: (
        "rf_material_evaluate_self_illumination",
        "UNREALRED VERIFIED [self-illumination-20260903]: Evaluates the material self-illumination curve. It computes frame=(time/15)*Material[+0x78], linearly interpolates adjacent float keys from count/pointer +0xB8/+0xBC, holds the final key past the curve end, and clamps the result to [0,1].",
    ),
    0x005C90F0: (
        "rf_material_texture_slot_select_frame",
        "UNREALRED VERIFIED [material-animation-20260903]: Selects the bitmap handle for one 52-byte material texture slot at a given 15-Hz render time. Single-frame slots return their base handle. Animated slots derive floor(max(0,(time-start)/15 * fps * speed)); modes 0 and 2 loop, mode 1 holds the final frame, and multi-frame handles are base+frame+1.",
    ),
    0x005C9340: (
        "rf_material_initialize",
        "UNREALRED VERIFIED [material-animation-20260903]: Initializes one 200-byte runtime material: constructs two 52-byte texture slots, sets their handles to -1, initializes white RGBA state, sets the shared curve rate +0x78 to 15, and clears transition, self-illumination, and alpha curve counts/pointers.",
    ),
    0x005C9580: (
        "rf_material_evaluate_texture_crossfade",
        "UNREALRED VERIFIED [material-animation-20260903]: Evaluates the two-texture material's crossfade curve from count/pointer +0x7C/+0x80 at frame=(time/15)*rate(+0x78), using adjacent-key linear interpolation, final-key hold, and [0,1] clamp. Material types 0 and 2 return zero; the consumer weights slot 0 by 1-value and slot 1 by value.",
    ),
    0x005C9770: (
        "rf_material_evaluate_alpha",
        "UNREALRED VERIFIED [material-animation-20260903]: Evaluates the material alpha curve from count/pointer +0xC0/+0xC4 at frame=(time/15)*rate(+0x78), using adjacent-key linear interpolation, final-key hold, and [0,1] clamp. Mesh submission multiplies this value into every base, crossfade, specular, and reflection pass alpha.",
    ),
    0x005C9850: (
        "rf_material_deserialize",
        "UNREALRED VERIFIED [v3d-specular-fields-20260903]: Reads specular strength directly into material +0x84 and reflection-alignment cutoff directly into +0x88, immediately before ReflectionAmount at +0x8C.",
    ),
    0x00571F30: (
        "rf_renderer_set_pending_texture_handles",
        "UNREALRED VERIFIED [reflection-binding-20260903]: Stores pending primary and secondary texture handles in globals 0x0187CCE8/0x0187CCEC. Immediate polygon drawing later consumes the primary handle for D3D stage 0; this function performs no backend bind itself.",
    ),
    0x0057E780: (
        "rf_renderer_submit_immediate_polygon",
        "UNREALRED VERIFIED [reflection-binding-20260903]: Renderer front end for immediate polygon submission. It forwards vertex count/list, vertex-format flags, packed state, override-depth flag, and depth to the D3D8 backend only when backend id 102 is active.",
    ),
    0x00580270: (
        "rf_renderer_submit_mesh_faces",
        "UNREALRED VERIFIED [reflection-binding-20260903]: Renderer front end for mesh-face submission. It dispatches the mesh instance and 15-Hz render time to the decoded D3D8 mesh path only when backend id 102 is active.",
    ),
    0x005D2C70: (
        "rf_d3d8_bind_textures_and_apply_state",
        "UNREALRED VERIFIED [reflection-binding-20260903]: Applies one packed D3D8 draw state with explicit texture handles. Nonnegative handle 0 binds D3D stage 0; nonnegative handle 1 binds stage 1; then 0x005D09C0 applies the packed texture-stage/blend/depth/fog descriptor. It performs no material-handle lookup or substitution.",
    ),
    0x005D3FF0: (
        "rf_d3d8_draw_immediate_polygon",
        "UNREALRED VERIFIED [reflection-binding-20260903]: Converts immediate vertices and draws the polygon. Before conversion it calls 0x005D2C70 with the caller's packed state, pending primary handle 0x0187CCE8 as stage 0, and -1 for stage 1. Therefore every mesh reflection submission uses the last pending base-slot texture unless another path explicitly changes that global.",
    ),
    0x005DDB70: (
        "rf_d3d8_submit_immediate_polygon",
        "UNREALRED VERIFIED [reflection-binding-20260903]: D3D8 immediate-polygon submission backend. It stages vertex pointers, optionally clips against the 48-plane/outcode path, performs vertex preparation, and forwards the surviving polygon plus vertex flags and packed state to 0x005D3FF0.",
    ),
}
