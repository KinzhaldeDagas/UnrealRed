import collections
import hashlib
import json
import os
from pathlib import Path
import struct
import traceback

import ida_auto
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_lines
import ida_loader
import ida_nalt
import idautils
import idc


TARGETS = {
    "rfa_rotation_track_sample": 0x005BA660,
    "rfa_rotation_segment_ease": 0x005BA870,
    "packed_quaternion_interpolate": 0x00584060,
}

CONSTANTS = {
    "zero": 0x00630FF8,
    "one": 0x00631018,
    "two": 0x00631140,
}

RFA_SIGNATURE = 0x46564D56
SUPPORTED_RFA_VERSIONS = {7, 8}
RFA_HEADER = struct.Struct("<IIff7I4f3f")
RFA_ROTATION_KEY = struct.Struct("<I4hbbH")


def hex_ea(ea):
    return "0x%08X" % ea


def clean_line(value):
    return ida_lines.tag_remove(value or "")


def decompile(function_ea):
    try:
        result = ida_hexrays.decompile(function_ea)
        return str(result)[:300000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(function_ea):
    function = ida_funcs.get_func(function_ea)
    if not function:
        return None

    callers = []
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        callers.append(
            {
                "call_site": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea) if caller else None,
                "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else None,
            }
        )

    callees = []
    for item_ea in idautils.FuncItems(function.start_ea):
        if idc.print_insn_mnem(item_ea).lower() != "call":
            continue
        target_ea = idc.get_operand_value(item_ea, 0)
        target = ida_funcs.get_func(target_ea)
        callees.append(
            {
                "call_site": hex_ea(item_ea),
                "function_start": hex_ea(target.start_ea) if target else hex_ea(target_ea),
                "function_name": ida_funcs.get_func_name(target.start_ea) if target else None,
            }
        )

    return {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": callers,
        "callees": callees,
        "pseudocode": decompile(function.start_ea),
        "disassembly": [
            {
                "address": hex_ea(item_ea),
                "bytes": (ida_bytes.get_bytes(item_ea, ida_bytes.get_item_size(item_ea)) or b"").hex(),
                "text": clean_line(idc.generate_disasm_line(item_ea, 0)),
            }
            for item_ea in idautils.FuncItems(function.start_ea)
        ],
    }


def read_double(address):
    raw = ida_bytes.get_bytes(address, 8)
    if raw is None or len(raw) != 8:
        raise RuntimeError("Unable to read double at %s" % hex_ea(address))
    return struct.unpack("<d", raw)[0]


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        while True:
            chunk = source.read(1024 * 1024)
            if not chunk:
                break
            digest.update(chunk)
    return digest.hexdigest()


def track_boundary(file_size, bone_offsets, track_index, morph_vertices_offset, morph_keyframes_offset):
    candidates = [file_size]
    if track_index + 1 < len(bone_offsets):
        candidates.append(bone_offsets[track_index + 1])
    if morph_vertices_offset > bone_offsets[track_index]:
        candidates.append(morph_vertices_offset)
    if morph_keyframes_offset > bone_offsets[track_index]:
        candidates.append(morph_keyframes_offset)
    return min(candidates)


