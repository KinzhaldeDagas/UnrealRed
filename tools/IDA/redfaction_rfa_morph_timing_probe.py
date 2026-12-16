"""Read-only RF.i64 probe for RFA morph timing and render ownership.

The database is marked DBFL_TEMP before analysis is queried.  The optional
second argument is a directory containing retail .rfa files; when present the
probe also checks the executable's version-8 integer-tick rule against the
float-seconds implementation used by UnrealRed at the time of this audit.
"""

import bisect
import hashlib
import json
import math
import os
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
    "character_animation_advance": 0x00586890,
    "active_record_remove": 0x005873C0,
    "character_render_morph_select": 0x005A2570,
    "character_dispatch_morph_sample": 0x005A4410,
    "rfa_sample_morph_vertices": 0x005BAC50,
    "rfa_has_morph_vertices": 0x005BB350,
    "rfa_start_tick": 0x005BB380,
    "rfa_end_tick": 0x005BB3A0,
}

CRITICAL_RANGES = {
    "render_first_morph_owner": (0x005A2850, 0x005A28A0),
    "dispatch_raw_tick": (0x005A4410, 0x005A4499),
    "v8_time_selection": (0x005BAEA7, 0x005BAF94),
    "v8_bounds_and_payload_base": (0x005BAF94, 0x005BB00D),
    "v8_single_key_decode": (0x005BB00D, 0x005BB12E),
    "v8_interpolated_decode": (0x005BB12E, 0x005BB33C),
}


def hex_ea(ea):
    return "0x%08X" % ea


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        while True:
            block = source.read(1024 * 1024)
            if not block:
                return digest.hexdigest()
            digest.update(block)


def clean_line(value):
    return ida_lines.tag_remove(value or "")


def instruction_record(ea):
    return {
        "address": hex_ea(ea),
        "bytes": (ida_bytes.get_bytes(ea, ida_bytes.get_item_size(ea)) or b"").hex(),
        "text": clean_line(idc.generate_disasm_line(ea, 0)),
    }


def disassembly_range(start_ea, end_ea):
    records = []
    ea = ida_bytes.next_head(start_ea - 1, end_ea)
    while ea != idc.BADADDR and ea < end_ea:
        records.append(instruction_record(ea))
        ea = ida_bytes.next_head(ea, end_ea)
    return records


def decompile(ea):
    try:
        result = ida_hexrays.decompile(ea)
        return str(result)[:500000] if result else ""
    except Exception as error:
        return "<decompile failed: %s>" % error


def function_record(ea, include_disassembly=False):
    function = ida_funcs.get_func(ea)
    if not function:
        return None
    record = {
        "start": hex_ea(function.start_ea),
        "end": hex_ea(function.end_ea),
        "name": ida_funcs.get_func_name(function.start_ea),
        "callers": [],
        "callees": [],
        "pseudocode": decompile(function.start_ea),
    }
    for reference_ea in idautils.CodeRefsTo(function.start_ea, False):
        caller = ida_funcs.get_func(reference_ea)
        record["callers"].append(
            {
                "call_site": hex_ea(reference_ea),
                "function_start": hex_ea(caller.start_ea) if caller else None,
                "function_name": ida_funcs.get_func_name(caller.start_ea) if caller else None,
            }
        )
    for item_ea in idautils.FuncItems(function.start_ea):
        if idc.print_insn_mnem(item_ea).casefold() != "call":
            continue
        target_ea = idc.get_operand_value(item_ea, 0)
        callee = ida_funcs.get_func(target_ea)
        record["callees"].append(
            {
                "call_site": hex_ea(item_ea),
                "function_start": hex_ea(callee.start_ea) if callee else hex_ea(target_ea),
                "function_name": ida_funcs.get_func_name(callee.start_ea) if callee else None,
            }
        )
    if include_disassembly:
        record["disassembly"] = [
            instruction_record(item_ea) for item_ea in idautils.FuncItems(function.start_ea)
        ]
    return record


def float32(value):
    return struct.unpack("<f", struct.pack("<f", float(value)))[0]


