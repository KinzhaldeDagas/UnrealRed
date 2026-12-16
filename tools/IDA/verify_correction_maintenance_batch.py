"""Run the historical, aggregate and structural checks in one read-only IDA reopen.

Set UNREALRED_ROOT and UNREALRED_CORRECTION_VERIFY_DIR; open a packed-only copy.
Each original verifier's main() is retained; only its standalone qexit footer is
omitted so all results survive even if one check fails.
"""
import ast
import json
import os
import traceback
from pathlib import Path

import ida_idp
import idc


def main():
    root = Path(os.environ["UNREALRED_ROOT"]).resolve()
    out = Path(os.environ["UNREALRED_CORRECTION_VERIFY_DIR"]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    os.environ["UNREALRED_IDB_FIDELITY_REPORT"] = str(out / "structural.json")
    os.environ["UNREALRED_IDA_VERIFY_REPORT"] = str(out / "aggregate.json")
    scripts = [root / "tools/IDA/audit_rf_idb_fidelity.py",
               root / "tools/IDA/verify_unrealred_annotation_merge.py"]
    historical = sorted((root / "tools/IDA").glob("verify_*20260903.py"))
    if len(historical) != 26:
        raise RuntimeError("Expected 26 historical verifiers, found %d" % len(historical))
    results = []
    for path in scripts + historical:
        report = out / (path.stem + ".json")
        idc.ARGV = [str(path), str(report)]
        try:
            tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
            if not isinstance(tree.body[-1], ast.Try):
                raise RuntimeError("Unexpected standalone verifier footer: %s" % path)
            tree.body.pop()
            namespace = {"__file__": str(path), "__name__": "__correction_batch__"}
            exec(compile(tree, str(path), "exec"), namespace)
            namespace["main"]()
            results.append({"script": path.name, "passed": True})
        except Exception:
            results.append({"script": path.name, "passed": False,
                            "error": traceback.format_exc()})
    (out / "batch_summary.json").write_text(json.dumps(results, indent=2) + "\n")
    if not all(result["passed"] for result in results):
        raise RuntimeError("Correction maintenance verification failed; inspect batch_summary.json")


try:
    main()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(0)
except Exception:
    traceback.print_exc()
    ida_idp.process_config_directive("ABANDON_DATABASE=YES")
    idc.qexit(1)
