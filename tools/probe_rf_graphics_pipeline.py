#!/usr/bin/env python3

import argparse
import hashlib
import json
import os
import struct


EXPECTED_RF_SHA256 = "f4d0df8ad062f99fd3fb4c858c66c4107e3629800d357499727af332142ea9f9"


GRAPHICS_STRINGS = {
    "fog_enabled": "Fogging enabled",
    "gamma_brightness": "Gamma/brightness",
    "dynamic_lighting": "Dynamic lighting",
    "shadows": "Shadows",
    "texture_modulate": "Texture blending mode = Modulate",
    "metal_detail_map": "metal_detailmap01.tga",
    "ground_detail_map": "ground_detailmap01.tga",
    "trilinear_enabled": "Trilinear filtering enabled.",
    "detail_textures_enabled": "Detail textures enabled.",
    "trilinear_disabled": "Trilinear filtering disabled.",
    "detail_textures_disabled": "Detail textures disabled.",
    "projected_shadow_texture": "shadow01.tga",
}


GRAPHICS_GLOBALS = {
    "fog_enabled_state": 0x0187CCF0,
    "fog_red": 0x0187CCF1,
    "fog_green": 0x0187CCF2,
    "fog_blue": 0x0187CCF3,
    "fog_start_distance": 0x0187CCF8,
    "fog_end_distance": 0x0187CCFC,
    "vertex_uses_renderer_rgb_modulation": 0x00664A3C,
    "vertex_uses_renderer_alpha_modulation": 0x00664A3D,
    "projected_shadows_enabled": 0x00663AD0,
    "projected_shadow_texture_handle": 0x00663AD4,
    "light_gradient_map_handle": 0x00664A04,
    "metal_detail_map_handle": 0x00664A08,
    "ground_detail_map_handle": 0x00664A0C,
    "detail_textures_enabled": 0x00664A3E,
    "active_dynamic_light_count": 0x00D035E8,
    "ground_detail_dual_stage_render_mode": 0x0187CC6C,
    "ground_detail_second_stage_compatibility_flag": 0x01DAEDAC,
    "multitexture_capability_enabled": 0x01DAEDF4,
    "trilinear_filtering_enabled": 0x01E014E7,
}


