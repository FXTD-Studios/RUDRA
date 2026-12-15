"""W2 (gap G16), part 1: the QA report's JSON Schema (docs/schemas/rudra.hdr_qa.v2.schema.json) holds every M2 golden,
and refuses what the contract forbids. The schema uses only type, const, enum, required, properties,
additionalProperties (false), items, minimum, maximum and local $ref, so this test checks it with the small validator
below and needs no package beyond the standard library."""
import copy
import json
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[1]
SCHEMA = json.loads((REPO / "docs" / "schemas" / "rudra.hdr_qa.v2.schema.json").read_text(encoding="utf-8"))
GOLDEN = REPO / "native" / "tests" / "golden" / "qa_meter"
KEYWORDS = {"$schema", "$id", "title", "description", "$defs", "type", "const", "enum", "required", "properties",
            "additionalProperties", "items", "minimum", "maximum", "$ref"}


def _type_ok(x, t) -> bool:
    if isinstance(t, list):
        return any(_type_ok(x, u) for u in t)
    return {"object": isinstance(x, dict), "array": isinstance(x, list), "string": isinstance(x, str),
            "boolean": isinstance(x, bool), "null": x is None,
            "integer": isinstance(x, int) and not isinstance(x, bool),
            "number": isinstance(x, (int, float)) and not isinstance(x, bool)}[t]


def errors(x, s=SCHEMA, path="$"):
    """Every violation as 'path: what', for the keywords the schema uses."""
    if "$ref" in s:
        s = SCHEMA["$defs"][s["$ref"].rsplit("/", 1)[-1]]
    out = []
    if "type" in s and not _type_ok(x, s["type"]):
        return [f"{path}: not {s['type']}"]
    if "const" in s and x != s["const"]:
        out.append(f"{path}: must be {s['const']!r}")
    if "enum" in s and x not in s["enum"]:
        out.append(f"{path}: {x!r} not one of {s['enum']}")
    if isinstance(x, (int, float)) and not isinstance(x, bool):
        if "minimum" in s and x < s["minimum"]:
            out.append(f"{path}: below {s['minimum']}")
        if "maximum" in s and x > s["maximum"]:
            out.append(f"{path}: above {s['maximum']}")
    if isinstance(x, dict):
        for k in s.get("required", []):
            if k not in x:
                out.append(f"{path}: missing {k}")
        props = s.get("properties", {})
        for k, v in x.items():
            if k in props:
                out += errors(v, props[k], f"{path}.{k}")
            elif s.get("additionalProperties") is False:
                out.append(f"{path}: unexpected key {k}")
    if isinstance(x, list) and "items" in s:
        for i, v in enumerate(x):
            out += errors(v, s["items"], f"{path}[{i}]")
    return out


def _walk_keywords(s):
    if isinstance(s, dict):
        for k, v in s.items():
            if k in ("properties", "$defs"):
                for sub in v.values():
                    yield from _walk_keywords(sub)
            else:
                yield k
                if k == "items":
                    yield from _walk_keywords(v)


def goldens():
    return sorted(GOLDEN.glob("*/golden.json"))


def test_the_schema_uses_only_the_keywords_this_validator_knows():
    assert set(_walk_keywords(SCHEMA)) <= KEYWORDS


@pytest.mark.skipif(not (GOLDEN / "manifest.json").exists(), reason="goldens not emitted yet")
def test_every_golden_report_meets_the_schema():
    assert len(goldens()) == 7
    for g in goldens():
        assert errors(json.loads(g.read_text(encoding="utf-8"))) == [], g.parent.name


@pytest.mark.skipif(not (GOLDEN / "manifest.json").exists(), reason="goldens not emitted yet")
def test_the_schema_refuses_what_the_contract_forbids():
    base = json.loads((GOLDEN / "provenance" / "golden.json").read_text(encoding="utf-8"))
    bad = []
    r = copy.deepcopy(base); r["inferred"]["wording"]["generated"] = "recovered detail"; bad.append(r)   # never "recovered"
    r = copy.deepcopy(base); r["verdict"] = "OK"; bad.append(r)
    r = copy.deepcopy(base); r["extra"] = 1; bad.append(r)                                          # unknown section
    r = copy.deepcopy(base); r["checks"][0]["verdict"] = "SKIPPED"; bad.append(r)
    r = copy.deepcopy(base); r["inferred"]["generated_share"] = 1.5; bad.append(r)                  # a share over 1
    r = copy.deepcopy(base); del r["measured"]["temporal"]; bad.append(r)
    r = copy.deepcopy(base); r["render"]["frames"] = True; bad.append(r)                            # bool is not a count
    r = copy.deepcopy(base); r["version"] = 3; bad.append(r)
    for i, r in enumerate(bad):
        assert errors(r), f"mutation {i} was accepted"


def test_reports_the_meter_writes_now_meet_the_schema():
    np = pytest.importorskip("numpy")
    import sys
    sys.path[:0] = [str(REPO), str(REPO / "tools")]
    import emit_qa_golden as eg
    for k, (name, make) in enumerate(eg.CASES.items()):
        assert errors(json.loads(eg.canonical(eg.run_case(make(np.random.default_rng(100 + k)))))) == [], name
