"""Exercise the actual historical verifier mains against a controlled IDA API.

The real script table loaders alone are substituted with a small binary fixture.
Names use the real reviewed owner table. Hashing, byte reads, bounds, comments,
patch enumeration and report failure aggregation execute unchanged. This suite
requires Python only; clean packed-IDB reopening is a separate integration gate.
"""
import ast
import contextlib
import hashlib
import io
import json
import os
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
IDA_TOOLS = ROOT / "tools/IDA"
sys.path.insert(0, str(IDA_TOOLS))
from unrealred_annotation_contracts import CURRENT_OWNERS, required_contract_lines_present

VERIFIERS = (
    "correction_pass", "detail_toggle_lifetime", "ground_detail_compatibility",
    "material_animation", "nonworld_byte_rgb", "projected_shadow_receiver",
    "reflection_binding", "self_illumination",
)
FUNCTION_EA = 0x005D78B0  # Has a reviewed current name different from its old name.
INSTRUCTION_EA = FUNCTION_EA + 1
GLOBAL_EA = 0x0187CCE8
HISTORICAL = "UNREALRED VERIFIED [fixture]: Required historical evidence."
INSTRUCTION_CONTRACT = "UNREALRED VERIFIED [fixture]: Required instruction evidence."
GLOBAL_CONTRACT = "UNREALRED VERIFIED [fixture]: Required global evidence."


def run_fixture(suffix, corruption):
    with tempfile.TemporaryDirectory() as temp:
        temporary = Path(temp)
        executable = temporary / "RF.exe"
        executable.write_bytes(b"verified executable fixture")
        expected_sha = hashlib.sha256(executable.read_bytes()).hexdigest()
        report = temporary / "report.json"
        current_name, current_contract = CURRENT_OWNERS[FUNCTION_EA]
        state = {
            "name": current_name,
            "function": types.SimpleNamespace(start_ea=FUNCTION_EA, end_ea=FUNCTION_EA + 2),
            "body": b"\x90\xc3", "instruction": b"\xc3",
            "comment": HISTORICAL + "\n" + current_contract + "\nLater verified contract.",
            "instruction_comment": INSTRUCTION_CONTRACT + "\nLater verified instruction.",
            "global_name": "rf_fixture_global",
            "global_comment": GLOBAL_CONTRACT + "\nLater verified global.",
            "patches": [],
        }
        if corruption == "missing_historical_line":
            state["comment"] = current_contract
        elif corruption == "historical_substring_only":
            state["comment"] = "Modified: " + state["comment"]
        elif corruption == "missing_current_owner_contract":
            state["comment"] = HISTORICAL
        elif corruption == "old_function_name":
            state["name"] = "sub_5D78B0"
        elif corruption == "arbitrary_rf_function_name":
            state["name"] = "rf_arbitrary_mesh_submit"
        elif corruption == "changed_body_bytes":
            state["body"] = b"\x91\xc3"
        elif corruption == "changed_function_start":
            state["function"].start_ea += 1
        elif corruption == "changed_function_end":
            state["function"].end_ea += 1
        elif corruption == "missing_function":
            state["function"] = None
        elif corruption == "changed_instruction_bytes":
            state["instruction"] = b"\xcc"
        elif corruption == "missing_instruction_evidence":
            state["instruction_comment"] = "Later verified instruction."
        elif corruption == "instruction_substring_only":
            state["instruction_comment"] = "Modified: " + state["instruction_comment"]
        elif corruption == "patched_byte":
            state["patches"] = [FUNCTION_EA]
        elif corruption == "changed_executable":
            executable.write_bytes(b"unverified executable fixture")
        elif corruption == "wrong_global_name":
            state["global_name"] = "rf_wrong_global"
        elif corruption == "missing_global_evidence":
            state["global_comment"] = "Later verified global."
        elif corruption != "valid_cumulative_annotations":
            raise ValueError(corruption)

        def get_bytes(ea, size):
            return state["body"] if ea == FUNCTION_EA else state["instruction"]

        def visit_patched_bytes(start, end, visitor):
            for ea in state["patches"]:
                visitor(ea, 0, 0x90, 0xCC)

        def get_comment(ea, repeatable):
            return state["global_comment"] if ea == GLOBAL_EA else state["instruction_comment"]

        def module(name, **attributes):
            result = types.ModuleType(name)
            result.__dict__.update(attributes)
            return result

        modules = {
            "ida_auto": module("ida_auto", auto_wait=lambda: None),
            "ida_bytes": module("ida_bytes", get_bytes=get_bytes, get_item_size=lambda ea: 1,
                                get_cmt=get_comment, visit_patched_bytes=visit_patched_bytes),
            "ida_funcs": module("ida_funcs", get_func=lambda ea: state["function"],
                                get_func_name=lambda ea: state["name"],
                                get_func_cmt=lambda function, repeatable: state["comment"]),
            "ida_idaapi": module("ida_idaapi", BADADDR=(1 << 64) - 1),
            "ida_idp": module("ida_idp", process_config_directive=lambda value: None),
            "ida_nalt": module("ida_nalt", get_input_file_path=lambda: str(executable)),
            "idc": module("idc", ARGV=["fixture", str(report)],
                          get_idb_path=lambda: "controlled-fixture.i64",
                          get_name=lambda ea: state["global_name"]),
        }
        path = IDA_TOOLS / ("verify_%s_annotations_20260903.py" % suffix)
        tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
        assert isinstance(tree.body[-1], ast.Try)
        tree.body.pop()  # Suppress only the standalone IDA exit footer.
        tables = {
            "EXPECTED_SHA256": expected_sha, "EXPECTED_EXE_SHA256": expected_sha,
            "FUNCTIONS": {FUNCTION_EA: {
                "name": "sub_5D78B0", "end": FUNCTION_EA + 2,
                "body_sha256": hashlib.sha256(b"\x90\xc3").hexdigest(),
                "comment": HISTORICAL,
            }},
            "GLOBALS": {GLOBAL_EA: ("rf_fixture_global", ("dword_old",), GLOBAL_CONTRACT)},
            "INSTRUCTIONS": {INSTRUCTION_EA: ("c3", INSTRUCTION_CONTRACT)},
        }
        if suffix in {"correction_pass", "projected_shadow_receiver"}:
            tables["INSTRUCTIONS"][INSTRUCTION_EA] = {"bytes": "c3", "comment": INSTRUCTION_CONTRACT}
        with patch.dict(sys.modules, modules), patch.dict(os.environ, {"UNREALRED_ROOT": str(ROOT)}):
            namespace = {"__file__": str(path), "__name__": "__verifier_test__"}
            exec(compile(tree, str(path), "exec"), namespace)
            for loader in ("load_tables", "load_literal_assignments", "load"):
                if loader in namespace:
                    namespace[loader] = lambda *args: tables
            error = None
            try:
                with contextlib.redirect_stdout(io.StringIO()):
                    namespace["main"]()
            except RuntimeError as caught:
                error = caught
            result = json.loads(report.read_text()) if report.exists() else None
        return error, result