FIXED_CODE_SLICES = {
    "fog_frontend_state_commit": {
        "address": 0x005732E0,
        "size": 0xB0,
        "description": (
            "Store fog enable/RGB/start/end state; accept ranges only when enabled, "
            "start is positive, and end exceeds start"
        ),
    },
    "fog_d3d8_linear_state": {
        "address": 0x005C4330,
        "size": 0x1BD,
        "description": (
            "Set D3DRS_FOGTABLEMODE and D3DRS_FOGVERTEXMODE to D3DFOG_LINEAR, "
            "then set D3DRS_FOGCOLOR, D3DRS_FOGSTART, and D3DRS_FOGEND; disable "
            "both modes and D3DRS_RANGEFOGENABLE when fog is off"
        ),
    },
    "trilinear_stage0_mipfilter_linear": {
        "address": 0x005D087A,
        "size": 8,
        "description": "SetTextureStageState(stage 0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR)",
    },
    "trilinear_stage0_mipfilter_point": {
        "address": 0x005D08A8,
        "size": 8,
        "description": "SetTextureStageState(stage 0, D3DTSS_MIPFILTER, D3DTEXF_POINT)",
    },
    "detail_stage1_mipfilter_linear": {
        "address": 0x005D0911,
        "size": 8,
        "description": "SetTextureStageState(stage 1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR)",
    },
    "detail_stage1_lod_bias_negative_1_5": {
        "address": 0x005D092E,
        "size": 40,
        "description": "Load -1.5 and set stage 1 D3DTSS_MIPMAPLODBIAS",
    },
    "detail_stage1_mipfilter_none": {
        "address": 0x005D0966,
        "size": 8,
        "description": "SetTextureStageState(stage 1, D3DTSS_MIPFILTER, D3DTEXF_NONE)",
    },
    "ground_detail_stage1_binding": {
        "address": 0x005E9A98,
        "size": 35,
        "description": "Bind ground_detailmap01.tga through texture stage 1",
    },
    "ground_detail_multitexture_capability": {
        "address": 0x005C35E8,
        "size": 0x1B,
        "description": (
            "Require at least two texture blend stages and two simultaneous textures "
            "before enabling the multitexture capability byte"
        ),
    },
    "ground_detail_second_stage_device_gate": {
        "address": 0x005C31DB,
        "size": 0x86,
        "description": (
            "Populate the device-specific compatibility byte used by the ground-detail "
            "second-stage gate"
        ),
    },
    "ground_detail_activation_gate": {
        "address": 0x005E9A11,
        "size": 0x23,
        "description": (
            "Require active dynamic lights, multitexturing, and the device compatibility "
            "byte before selecting the dual-stage ground-detail path"
        ),
    },
    "ground_detail_dynamic_light_cap": {
        "address": 0x005E9ABB,
        "size": 0x21,
        "description": "Cap the ground-detail dynamic-light accumulation pass at 32 lights",
    },
    "ground_detail_dual_stage_mode_constructor": {
        "address": 0x0062E1E0,
        "size": 0x1B,
        "description": (
            "Construct packed render mode 0x06110C4B from fields [11, 2, 3, 2, 1, 3]"
        ),
    },
    "ground_detail_dual_stage_texture_state": {
        "address": 0x005D219F,
        "size": 0x26F,
        "description": (
            "Configure stage 0 as clamped light-gradient modulation and stage 1 as "
            "wrapped MODULATE2X ground detail with preserved alpha"
        ),
    },
    "ground_detail_additive_blend": {
        "address": 0x005D2515,
        "size": 0x4F,
        "description": (
            "Enable alpha blending with D3DBLEND_SRCALPHA and D3DBLEND_ONE"
        ),
    },
    "ground_detail_depth_test_no_write": {
        "address": 0x005D276C,
        "size": 0xA1,
        "description": (
            "Disable alpha test, enable RF's Z/W depth test, and disable depth writes"
        ),
    },
    "ground_detail_fog_disabled": {
        "address": 0x005D2AD4,
        "size": 0x22,
        "description": "Disable D3DRS_FOGENABLE for the dynamic-light accumulation pass",
    },
    "generic_d3d8_blend_selector": {
        "address": 0x005D248D,
        "size": 0x271,
        "description": (
            "Select one of eight fixed-function D3D8 alpha-blend state combinations; "
            "the upstream source face/flag mapping is not yet identified"
        ),
    },
    "generic_d3d8_depth_alpha_selector": {
        "address": 0x005D2704,
        "size": 0x376,
        "description": (
            "Select one of six D3D8 alpha-test/Z-enable/Z-write combinations; selector "
            "5 is alpha cutout with D3DCMP_GREATER and reference 7"
        ),
    },
    "vertex_color_alpha_modulation_selectors": {
        "address": 0x005D2414,
        "size": 0x73,
        "description": (
            "Select whether emitted vertices use the renderer RGB and alpha modulation "
            "bytes or opaque white"
        ),
    },
    "vertex_color_alpha_packet_build": {
        "address": 0x005D2F90,
        "size": 0xBC,
        "description": (
            "Build a packed ARGB vertex color from renderer modulation RGB/alpha when "
            "their selectors are enabled, otherwise use 255 for each disabled component"
        ),
    },
    "ground_detail_uv_scale_clipped": {
        "address": 0x005EA3E1,
        "size": 0x63,
        "description": (
            "Multiply stored surface U and V by 4.0 before near-plane polygon clipping"
        ),
    },
    "ground_detail_uv_scale_unclipped": {
        "address": 0x005EA82A,
        "size": 0x63,
        "description": "Multiply stored surface U and V by 4.0 for the unclipped path",
    },
    "projected_shadow_texture_load": {
        "address": 0x005137F3,
        "size": 22,
        "description": "Load shadow01.tga and reset the projected-shadow work counter",
    },
    "projected_shadow_enable_gate": {
        "address": 0x005138EE,
        "size": 16,
        "description": "Skip projected-shadow entity traversal when the shadow option is disabled",
    },
    "projected_shadow_work_cap": {
        "address": 0x00512FF4,
        "size": 29,
        "description": "Reject projected-shadow recursion at eight active work entries",
    },
    "projected_shadow_projection_volume_extents": {
        "address": 0x005130C0,
        "size": 0x68,
        "description": (
            "Expand the projector volume 3.0 radii above and 2.5 radii below "
            "the source entity root"
        ),
    },
    "projected_shadow_view_distance_fade": {
        "address": 0x00513830,
        "size": 0xB0,
        "description": (
            "Keep alpha at 1.0 below 7.5 RF units, fade linearly to zero at "
            "13.0 units, and reject farther projectors"
        ),
    },
    "projected_shadow_textured_vertex_packet": {
        "address": 0x0051299C,
        "size": 25,
        "description": "Queue shadow polygons with packet flags 0x0D (UV, vertex RGB, vertex alpha)",
    },
    "projected_shadow_white_rgb_alpha_scale": {
        "address": 0x00512736,
        "size": 0x7A,
        "description": (
            "Set projected-shadow vertex RGB to 255 and convert normalized vertex alpha "
            "with the 255.0 scale constant"
        ),
    },
}


