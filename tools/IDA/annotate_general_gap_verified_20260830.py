"""Persist the evidence-strong 2026-08-30 general RF.i64 decoding gap pass."""

import hashlib
import json
import os
import re
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_idaapi
import ida_idp
import ida_loader
import ida_name
import ida_nalt
import ida_segment
import idc


EXPECTED_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"
MARKER = "UNREALRED VERIFIED [general-gap-20260830]"

AUTO_NAME_PATTERN = re.compile(
    r"^(?:sub|loc|locret|nullsub|unknown_libname|byte|word|dword|qword|flt|dbl|"
    r"tbyte|oword|xmmword|ymmword|zmmword|unk|off|seg|asc|stru|algn|funcs)_[0-9A-Fa-f]+$"
)

# address: (current semantic name, verified whole-function contract)
FUNCTIONS = {
    0x00401FD0: (
        "rf_ai_resolve_attack_range",
        "Returns the custom AI attack-range override when enabled; otherwise selects the primary or secondary weapons.tbl AI range and falls back to 0.5 RF units.",
    ),
    0x0040CE70: (
        "rf_object_resolve_handle",
        "Resolves a generation-bearing object handle through the 0x400-slot table: low 16 bits select the slot and record +0x2C must equal the complete handle; -1, out-of-range, empty, or stale handles return null.",
    ),
    0x0040D150: (
        "rf_entity_has_humanoid_flag",
        "Returns true only when a non-null entity definition carries authored flag 0x00020000, named exactly 'humanoid' by the retail flag table.",
    ),
    0x0040D300: (
        "rf_entity_has_turret_flag",
        "Returns true only when a non-null entity definition carries authored flag 0x00002000, named exactly 'turret' by the retail flag table.",
    ),
    0x0040D400: (
        "rf_entity_has_jeep_flag",
        "Returns true only when a non-null entity definition carries authored flag 0x00400000, named exactly 'jeep' by the retail flag table.",
    ),
    0x00420F80: (
        "rf_entity_info_find_animation_record_by_name",
        "Case-insensitively resolves an authored animation descriptor against the character-definition animation records and returns its record index or -1.",
    ),
    0x00480740: (
        "rf_rfl_moving_groups_section_load",
        "Loads RFL section 0x3000 moving-group records and their version-gated member, transform, behavior, key, and link fields. Runtime mover semantics, persistence, and event ownership remain separately unresolved.",
    ),
    0x004FF1A0: (
        "rf_event_load_level_apply_forward",
        "Load_Level type-22 forward handler. It rejects unavailable player/session state and same-level requests, resolves the destination stored at event +0x2B8, performs the two cleanup/carryover paths selected by byte +0x2C0, and requests the transition or missing-level UI path. The authored name and full persistence meaning of +0x2C0 remain unresolved.",
    ),
    0x005034D0: (
        "rf_event_load_level_construct",
        "Constructs the base mission event, installs event_load_level::vftable, and initializes the destination string object at +0x2B8.",
    ),
    0x005126C0: (
        "rf_projected_shadow_emit_vertices",
        "Emits projected-shadow vertices with white RGB, converts normalized alpha through 255.0, and submits the final clipped vertex packet with texture-UV, RGB, and alpha attributes.",
    ),
    0x00512A10: (
        "rf_projected_shadow_clip_polygon",
        "Clips one candidate polygon against the projected volume, computes projected texture coordinates, carries the view-fade alpha, and forwards surviving geometry for vertex emission.",
    ),
    0x00512E90: (
        "rf_projected_shadow_walk_intersecting_geometry",
        "Recursively walks intersecting level geometry for one projected-shadow volume and clips each admitted candidate polygon.",
    ),
    0x00512FD0: (
        "rf_projected_shadow_build_and_submit",
        "Builds and submits one texture-projected shadow volume, refuses work once the global per-frame count reaches eight, and gathers intersecting room and solid geometry.",
    ),
    0x005137F0: (
        "rf_projected_shadows_initialize",
        "Loads shadow01.tga into the projected-shadow texture global and resets the per-frame work counter.",
    ),
    0x00513830: (
        "rf_projected_shadow_compute_view_fade",
        "Computes view-distance admission and alpha: full below 7.5 RF units, linear (13-distance)/5.5 through 13, and rejected at or beyond 13.",
    ),
    0x005138E0: (
        "rf_projected_shadows_submit_room",
        "Option-gated per-room projected-shadow submission: walks two entity registries, applies their distinct eligibility flags and room match, computes view fade, then submits accepted projectors.",
    ),
    0x00513AB0: (
        "rf_projected_shadows_dispatch_frame",
        "Resets the projected-shadow work count, walks the renderer-provided room list, and stops after eight accepted projector entries.",
    ),
    0x00528D80: (
        "rf_nonworld_light_attenuation_linear",
        "Non-world light attenuation selector 0: (range-distance)/range.",
    ),
    0x00528DA0: (
        "rf_nonworld_light_attenuation_squared",
        "Non-world light attenuation selector 1: ((range-distance)/range)^2.",
    ),
    0x00528DD0: (
        "rf_nonworld_light_attenuation_cosine",
        "Non-world light attenuation selector 2: cos((distance/range)*pi/2).",
    ),
    0x00528E10: (
        "rf_nonworld_light_attenuation_sqrt",
        "Non-world light attenuation selector 3: sqrt((range-distance)/range).",
    ),
    0x005395D0: (
        "rf_world_face_is_fullbright",
        "Returns whether authored world-face flags contain 0x20. Its sole direct caller records this for static lightmap construction; the dynamic additive-light pass does not use it as a receiver exclusion.",
    ),
    0x00560910: (
        "rf_string_object_equals_case_insensitive",
        "Compares two executable string objects case-insensitively; two empty strings compare equal and exactly one empty string compares unequal.",
    ),
    0x005651D0: (
        "rf_vmesh_compose_prop_world_transform",
        "Composes a VMesh prop/tag local transform with a parent transform: multiplies local orientation by the parent, rotates local position by the parent, and adds the parent position.",
    ),
    0x0056AF30: (
        "rf_point_within_expanded_aabb",
        "Tests inclusive per-axis containment of a point in [minimum-margin, maximum+margin]. Point and spot world-light admission share this expanded-AABB broad phase; it is not an exact Euclidean sphere/AABB test.",
    ),
    0x00592470: (
        "rf_binary_stream_version_at_least",
        "Returns whether the active binary stream version is greater than or equal to the requested minimum.",
    ),
    0x0059F840: (
        "rf_binary_stream_read_bool_versioned",
        "Consumes and normalizes one byte only when the stream meets the minimum version; older streams or read failure return the caller-supplied default.",
    ),
    0x005BA510: (
        "rf_rfa_get_or_load_raw_buffer",
        "Lazily loads an animation registry entry when raw-buffer field +0x78 is null, then returns that raw RFA base pointer.",
    ),
    0x005BAC50: (
        "rf_rfa_sample_morph_vertices",
        "Samples RFA morph vertices. Version 8 uses absolute uint32 ticks, clamps at the first and last keys, selects the first interior key time greater than the sample, and computes alpha from integer tick differences. Version 7 uses key_count times normalized clip time and assumes a half-open tick interval.",
    ),
    0x005BB350: (
        "rf_rfa_has_morph_vertices",
        "Returns whether the raw RFA header's morph-vertex count at +0x1C is positive.",
    ),
    0x005BB3C0: (
        "rf_rfa_compute_average_translation_rate",
        "Dead utility with no image references: returns TotalTranslation * 4800 / (end_tick-start_tick), with no zero-duration guard.",
    ),
    0x005BB430: (
        "rf_rfa_compute_total_rotation_for_seconds",
        "Dead utility with no image references: interpolates identity toward header TotalRotation using seconds * 4800 / duration_ticks, then normalizes; the shared quaternion interpolation wraps out-of-range alpha rather than clamping.",
    ),
    0x005BB4C0: (
        "rf_rfa_register_preloaded_buffer",
        "Registers a caller-supplied raw animation buffer when the entry is unloaded, storing byte count +0x68, ownership +0x6C, and pointer +0x78; if already loaded it frees the supplied buffer and returns null.",
    ),
    0x005BB510: (
        "rf_rfa_load_raw_file",
        "Loads the complete .rfa byte stream into a supplied or allocated buffer and stores byte count +0x68, ownership +0x6C, and pointer +0x78. This loader does not validate or rebase the RFA header and offsets.",
    ),
    0x005D09C0: (
        "rf_renderer_apply_packed_render_state",
        "Decodes a packed renderer mode into D3D8 texture-stage, blend, depth, and fog state. Static-world case 4 selects base texture on UV0 then ordinary lightmap MODULATE on clamped UV1; it is not MODULATE2X.",
    ),
    0x005E3930: (
        "rf_renderer_bind_texture_handle",
        "Resolves and binds a renderer texture handle, ensuring its cache entry is resident and optionally selecting a subimage. A negative handle unbinds the requested stage and returns success.",
    ),
    0x005E43C0: (
        "rf_renderer_unbind_texture_stage",
        "Binds a null texture to the cached stage index at record +0x04 and records cached handle -1 at +0x08.",
    ),
}

