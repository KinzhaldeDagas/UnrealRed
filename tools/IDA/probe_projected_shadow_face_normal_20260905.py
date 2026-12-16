"""Read-only receiver normal producer/consumer trace on a packed RF.i64 copy."""
import ast
import json
import os
import struct
import traceback
from pathlib import Path

import ida_idp
import idc

TARGETS = {
    "shadow_room_receiver": 0x00512A10,
    "shadow_solid_receiver": 0x00512C50,
    "face_finalize": 0x005308E0,
    "face_area_separate_helper": 0x005307A0,
    "face_plane_point_classifier": 0x00530740,
    "level_geometry_deserialize": 0x00545B30,
    "level_geometry_serialize": 0x00547340,
    "generated_cylinder_face": 0x00549090,
    "recenter_generated_component": 0x0051C040,
    "plane_copy": 0x00513B70,
    "vector_copy": 0x0040CDF0,
    "vector_scale": 0x0040D090,
    "vector_length": 0x0040CFA0,
    "plane_construct": 0x0041CA80,
    "shadow_entity_packet": 0x00513B10,
    "serialized_vector_reader": 0x0057D920,
    "serialized_float_reader": 0x0057D6C0,
    "shadow_builder_solid_transform": 0x00512FD0,
    "shadow_transform_begin": 0x00513C40,
}


def main():
    root = Path(os.environ["UNREALRED_ROOT"]).resolve()
    probe = root / "tools/IDA/redfaction_projected_shadow_receiver_probe_20260903.py"
    tree = ast.parse(probe.read_text(encoding="utf-8"), filename=str(probe))
    if not isinstance(tree.body[-1], ast.Try):
        raise RuntimeError("Unexpected base probe footer")
    tree.body.pop()
    namespace = {"__file__": str(probe), "__name__": "__face_normal_probe__"}
    exec(compile(tree, str(probe), "exec"), namespace)
    namespace["TARGETS"] = TARGETS
    namespace["main"]()
    output = Path(idc.ARGV[1])
    report = json.loads(output.read_text(encoding="utf-8"))
    threshold_bytes = namespace["ida_bytes"].get_bytes(0x00630FC0, 8)
    report["probe_kind"] = "read_only_projected_shadow_face_normal_producer_contract"
    report["receiver_threshold"] = {
        "address": "0x00630FC0", "bytes": threshold_bytes.hex(),
        "double_value": struct.unpack("<d", threshold_bytes)[0],
        "equals_promoted_float_0_1": struct.unpack("<d", threshold_bytes)[0] == struct.unpack("<f", struct.pack("<f", 0.1))[0],
    }
    output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