FIXED_NUMERIC_CONSTANTS = {
    "detail_stage1_mipmap_lod_bias": {
        "address": 0x00646D04,
        "format": "<f",
        "description": "Stage-1 detail-texture mip LOD bias",
    },
    "ground_detail_uv_scale": {
        "address": 0x00631010,
        "format": "<d",
        "description": "Multiplier applied to both stored surface UV coordinates",
    },
    "projected_shadow_vertex_alpha_scale": {
        "address": 0x00631758,
        "format": "<d",
        "description": "Scale used to convert normalized projected-shadow alpha to a byte",
    },
    "projected_shadow_volume_upper_extent_radii": {
        "address": 0x00631028,
        "format": "<d",
        "description": "Projector-volume extent above the source entity root, in source radii",
    },
    "projected_shadow_volume_lower_extent_radii": {
        "address": 0x00631150,
        "format": "<d",
        "description": "Projector-volume extent below the source entity root, in source radii",
    },
    "projected_shadow_fade_end_distance_units": {
        "address": 0x00663ADC,
        "format": "<f",
        "description": "View distance at or beyond which the projected shadow is rejected",
    },
    "projected_shadow_fade_start_distance_units": {
        "address": 0x00663AE0,
        "format": "<f",
        "description": "View distance below which projected-shadow alpha remains 1.0",
    },
    "projected_shadow_fade_start_distance_units_copy": {
        "address": 0x00663AE4,
        "format": "<f",
        "description": "Second 7.5-unit constant used by the projected-shadow fade path",
    },
}


def hex_address(value):
    return f"0x{value:08X}"


def parse_pe_sections(data):
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_offset : pe_offset + 4] != b"PE\0\0":
        raise ValueError("Input is not a PE executable.")

    section_count = struct.unpack_from("<H", data, pe_offset + 6)[0]
    optional_header_size = struct.unpack_from("<H", data, pe_offset + 20)[0]
    optional_header_offset = pe_offset + 24
    optional_magic = struct.unpack_from("<H", data, optional_header_offset)[0]
    if optional_magic != 0x10B:
        raise ValueError("Expected a 32-bit PE optional header.")

    image_base = struct.unpack_from("<I", data, optional_header_offset + 28)[0]
    section_table_offset = optional_header_offset + optional_header_size
    sections = []
    for section_index in range(section_count):
        offset = section_table_offset + section_index * 40
        name = data[offset : offset + 8].rstrip(b"\0").decode("ascii", errors="replace")
        virtual_size, virtual_address, raw_size, raw_offset = struct.unpack_from(
            "<IIII", data, offset + 8
        )
        sections.append(
            {
                "name": name,
                "virtual_size": virtual_size,
                "virtual_address": virtual_address,
                "raw_size": raw_size,
                "raw_offset": raw_offset,
            }
        )
    return image_base, sections