def read_rfa_header(path):
    with open(path, "rb") as source:
        data = source.read()
    if len(data) < 0x50:
        return None
    version = struct.unpack_from("<I", data, 0x04)[0]
    start_tick, end_tick = struct.unpack_from("<II", data, 0x10)
    morph_vertex_count, morph_key_count = struct.unpack_from("<II", data, 0x1C)
    morph_key_offset = struct.unpack_from("<I", data, 0x4C)[0]
    times = ()
    if version >= 8 and morph_key_count:
        required = morph_key_offset + morph_key_count * 4
        if morph_key_offset < 0x50 or required > len(data):
            return None
        times = struct.unpack_from("<%dI" % morph_key_count, data, morph_key_offset)
    return {
        "data": data,
        "version": version,
        "start_tick": start_tick,
        "end_tick": end_tick,
        "morph_vertex_count": morph_vertex_count,
        "morph_key_count": morph_key_count,
        "morph_key_offset": morph_key_offset,
        "times": times,
    }


def compare_v8_integer_ticks(name, header):
    times = header["times"]
    start_tick = header["start_tick"]
    end_tick = header["end_tick"]
    key_count = len(times)
    time_seconds = [float32(tick / 4800.0) for tick in times]
    max_alpha_error = 0.0
    max_alpha_error_case = None
    max_timing_position_delta_cm = 0.0
    max_timing_position_delta_case = None
    interval_pair_differences = 0
    exact_key_equivalent_differences = 0
    value_selection_mismatches = 0
    sample_count = 0

    interval_max_endpoint_delta_cm = [0.0] * max(key_count - 1, 0)
    data = header["data"]
    morph_vertex_count = header["morph_vertex_count"]
    bounds_offset = header["morph_key_offset"] + key_count * 4
    quantized_offset = bounds_offset + 24
    required_bytes = quantized_offset + key_count * morph_vertex_count * 3
    if key_count >= 2 and required_bytes <= len(data):
        bounds = struct.unpack_from("<6f", data, bounds_offset)
        axis_scale = [float32((bounds[axis + 3] - bounds[axis]) / 255.0) for axis in range(3)]
        key_stride = morph_vertex_count * 3
        for key_index in range(key_count - 1):
            key_a_offset = quantized_offset + key_index * key_stride
            key_b_offset = key_a_offset + key_stride
            for vertex_index in range(morph_vertex_count):
                vertex_offset = vertex_index * 3
                delta = [
                    (data[key_b_offset + vertex_offset + axis] - data[key_a_offset + vertex_offset + axis])
                    * axis_scale[axis]
                    * 100.0
                    for axis in range(3)
                ]
                distance_cm = math.sqrt(sum(component * component for component in delta))
                interval_max_endpoint_delta_cm[key_index] = max(
                    interval_max_endpoint_delta_cm[key_index], distance_cm
                )

    for sample_tick in range(start_tick - 1, end_tick + 2):
        sample_count += 1
        if sample_tick <= times[0]:
            rf_a = rf_b = 0
            rf_alpha = 0.0
        elif sample_tick >= times[-1]:
            rf_a = rf_b = key_count - 1
            rf_alpha = 0.0
        else:
            rf_b = bisect.bisect_right(times, sample_tick)
            rf_a = rf_b - 1
            rf_alpha = float32(
                (sample_tick - times[rf_a]) / (times[rf_b] - times[rf_a])
            )

        sample_seconds = float32(sample_tick / 4800.0)
        if sample_seconds <= time_seconds[0]:
            unreal_a = unreal_b = 0
            unreal_alpha = 0.0
        elif sample_seconds >= time_seconds[-1]:
            unreal_a = unreal_b = key_count - 1
            unreal_alpha = 0.0
        else:
            unreal_b = bisect.bisect_left(time_seconds, sample_seconds)
            unreal_a = unreal_b - 1
            numerator = float32(sample_seconds - time_seconds[unreal_a])
            denominator = float32(time_seconds[unreal_b] - time_seconds[unreal_a])
            unreal_alpha = float32(numerator / denominator)

        rf_value = (
            ("key", rf_a)
            if rf_a == rf_b or rf_alpha == 0.0
            else (("key", rf_b) if rf_alpha == 1.0 else ("lerp", rf_a, rf_b))
        )
        unreal_value = (
            ("key", unreal_a)
            if unreal_a == unreal_b or unreal_alpha == 0.0
            else (
                ("key", unreal_b)
                if unreal_alpha == 1.0
                else ("lerp", unreal_a, unreal_b)
            )
        )
        if (rf_a, rf_b) != (unreal_a, unreal_b):
            interval_pair_differences += 1
            if rf_value == unreal_value:
                exact_key_equivalent_differences += 1
        if rf_value[0] == "key" or unreal_value[0] == "key":
            alpha_error = 0.0 if rf_value == unreal_value else math.inf
        elif (rf_a, rf_b) == (unreal_a, unreal_b):
            alpha_error = abs(rf_alpha - unreal_alpha)
        else:
            alpha_error = math.inf
        if not math.isfinite(alpha_error):
            value_selection_mismatches += 1
        elif alpha_error > max_alpha_error:
            max_alpha_error = alpha_error
            max_alpha_error_case = {
                "file": name,
                "sample_tick": sample_tick,
                "key_a_tick": times[rf_a],
                "key_b_tick": times[rf_b],
                "rf_alpha": rf_alpha,
                "unreal_float_seconds_alpha": unreal_alpha,
            }
        if math.isfinite(alpha_error) and rf_a != rf_b:
            timing_position_delta_cm = alpha_error * interval_max_endpoint_delta_cm[rf_a]
            if timing_position_delta_cm > max_timing_position_delta_cm:
                max_timing_position_delta_cm = timing_position_delta_cm
                max_timing_position_delta_case = {
                    "file": name,
                    "sample_tick": sample_tick,
                    "key_a_tick": times[rf_a],
                    "key_b_tick": times[rf_b],
                    "rf_alpha": rf_alpha,
                    "unreal_float_seconds_alpha": unreal_alpha,
                    "alpha_abs_error": alpha_error,
                    "max_endpoint_delta_cm": interval_max_endpoint_delta_cm[rf_a],
                }

    return {
        "sample_count": sample_count,
        "interval_pair_differences": interval_pair_differences,
        "exact_key_equivalent_differences": exact_key_equivalent_differences,
        "value_selection_mismatches": value_selection_mismatches,
        "max_alpha_abs_error": max_alpha_error,
        "max_alpha_error_case": max_alpha_error_case,
        "max_timing_position_delta_cm": max_timing_position_delta_cm,
        "max_timing_position_delta_case": max_timing_position_delta_case,
    }


