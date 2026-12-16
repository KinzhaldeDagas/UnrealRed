"""Read-only RFL entity Life/Armor source, sentinel and clamp dataflow."""
import ast
import json
import os
import struct
import traceback
from pathlib import Path

import ida_idp
import idc

TARGETS = {
    "rfl_entities_section_load": 0x004811C0,
    "entity_create_runtime": 0x0042CB80,
    "float_clamp_in_place": 0x0040D620,
    "versioned_rfl_float_reader": 0x0059FA90,
}


def main():
    root = Path(os.environ["UNREALRED_ROOT"]).resolve()
    path = root / "tools/IDA/redfaction_projected_shadow_receiver_probe_20260903.py"
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    if not isinstance(tree.body[-1], ast.Try):
        raise RuntimeError("Unexpected base probe footer")
    tree.body.pop()
    namespace = {"__file__": str(path), "__name__": "__entity_life_armor_probe__"}
    exec(compile(tree, str(path), "exec"), namespace)
    namespace["TARGETS"] = TARGETS
    namespace["main"]()
    output = Path(idc.ARGV[1])
    report = json.loads(output.read_text(encoding="utf-8"))
    report["probe_kind"] = "read_only_authored_entity_life_armor"
    report["constants"] = {}
    for label, ea, format in (("reader_default_minus_one", 0x00631048, "<f"),
                              ("override_sentinel_minus_one", 0x00631130, "<d")):
        raw = namespace["ida_bytes"].get_bytes(ea, struct.calcsize(format))
        report["constants"][label] = {"address": "0x%08X" % ea,
            "bytes": raw.hex(), "value": struct.unpack(format, raw)[0]}
    output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
