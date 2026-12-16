"""Read-only checks for cumulative, historically verified IDA annotations.

An appended contract must not invalidate older evidence. Every nonempty line of
that evidence must still be present verbatim; substrings or marker-only matches
cannot satisfy historical contracts. Current names come only from the reviewed
owner table, never from historical ``before_names`` or an arbitrary RF prefix.
"""

import ast
from collections import Counter
from pathlib import Path


def load_current_owners(path):
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    for node in tree.body:
        if (isinstance(node, ast.Assign) and len(node.targets) == 1
                and isinstance(node.targets[0], ast.Name)
                and node.targets[0].id == "CURRENT_ANNOTATION_OWNERS"):
            return ast.literal_eval(node.value)
    raise RuntimeError("CURRENT_ANNOTATION_OWNERS is missing from %s" % path)


CURRENT_OWNERS = load_current_owners(
    Path(__file__).with_name("unrealred_current_annotation_owners.py"))


def required_contract_lines_present(actual, required):
    """Require complete historical lines, including their exact wording."""
    expected = Counter(line for line in required.splitlines() if line)
    if not expected:
        return not (actual or "")
    observed = Counter((actual or "").splitlines())
    return not (expected - observed)


def current_function_name(ea, historical_name):
    return CURRENT_OWNERS.get(ea, (historical_name, ""))[0]


def function_contract_present(ea, actual, historical):
    """Preserve old lines and, when supplied, the exact current-owner contract.

    Owner fragments are curated literal contract passages used by the aggregate
    verifier. Keep that existing owner check in addition to historical lines.
    """
    owner_contract = CURRENT_OWNERS.get(ea, ("", ""))[1]
    return (required_contract_lines_present(actual, historical)
            and (not owner_contract or owner_contract in (actual or "")))