def scan_rfa_corpus(corpus_root):
    value_counts = {
        "ease_in_raw": collections.Counter(),
        "ease_out_raw": collections.Counter(),
        "reserved_word": collections.Counter(),
    }
    affected_files = []
    affected_segments = []
    parse_errors = []
    total_tracks = 0
    total_rotation_keys = 0

    paths = sorted(Path(corpus_root).glob("*.rfa"), key=lambda path: path.name.casefold())
    for path in paths:
        try:
            data = path.read_bytes()
            if len(data) < RFA_HEADER.size + 8:
                raise ValueError("payload is shorter than the 80-byte fixed header and section offsets")

            header = RFA_HEADER.unpack_from(data, 0)
            signature = header[0]
            version = header[1]
            bone_count = header[6]
            if signature != RFA_SIGNATURE:
                raise ValueError("signature is 0x%08X" % signature)
            if version not in SUPPORTED_RFA_VERSIONS:
                raise ValueError("unsupported version %d" % version)

            morph_vertices_offset, morph_keyframes_offset = struct.unpack_from("<II", data, RFA_HEADER.size)
            bone_table_offset = RFA_HEADER.size + 8
            bone_table_size = bone_count * 4
            if bone_table_offset + bone_table_size > len(data):
                raise ValueError("bone-offset table exceeds payload")
            bone_offsets = struct.unpack_from("<%dI" % bone_count, data, bone_table_offset) if bone_count else ()

            file_hits = []
            for track_index, track_offset in enumerate(bone_offsets):
                total_tracks += 1
                if track_offset + 8 > len(data):
                    raise ValueError("track %d header exceeds payload" % track_index)
                _blend_weight, rotation_count, position_count = struct.unpack_from("<fHH", data, track_offset)
                cursor = track_offset + 8
                keys = []
                for key_index in range(rotation_count):
                    if cursor + RFA_ROTATION_KEY.size > len(data):
                        raise ValueError("track %d rotation key %d exceeds payload" % (track_index, key_index))
                    raw_key = RFA_ROTATION_KEY.unpack_from(data, cursor)
                    time_ticks = raw_key[0]
                    ease_in_raw = raw_key[5]
                    ease_out_raw = raw_key[6]
                    reserved_word = raw_key[7]
                    keys.append((time_ticks, ease_in_raw, ease_out_raw, reserved_word))
                    value_counts["ease_in_raw"][ease_in_raw] += 1
                    value_counts["ease_out_raw"][ease_out_raw] += 1
                    value_counts["reserved_word"][reserved_word] += 1
                    total_rotation_keys += 1
                    if ease_in_raw or ease_out_raw or reserved_word:
                        file_hits.append(
                            {
                                "track": track_index,
                                "key": key_index,
                                "time_ticks": time_ticks,
                                "ease_in_raw": ease_in_raw,
                                "ease_out_raw": ease_out_raw,
                                "reserved_word": reserved_word,
                            }
                        )
                    cursor += RFA_ROTATION_KEY.size

                cursor += position_count * 40
                expected_boundary = track_boundary(
                    len(data),
                    bone_offsets,
                    track_index,
                    morph_vertices_offset,
                    morph_keyframes_offset,
                )
                if cursor != expected_boundary:
                    raise ValueError(
                        "track %d decoded end %d differs from structural boundary %d"
                        % (track_index, cursor, expected_boundary)
                    )

                for segment_index in range(max(len(keys) - 1, 0)):
                    current_key = keys[segment_index]
                    next_key = keys[segment_index + 1]
                    current_ease_out_raw = current_key[2]
                    next_ease_in_raw = next_key[1]
                    if current_ease_out_raw or next_ease_in_raw:
                        affected_segments.append(
                            {
                                "file": path.name,
                                "track": track_index,
                                "segment": segment_index,
                                "start_tick": current_key[0],
                                "end_tick": next_key[0],
                                "current_ease_out_raw": current_ease_out_raw,
                                "next_ease_in_raw": next_ease_in_raw,
                            }
                        )

            if file_hits:
                affected_files.append({"file": path.name, "keys": file_hits})
        except Exception as error:
            parse_errors.append({"file": path.name, "error": str(error)})

    return {
        "root": str(Path(corpus_root).resolve()),
        "file_count": len(paths),
        "parsed_file_count": len(paths) - len(parse_errors),
        "parse_errors": parse_errors,
        "track_count": total_tracks,
        "rotation_key_count": total_rotation_keys,
        "value_counts": {
            name: {str(value): count for value, count in sorted(counter.items())}
            for name, counter in value_counts.items()
        },
        "nonzero_control_key_count": sum(
            1
            for file_record in affected_files
            for key in file_record["keys"]
            if key["ease_in_raw"] or key["ease_out_raw"]
        ),
        "nonzero_reserved_word_key_count": sum(
            1
            for file_record in affected_files
            for key in file_record["keys"]
            if key["reserved_word"]
        ),
        "affected_file_count": len(affected_files),
        "affected_segment_count": len(affected_segments),
        "affected_files": affected_files,
        "affected_segments": affected_segments,
    }


def main():
    if len(idc.ARGV) < 3:
        raise RuntimeError("Expected report path and extracted motions.vpp directory")

    output_path = os.path.abspath(idc.ARGV[1])
    corpus_root = os.path.abspath(idc.ARGV[2])
    os.makedirs(os.path.dirname(output_path), exist_ok=True)

    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()
    # Mark this session temporary so qexit removes the unpacked sidecars
    # without repacking or replacing the source i64.
    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)

    idb_path = idc.get_idb_path()
    report = {
        "probe_kind": "read_only_rfa_rotation_easing",
        "idb_path": idb_path,
        "idb_sha256": sha256_file(idb_path),
        "input_path": ida_nalt.get_input_file_path(),
        "input_md5": ida_nalt.retrieve_input_file_md5().hex(),
        "targets": {name: function_record(ea) for name, ea in TARGETS.items()},
        "constants": {
            name: {"address": hex_ea(address), "double": read_double(address)}
            for name, address in CONSTANTS.items()
        },
        "verified_layout": {
            "header_bone_offset_table": "+0x50 + 4 * bone_index",
            "track_rotation_key_count": "+0x04 signed 16-bit",
            "track_rotation_keys": "+0x08",
            "rotation_key_stride": "0x10",
            "rotation_key_time": "+0x00 uint32 ticks",
            "rotation_key_packed_quaternion": "+0x04 four signed int16 components",
            "rotation_key_ease_in": "+0x0C signed int8; consumed from the next key",
            "rotation_key_ease_out": "+0x0D signed int8; consumed from the current key",
            "rotation_key_reserved": "+0x0E uint16; not read by the retail rotation sampler",
        },
        "verified_control_flow": {
            "ease_call_site": "0x005BA80B",
            "packed_quaternion_interpolation_call_site": "0x005BA845",
            "control_scale": "signed_raw / 127.0",
            "arguments": "ease(linear_alpha, current_key.ease_out, next_key.ease_in)",
        },
        "verified_piecewise_formula": {
            "inputs": "t=linear segment alpha, o=current ease_out/127, i=next ease_in/127",
            "early_return": "if t == 0 or t == 1 or o + i == 0: return t",
            "normalization": "if o + i > 1: divide o and i by o + i",
            "scale": "s = 1 / (2 - o - i)",
            "ease_out_region": "if t < o: return s * t * t / o",
            "linear_region": "if o <= t < 1 - i: return s * (2 * t - o)",
            "ease_in_region": "if t >= 1 - i: return 1 - s * (1 - t) * (1 - t) / i",
        },
        "corpus": scan_rfa_corpus(corpus_root),
    }

    with open(output_path, "w", encoding="utf-8") as output_file:
        json.dump(report, output_file, indent=2, sort_keys=True)

    print(
        "UNREALRED_IDA_RFA_ROTATION_EASING targets=%d files=%d affected_files=%d affected_segments=%d errors=%d"
        % (
            len(TARGETS),
            report["corpus"]["file_count"],
            report["corpus"]["affected_file_count"],
            report["corpus"]["affected_segment_count"],
            len(report["corpus"]["parse_errors"]),
        )
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