# address: (semantic name, verified data contract)
GLOBALS = {
    0x00663AD0: (
        "rf_projected_shadows_enabled",
        "Runtime option gate for the texture-projected character/object shadow path.",
    ),
    0x00663AD4: (
        "rf_projected_shadow_texture_handle",
        "Renderer texture handle loaded from shadow01.tga for projected character/object shadows.",
    ),
    0x00663B2C: (
        "rf_nonworld_light_attenuation_functions",
        "Four-entry non-world attenuation dispatch table: linear, squared, cosine, and square-root.",
    ),
    0x00928410: (
        "rf_projected_shadow_work_count",
        "Per-frame projected-shadow work count; projector construction and frame dispatch enforce a maximum of eight.",
    ),
}

# Exact canonical function boundaries and executable-byte hashes captured by the
# DBFL_TEMP evidence probe. These guard every established function before writes.
FUNCTION_BODIES = {
    0x00401FD0: (0x0040203E, "95c4aa471ca5281b0c9f173bd2bc39cf0e230d0b4a0fe797e2f3cd27ec12071c"),
    0x0040CE70: (0x0040CEC7, "c4e0794640b6ead399718dd4c159d376da8d5ee9231b7c4bbb7b2c4ebc460c43"),
    0x0040D150: (0x0040D188, "5a00b63abe35484677310f6394c858ec9c15752d6c36c6f65702172dc3f8d866"),
    0x0040D300: (0x0040D338, "50526c68eaa8d66986ad85bb8d0e0a780a31e3b73d8a858f60e8213dd5856902"),
    0x0040D400: (0x0040D438, "e0818441c51aca6cef370520e4ff5085be2c8a6c05dce2d930f07f6b2a04f544"),
    0x00420F80: (0x0042117C, "437b19537a87e1ef0ffdb7499a2cc356a3e59ec86baf0730111629e883f0f927"),
    0x00480740: (0x00480D58, "a7629ae1a526064916a850ae0b133fabdc51ac4de43c3923b192da5534644dd7"),
    0x004FF1A0: (0x004FFC64, "eaf33045c9bba8d42e7ca5a9a22a188097cd81d1ae44660996c97d7f744851fe"),
    0x005034D0: (0x00503535, "3fe94356480fa2b6155ad5ba6721e741e31632ce3a6e39af680b21873528e468"),
    0x005126C0: (0x00512A0F, "a85545d9abd5946be28c94a38b60a3f24169ad334c7d0001ab3e32d6fd2ecb53"),
    0x00512A10: (0x00512C49, "230bf3bc39fbcfdd594b2a4ffc55c3720ccd6438184c666215a85e5caa2124a0"),
    0x00512E90: (0x00512FCD, "de752d6473f9cdf30d175b265588e46a39a8a2741fe38eb81de8035b8e1387f6"),
    0x00512FD0: (0x005137E7, "e04c982dbc0d49dc59d6f2e647d703988ebace3f2ddde5b37f0b77e0d8d4fd89"),
    0x005137F0: (0x00513815, "2c2445c162efbd3cedbc27516f1b37a62f2964df44432d82a95fa05c57d58ab0"),
    0x00513830: (0x005138D1, "f57c63c1aea9f3bfb378cc365db4a6887fff7ef7a49f19997aa03d90b34bbcdf"),
    0x005138E0: (0x00513AAC, "9f4d60b921a544c7092ae4dcb30b88cf276bdd197a83a2f3d20489123ea035ae"),
    0x00513AB0: (0x00513B0D, "eb023a84e506e675855937af8c86efb3501a56dd912ac1d12640a5d4f4166d80"),
    0x00528D80: (0x00528D97, "84447b433d3a996b4ef17d7e11b8620afd7a00d9a91fa9d436a805e92c636084"),
    0x00528DA0: (0x00528DC2, "658e735d241e50616643c5a6ba719c02c6a104200f3c17a2e8c9063a4e11cc43"),
    0x00528DD0: (0x00528E09, "4cf9d1166ea2e9b340356f7ec7db3e85bb2e260e858ea3a743c1cb76716d19a5"),
    0x00528E10: (0x00528E33, "1e4c7ff9e316c5133c3ca8d26f337a8a1775f8d72e174d6314267d4ec8c66ac4"),
    0x005395D0: (0x005395ED, "195487db90e8383d747c518fea5a24df456ee4d9882f88ff85e03247b5f98304"),
    0x00560910: (0x0056095A, "f43836fe5902c88600257e3edc464f612522f207890f4d9e5fa61054ba1bf08d"),
    0x005651D0: (0x00565223, "5d6446ad8333046e289c417be4bdccd5066973f5997450c53240d7a56053d39b"),
    0x0056AF30: (0x0056AFD0, "f878f3fcf188f45033f2323e54f67a4e3180f0d23498a269e867fa28c2707dfb"),
    0x00592470: (0x0059249A, "53ac23ab9932b01d39bfc0aa46bfd1bfc315c82526939830c0eb13b3f54cc010"),
    0x0059F840: (0x0059F8A1, "7b66bdc1b5d7eaa24dbf28778d4fcf5b6852f466365d073c213ab6c3d984b96b"),
    0x005BA510: (0x005BA552, "990c1390e3a6ab2bed84f7f9f2bc68119b6556515929dd3e24d2195e4ddc8263"),
    0x005BAC50: (0x005BB343, "e391fef18f38b0c3250e64664d17d54c153455b9f5ee2aff56a6c5a1f4982be2"),
    0x005BB350: (0x005BB376, "6e25cf9027b5f640da1e75f9ef3c35f0ec7116672001804e192878fc8e7c9c31"),
    0x005BB3C0: (0x005BB424, "58e934bc56c32efa2b5d7bb315394e870df2781e388e5be6424a9d8af49e0ecf"),
    0x005BB430: (0x005BB4B4, "8110fa5f84ef5d54df81bc6cbc91352761c56aa6ba53405e99865728564c7187"),
    0x005BB4C0: (0x005BB50C, "19c3e83beb3fd4ff951d4af2666fc8830e5822827e3f849462b24a14af4d9796"),
    0x005BB510: (0x005BB76B, "a99eac7ed8f800b3af589e53119c45bc19fb82b9fd79b61c3bdbf00fce3393e2"),
    0x005D09C0: (0x005D2AFA, "ce17d4c3a72abeb23360cb3e4dbe1fbe572e64488afb46981731b873104007e2"),
    0x005E3930: (0x005E3AA2, "91ba0e88300e52088d3373dadd5b25fb4e708123b14a35265a43a5a7bcbffeec"),
    0x005E43C0: (0x005E43F5, "374e4094163432f4227111f35894aa7be70d71395235318f80c957f9421deab6"),
}