def raw_offset_to_va(raw_offset, image_base, sections):
    for section in sections:
        start = section["raw_offset"]
        end = start + section["raw_size"]
        if start <= raw_offset < end:
            return image_base + section["virtual_address"] + raw_offset - start
    raise ValueError(f"Raw offset 0x{raw_offset:X} does not belong to a PE section.")


def va_to_raw_offset(virtual_address, image_base, sections):
    relative_address = virtual_address - image_base
    for section in sections:
        start = section["virtual_address"]
        end = start + max(section["virtual_size"], section["raw_size"])
        if start <= relative_address < end:
            return section["raw_offset"] + relative_address - start
    raise ValueError(f"Virtual address 0x{virtual_address:X} does not belong to a PE section.")


def read_initial_pe_byte(data, virtual_address, image_base, sections):
    relative_address = virtual_address - image_base
    for section in sections:
        section_start = section["virtual_address"]
        delta = relative_address - section_start
        if 0 <= delta < section["virtual_size"]:
            if delta < section["raw_size"]:
                return data[section["raw_offset"] + delta], "file"
            return 0, "pe_zero_fill"
    raise ValueError(f"Virtual address 0x{virtual_address:X} does not belong to a PE section.")


def find_all(data, needle, start, end):
    matches = []
    cursor = start
    while cursor < end:
        match = data.find(needle, cursor, end)
        if match < 0:
            break
        matches.append(match)
        cursor = match + 1
    return matches


def find_nearest_frame_prologue(data, xref_raw_offset, text_section):
    search_start = max(text_section["raw_offset"], xref_raw_offset - 0x4000)
    prologue_offset = data.rfind(b"\x55\x8B\xEC", search_start, xref_raw_offset + 1)
    return prologue_offset if prologue_offset >= search_start else None