def corpus_record(corpus_root):
    summary = {
        "root": corpus_root,
        "rfa_files": 0,
        "version_7_files": 0,
        "version_8_or_newer_files": 0,
        "version_7_morph_files": 0,
        "version_8_or_newer_morph_files": 0,
        "v8_first_key_equals_start": 0,
        "v8_first_key_after_start": 0,
        "v8_last_key_equals_end": 0,
        "v8_strictly_increasing_time_tables": 0,
        "v8_non_strict_time_tables": 0,
        "v8_single_key_files": 0,
        "v8_morph_key_counts": [],
        "v8_delayed_first_key_samples": [],
        "integer_tick_comparison": {
            "sample_count": 0,
            "interval_pair_differences": 0,
            "exact_key_equivalent_differences": 0,
            "value_selection_mismatches": 0,
            "max_alpha_abs_error": 0.0,
            "max_alpha_error_case": None,
            "max_timing_position_delta_cm": 0.0,
            "max_timing_position_delta_case": None,
        },
    }
    key_counts = set()
    for directory, _, filenames in os.walk(corpus_root):
        for filename in filenames:
            if not filename.casefold().endswith(".rfa"):
                continue
            path = os.path.join(directory, filename)
            header = read_rfa_header(path)
            if not header:
                continue
            summary["rfa_files"] += 1
            version = header["version"]
            has_morph = header["morph_vertex_count"] > 0 and header["morph_key_count"] > 0
            if version >= 8:
                summary["version_8_or_newer_files"] += 1
                if has_morph:
                    summary["version_8_or_newer_morph_files"] += 1
            else:
                summary["version_7_files"] += 1
                if has_morph:
                    summary["version_7_morph_files"] += 1
            if version < 8 or not has_morph:
                continue

            times = header["times"]
            key_counts.add(len(times))
            if times[0] == header["start_tick"]:
                summary["v8_first_key_equals_start"] += 1
            elif times[0] > header["start_tick"]:
                summary["v8_first_key_after_start"] += 1
                if len(summary["v8_delayed_first_key_samples"]) < 16:
                    summary["v8_delayed_first_key_samples"].append(
                        {
                            "file": filename,
                            "start_tick": header["start_tick"],
                            "first_key_tick": times[0],
                        }
                    )
            if times[-1] == header["end_tick"]:
                summary["v8_last_key_equals_end"] += 1
            if all(times[index] < times[index + 1] for index in range(len(times) - 1)):
                summary["v8_strictly_increasing_time_tables"] += 1
            else:
                summary["v8_non_strict_time_tables"] += 1
            if len(times) == 1:
                summary["v8_single_key_files"] += 1

            comparison = compare_v8_integer_ticks(filename, header)
            aggregate = summary["integer_tick_comparison"]
            for key in (
                "sample_count",
                "interval_pair_differences",
                "exact_key_equivalent_differences",
                "value_selection_mismatches",
            ):
                aggregate[key] += comparison[key]
            if comparison["max_alpha_abs_error"] > aggregate["max_alpha_abs_error"]:
                aggregate["max_alpha_abs_error"] = comparison["max_alpha_abs_error"]
                aggregate["max_alpha_error_case"] = comparison["max_alpha_error_case"]
            if comparison["max_timing_position_delta_cm"] > aggregate["max_timing_position_delta_cm"]:
                aggregate["max_timing_position_delta_cm"] = comparison[
                    "max_timing_position_delta_cm"
                ]
                aggregate["max_timing_position_delta_case"] = comparison[
                    "max_timing_position_delta_case"
                ]

    summary["v8_morph_key_counts"] = sorted(key_counts)
    return summary