MATERIALIZE_FUNCTIONS = (0x005BB3C0, 0x005BB430, 0x005BB4C0)


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def body_hash(start, end):
    return hashlib.sha256(ida_bytes.get_bytes(start, end - start) or b"").hexdigest()


def tagged_comment(summary):
    return "%s: %s" % (MARKER, summary)


def append_comment(existing, addition):
    existing = existing or ""
    if addition in existing:
        return existing, False
    return existing + ("\n" if existing else "") + addition, True


def is_safe_existing_name(name, desired):
    return not name or name == desired or bool(AUTO_NAME_PATTERN.match(name))


def patched_addresses():
    result = []

    def visitor(ea, file_position, original_value, patched_value):
        result.append(hex_ea(ea))
        return 0

    ida_bytes.visit_patched_bytes(0, ida_idaapi.BADADDR, visitor)
    return result


def abandon_database():
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")


def preflight():
    failures = []
    if patched_addresses():
        failures.append("database contains patched bytes")

    for ea, (desired_name, _) in sorted(FUNCTIONS.items()):
        expected_end, expected_hash = FUNCTION_BODIES[ea]
        function = ida_funcs.get_func(ea)
        if ea in MATERIALIZE_FUNCTIONS:
            if function and function.start_ea != ea:
                failures.append("materialization range overlaps function at %s" % hex_ea(ea))
                continue
            if function and function.end_ea != expected_end:
                failures.append("unexpected materialized function end at %s" % hex_ea(ea))
                continue
        elif not function or function.start_ea != ea or function.end_ea != expected_end:
            failures.append("unexpected function boundary at %s" % hex_ea(ea))
            continue
        if body_hash(ea, expected_end) != expected_hash:
            failures.append("function byte hash mismatch at %s" % hex_ea(ea))
        existing_name = ida_funcs.get_func_name(ea) if function else (idc.get_name(ea) or "")
        if not is_safe_existing_name(existing_name, desired_name):
            failures.append(
                "refusing to replace established name %s at %s" % (existing_name, hex_ea(ea))
            )
        collision = ida_name.get_name_ea(idc.BADADDR, desired_name)
        if collision not in (idc.BADADDR, ea):
            failures.append("name collision for %s at %s" % (desired_name, hex_ea(collision)))

    for ea, (desired_name, _) in sorted(GLOBALS.items()):
        if not ida_segment.getseg(ea):
            failures.append("unmapped global at %s" % hex_ea(ea))
            continue
        existing_name = idc.get_name(ea) or ""
        if not is_safe_existing_name(existing_name, desired_name):
            failures.append(
                "refusing to replace established global name %s at %s"
                % (existing_name, hex_ea(ea))
            )
        collision = ida_name.get_name_ea(idc.BADADDR, desired_name)
        if collision not in (idc.BADADDR, ea):
            failures.append("global name collision for %s at %s" % (desired_name, hex_ea(collision)))
    return failures


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected JSON report path")
    report_path = os.path.abspath(idc.ARGV[1])
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    ida_auto.auto_wait()

    input_path = ida_nalt.get_input_file_path()
    input_sha256 = sha256_file(input_path)
    if input_sha256 != EXPECTED_SHA256:
        raise RuntimeError("RF.exe hash mismatch: %s" % input_sha256)

    preflight_failures = preflight()
    if preflight_failures:
        raise RuntimeError("General-gap preflight failed: " + "; ".join(preflight_failures))

    report = {
        "database": idc.get_idb_path(),
        "database_saved": False,
        "input_path": input_path,
        "input_sha256": input_sha256,
        "marker": MARKER,
        "functions": [],
        "globals": [],
        "materialized_function_count": 0,
        "patched_bytes_before": patched_addresses(),
    }

    for ea in MATERIALIZE_FUNCTIONS:
        if not ida_funcs.get_func(ea):
            expected_end = FUNCTION_BODIES[ea][0]
            if not ida_funcs.add_func(ea, expected_end):
                raise RuntimeError("Failed to materialize function at %s" % hex_ea(ea))
            report["materialized_function_count"] += 1

    for ea, (desired_name, summary) in sorted(FUNCTIONS.items()):
        expected_end = FUNCTION_BODIES[ea][0]
        function = ida_funcs.get_func(ea)
        if not function or function.start_ea != ea or function.end_ea != expected_end:
            raise RuntimeError("Function boundary changed during apply at %s" % hex_ea(ea))
        before_name = ida_funcs.get_func_name(ea)
        if before_name != desired_name and not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name function at %s" % hex_ea(ea))
        addition = tagged_comment(summary)
        before_comment = ida_funcs.get_func_cmt(function, True) or ""
        after_comment, changed = append_comment(before_comment, addition)
        if changed and not ida_funcs.set_func_cmt(function, after_comment, True):
            raise RuntimeError("Failed to comment function at %s" % hex_ea(ea))
        actual_comment = ida_funcs.get_func_cmt(function, True) or ""
        actual_name = ida_funcs.get_func_name(ea)
        verified = (
            actual_name == desired_name
            and addition in actual_comment
            and body_hash(ea, expected_end) == FUNCTION_BODIES[ea][1]
        )
        report["functions"].append({
            "address": hex_ea(ea),
            "end": hex_ea(expected_end),
            "before_name": before_name,
            "name": actual_name,
            "comment_appended": changed,
            "verified": verified,
        })

    for ea, (desired_name, summary) in sorted(GLOBALS.items()):
        before_name = idc.get_name(ea) or ""
        if before_name != desired_name and not ida_name.set_name(ea, desired_name, ida_name.SN_FORCE):
            raise RuntimeError("Failed to name global at %s" % hex_ea(ea))
        addition = tagged_comment(summary)
        before_comment = ida_bytes.get_cmt(ea, True) or ""
        after_comment, changed = append_comment(before_comment, addition)
        if changed and not ida_bytes.set_cmt(ea, after_comment, True):
            raise RuntimeError("Failed to comment global at %s" % hex_ea(ea))
        actual_comment = ida_bytes.get_cmt(ea, True) or ""
        actual_name = idc.get_name(ea) or ""
        report["globals"].append({
            "address": hex_ea(ea),
            "before_name": before_name,
            "name": actual_name,
            "comment_appended": changed,
            "verified": actual_name == desired_name and addition in actual_comment,
        })

    failures = [
        entry
        for section in ("functions", "globals")
        for entry in report[section]
        if not entry["verified"]
    ]
    report["patched_bytes_after"] = patched_addresses()
    if report["patched_bytes_after"]:
        failures.append({"patched_bytes": report["patched_bytes_after"]})
    report["failure_count"] = len(failures)
    if failures:
        raise RuntimeError("General-gap readback verification failed")

    if not ida_loader.save_database():
        raise RuntimeError("IDA failed to save RF.i64")
    report["database_saved"] = True
    with open(report_path, "w", encoding="utf-8") as destination:
        json.dump(report, destination, indent=2, sort_keys=True)
        destination.write("\n")
    print(
        "UNREALRED_GENERAL_GAP_ANNOTATIONS functions=%d globals=%d materialized=%d failures=0"
        % (len(report["functions"]), len(report["globals"]), report["materialized_function_count"])
    )


try:
    main()
    abandon_database()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    abandon_database()
    idc.qexit(1)