def build_report(exe_path):
    with open(exe_path, "rb") as exe_file:
        data = exe_file.read()

    executable_hash = hashlib.sha256(data).hexdigest()
    if executable_hash != EXPECTED_RF_SHA256:
        raise ValueError(
            "The fixed graphics addresses apply only to the known RF.exe build "
            f"({EXPECTED_RF_SHA256}); input hash was {executable_hash}."
        )

    image_base, sections = parse_pe_sections(data)
    text_section = next(section for section in sections if section["name"] == ".text")
    text_start = text_section["raw_offset"]
    text_end = text_start + text_section["raw_size"]

    evidence = {}
    for label, text in GRAPHICS_STRINGS.items():
        encoded = text.encode("ascii")
        string_offsets = find_all(data, encoded, 0, len(data))
        entries = []
        for string_offset in string_offsets:
            string_va = raw_offset_to_va(string_offset, image_base, sections)
            xref_offsets = find_all(
                data,
                struct.pack("<I", string_va),
                text_start,
                text_end,
            )
            xrefs = []
            for xref_offset in xref_offsets:
                xref_va = raw_offset_to_va(xref_offset, image_base, sections)
                prologue_offset = find_nearest_frame_prologue(data, xref_offset, text_section)
                xrefs.append(
                    {
                        "instruction": hex_address(xref_va),
                        "nearest_frame_function": (
                            hex_address(raw_offset_to_va(prologue_offset, image_base, sections))
                            if prologue_offset is not None
                            else None
                        ),
                    }
                )
            entries.append(
                {
                    "file_offset": hex_address(string_offset),
                    "virtual_address": hex_address(string_va),
                    "code_references": xrefs,
                }
            )
        evidence[label] = {"text": text, "locations": entries}

    global_evidence = {}
    for label, virtual_address in GRAPHICS_GLOBALS.items():
        initial_byte, initial_storage = read_initial_pe_byte(
            data, virtual_address, image_base, sections
        )
        xref_offsets = find_all(
            data,
            struct.pack("<I", virtual_address),
            text_start,
            text_end,
        )
        global_evidence[label] = {
            "virtual_address": hex_address(virtual_address),
            "initial_byte": initial_byte,
            "initial_storage": initial_storage,
            "code_references": [
                hex_address(raw_offset_to_va(xref_offset, image_base, sections))
                for xref_offset in xref_offsets
            ],
        }

    code_slices = {}
    for label, definition in FIXED_CODE_SLICES.items():
        virtual_address = definition["address"]
        raw_offset = va_to_raw_offset(virtual_address, image_base, sections)
        slice_bytes = data[raw_offset : raw_offset + definition["size"]]
        code_slices[label] = {
            "virtual_address": hex_address(virtual_address),
            "size": definition["size"],
            "description": definition["description"],
            "bytes": slice_bytes.hex(" "),
        }

    decoded_constants = {}
    for label, definition in FIXED_NUMERIC_CONSTANTS.items():
        virtual_address = definition["address"]
        raw_offset = va_to_raw_offset(virtual_address, image_base, sections)
        value = struct.unpack_from(definition["format"], data, raw_offset)[0]
        decoded_constants[label] = {
            "virtual_address": hex_address(virtual_address),
            "value": value,
            "description": definition["description"],
        }

    decoded_constants.update(
        {
            "ground_detail_active_light_cap": {
                "value": 32,
                "scope": "dynamic-light accumulation pass",
            },
            "fog_d3d8_render_states": {
                "enabled": {
                    "D3DRS_FOGTABLEMODE": "D3DFOG_LINEAR (3)",
                    "D3DRS_FOGVERTEXMODE": "D3DFOG_LINEAR (3)",
                    "D3DRS_FOGCOLOR": "ARGB(255, red, green, blue)",
                    "D3DRS_FOGSTART": "decoded fog start distance",
                    "D3DRS_FOGEND": "decoded fog end distance",
                },
                "disabled": {
                    "D3DRS_FOGTABLEMODE": "D3DFOG_NONE (0)",
                    "D3DRS_FOGVERTEXMODE": "D3DFOG_NONE (0)",
                    "D3DRS_RANGEFOGENABLE": 0,
                },
            },
            "ground_detail_dual_stage_render_mode": {
                "virtual_address": "0x0187CC6C",
                "packed_value": "0x06110C4B",
                "packed_fields": [11, 2, 3, 2, 1, 3],
            },
            "ground_detail_stage0_color": {
                "operation": "D3DTOP_MODULATE",
                "argument_1": "D3DTA_TEXTURE",
                "argument_2": "D3DTA_DIFFUSE",
                "address_u": "D3DTADDRESS_CLAMP",
                "address_v": "D3DTADDRESS_CLAMP",
                "min_filter": "D3DTEXF_LINEAR",
                "mag_filter": "D3DTEXF_LINEAR",
                "texture_coordinate_index": 0,
            },
            "ground_detail_stage1_color": {
                "operation": "D3DTOP_MODULATE2X",
                "argument_1": "D3DTA_TEXTURE",
                "argument_2": "D3DTA_CURRENT",
                "alpha_operation": "D3DTOP_SELECTARG1",
                "alpha_argument_1": "D3DTA_CURRENT",
                "address_u": "D3DTADDRESS_WRAP",
                "address_v": "D3DTADDRESS_WRAP",
                "min_filter": "D3DTEXF_LINEAR",
                "mag_filter": "D3DTEXF_LINEAR",
                "mip_filter": "D3DTEXF_LINEAR",
                "texture_coordinate_index": 1,
            },
            "ground_detail_accumulation_blend": {
                "alpha_blend_enabled": True,
                "source": "D3DBLEND_SRCALPHA",
                "destination": "D3DBLEND_ONE",
                "depth_test_enabled": True,
                "depth_write_enabled": False,
                "fog_enabled": False,
            },
            "generic_d3d8_blend_selector": {
                "selector_0": "D3DRS_ALPHABLENDENABLE = FALSE",
                "selector_1": "TRUE; D3DBLEND_ONE, D3DBLEND_ONE",
                "selector_2_and_4": "TRUE; D3DBLEND_SRCALPHA, D3DBLEND_ONE",
                "selector_3": (
                    "TRUE; device bit 0x10 selects SRCALPHA/INVSRCALPHA, otherwise "
                    "uses D3DBLEND_BOTHSRCALPHA"
                ),
                "selector_5": (
                    "device bit 0x100 selects TRUE; D3DBLEND_DESTCOLOR, D3DBLEND_ONE; "
                    "otherwise leaves the prior blend state unchanged"
                ),
                "selector_6": "TRUE; D3DBLEND_INVDESTCOLOR, D3DBLEND_ONE",
                "selector_7": "TRUE; D3DBLEND_DESTCOLOR, D3DBLEND_SRCCOLOR",
            },
            "generic_d3d8_depth_alpha_selector": {
                "selector_0": "alpha test off; Z disabled; Z writes off",
                "selector_1": "alpha test off; renderer Z/W convention; Z writes off",
                "selector_2": "alpha test off; renderer Z/W convention; Z writes off; ZFUNC=EQUAL",
                "selector_3": "alpha test off; Z disabled; Z writes on",
                "selector_4": "alpha test off; renderer Z/W convention; Z writes on",
                "selector_5": (
                    "renderer Z/W convention; Z writes on; alpha test on; "
                    "D3DRS_ALPHAFUNC=D3DCMP_GREATER (16); D3DRS_ALPHAREF=7"
                ),
            },
            "vertex_color_alpha_modulation_selectors": {
                "rgb_selector": {
                    "enabled_indices": [0, 2, 3, 4],
                    "disabled_index": 1,
                    "enabled_source": "renderer RGB bytes at 0x0187CCE4..0x0187CCE6",
                    "disabled_source": "255, 255, 255",
                },
                "alpha_selector": {
                    "enabled_indices": [0, 1, 3],
                    "disabled_index": 2,
                    "enabled_source": "renderer alpha byte at 0x0187CCE7",
                    "disabled_source": 255,
                },
            },
            "projected_shadow_vertex_packet_flags": {
                "value": 0x0D,
                "texture_uv": True,
                "vertex_rgb": True,
                "vertex_alpha": True,
            },
            "projected_shadow_work_entry_cap": {
                "value": 8,
                "counter_virtual_address": "0x00928410",
            },
            "projected_shadow_vertex_rgb": {
                "red": 255,
                "green": 255,
                "blue": 255,
            },
            "projected_shadow_view_fade": {
                "full_alpha_below_units": 7.5,
                "linear_fade_end_units": 13.0,
                "linear_fade_range_units": 5.5,
            },
            "projected_shadow_projection_extents": {
                "above_entity_root_radii": 3.0,
                "below_entity_root_radii": 2.5,
            },
        }
    )

    return {
        "input_file": os.path.abspath(exe_path),
        "sha256": executable_hash,
        "file_size": len(data),
        "image_base": hex_address(image_base),
        "sections": [
            {
                "name": section["name"],
                "virtual_address": hex_address(image_base + section["virtual_address"]),
                "virtual_size": hex_address(section["virtual_size"]),
                "raw_offset": hex_address(section["raw_offset"]),
                "raw_size": hex_address(section["raw_size"]),
            }
            for section in sections
        ],
        "graphics_string_evidence": evidence,
        "graphics_global_evidence": global_evidence,
        "graphics_code_slices": code_slices,
        "decoded_constants": decoded_constants,
    }


def main():
    parser = argparse.ArgumentParser(
        description="Recover deterministic RF.exe graphics-pipeline string and code-xref evidence."
    )
    parser.add_argument("--exe", required=True, help="Path to RF.exe")
    parser.add_argument("--output", required=True, help="JSON report path")
    args = parser.parse_args()

    report = build_report(args.exe)
    output_directory = os.path.dirname(os.path.abspath(args.output))
    os.makedirs(output_directory, exist_ok=True)
    with open(args.output, "w", encoding="utf-8") as report_file:
        json.dump(report, report_file, indent=2, sort_keys=True)
        report_file.write("\n")

    print(
        "UNREALRED_RF_GRAPHICS_PROBE "
        f"sha256={report['sha256']} "
        f"strings={len(report['graphics_string_evidence'])} "
        f"globals={len(report['graphics_global_evidence'])} "
        f"slices={len(report['graphics_code_slices'])}"
    )


if __name__ == "__main__":
    main()