def main():
    if len(idc.ARGV) < 2:
        raise RuntimeError("Expected output JSON path and optional RFA corpus directory")
    output_path = os.path.abspath(idc.ARGV[1])
    corpus_root = os.path.abspath(idc.ARGV[2]) if len(idc.ARGV) >= 3 else None
    os.makedirs(os.path.dirname(output_path), exist_ok=True)

    ida_loader.set_database_flag(ida_loader.DBFL_TEMP, True)
    ida_auto.auto_wait()
    ida_hexrays.init_hexrays_plugin()

    idb_path = idc.get_idb_path()
    report = {
        "probe_kind": "read_only_rfa_morph_timing_and_owner",
        "idb_path": idb_path,
        "idb_sha256_during_probe": sha256_file(idb_path),
        "input_path": ida_nalt.get_input_file_path(),
        "input_md5": ida_nalt.retrieve_input_file_md5().hex(),
        "database_flag": "DBFL_TEMP",
        "targets": {
            name: function_record(
                ea,
                include_disassembly=name
                in ("character_dispatch_morph_sample", "rfa_sample_morph_vertices"),
            )
            for name, ea in TARGETS.items()
        },
        "critical_disassembly": {
            name: disassembly_range(*address_range)
            for name, address_range in CRITICAL_RANGES.items()
        },
        "executable_contract": {
            "active_path": [
                "0x00586890 character animation advance",
                "0x005A2570 first morph-bearing active-record selection",
                "0x005A4410 raw current_tick dispatch",
                "0x005BAC50 RFA morph sample",
            ],
            "v8_time_domain": "absolute uint32 RFA ticks passed to the sampler as an integer",
            "before_or_at_first": "sample_tick <= times[0] selects key 0 with alpha 0",
            "at_or_after_last": "sample_tick >= times[last] selects the last key with alpha 0",
            "interior_search": "first i for which times[i] > sample_tick; A=i-1 and B=i",
            "interior_alpha": "float((sample_tick-times[A]) / (times[B]-times[A])) using integer differences",
            "exact_interior_key": "the <= loop advances past the exact key, selecting that key as A with alpha 0",
            "v8_position_decode": "min + byte * ((max-min)/255), with linear interpolation of scaled byte contributions before min is added",
            "endpoint_owner": "cyclic records arrive half-open; ordinary completed records retire; hold-last arrives at exact end",
        },
        "corpus": corpus_record(corpus_root) if corpus_root else None,
    }
    with open(output_path, "w", encoding="utf-8") as output_file:
        json.dump(report, output_file, indent=2, sort_keys=True)
    print(
        "UNREALRED_IDA_RFA_MORPH_TIMING targets=%d corpus=%s"
        % (len(TARGETS), report["corpus"]["rfa_files"] if report["corpus"] else "none")
    )


try:
    main()
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    idc.qexit(1)