class AnnotationContractLineTests(unittest.TestCase):
    def test_empty_requirement_does_not_accept_arbitrary_text(self):
        self.assertTrue(required_contract_lines_present(None, ""))
        self.assertFalse(required_contract_lines_present("anything", ""))

    def test_multiline_contract_requires_every_complete_line(self):
        self.assertTrue(required_contract_lines_present("first\nnew\nsecond", "first\nsecond"))
        self.assertFalse(required_contract_lines_present("first\nsecond changed", "first\nsecond"))
        self.assertFalse(required_contract_lines_present("prefix first\nsecond", "first\nsecond"))


class HistoricalVerifierRegressionTests(unittest.TestCase):
    pass


def fixture_test(suffix, corruption):
    def check(self):
        error, report = run_fixture(suffix, corruption)
        if corruption == "valid_cumulative_annotations":
            self.assertIsNone(error)
            self.assertTrue(report["clean_reopen_verified"])
            self.assertEqual(report["failure_count"], 0)
        else:
            self.assertIsNotNone(error)
            if corruption == "changed_executable":
                self.assertIn("hash mismatch", str(error))
                self.assertIsNone(report)
            else:
                self.assertFalse(report["clean_reopen_verified"])
                self.assertGreater(report["failure_count"], 0)
    return check


CORRUPTIONS = (
    "valid_cumulative_annotations", "missing_historical_line", "historical_substring_only",
    "missing_current_owner_contract", "old_function_name", "arbitrary_rf_function_name",
    "changed_body_bytes", "changed_function_start", "changed_function_end", "missing_function",
    "changed_instruction_bytes", "missing_instruction_evidence", "instruction_substring_only",
    "patched_byte", "changed_executable",
)
for verifier in VERIFIERS:
    cases = CORRUPTIONS
    if verifier in {"detail_toggle_lifetime", "ground_detail_compatibility"}:
        cases += ("wrong_global_name", "missing_global_evidence")
    for case in cases:
        setattr(HistoricalVerifierRegressionTests, "test_%s__%s" % (verifier, case),
                fixture_test(verifier, case))

if __name__ == "__main__":
    unittest.main(verbosity=2)
