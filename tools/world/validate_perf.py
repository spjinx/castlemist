#!/usr/bin/env python
"""Dependency-free validator for the G3-T2 frame-time bench files.

    python -I tools/world/validate_perf.py poses  <poses.json>  [--schema <path>]
    python -I tools/world/validate_perf.py result <perf.json>... [--schema <path>]

poses:  <export>/perf/poses.json against castlemist-perf-poses.schema.json, plus:
        pose names unique; every number finite.
result: a CastlemistReports/<map>/perf/*.json against castlemist-perf.schema.json, plus:
        pose names unique; every series and count is a statistics object or the
        string "unavailable" (no other string); in a statistics object
        avg, median and p95 lie within [0, max] and overThreshold / overBudget <= n;
        overBudget only when frameBudgetMs is a number; every series key has a
        sources entry. A run with status "complete" has only complete poses, each
        with its requested frames and no problems listed. A legacy v1 file
        written before "status" existed has none: it is valid, reported as
        status=unknown (legacy), and is never a complete run.
        kind "subtractive-estimate" (tier C only; perf_compare.py --subtract writes
        it): every statistic is a signed world-minus-empty difference, so the
        [0, max] and median <= p95 rules do not apply; each must be a finite
        number, and overThreshold / overBudget are refused (counts of a
        difference mean nothing). It needs subtractedFrom; a capture must not
        have one.

Exit 0 when every file is valid (one "OK ..." line each), 1 with one
"ERROR <path>: <message>" line per problem. Standard library only: the schema
checker is validate_manifest.py's (loaded by file path, so -I works).
"""
import importlib.util
import math
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("validate_manifest", os.path.join(HERE, "validate_manifest.py"))
vm = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(vm)

POSES_SCHEMA = os.path.join(HERE, "castlemist-perf-poses.schema.json")
UNKNOWN = "unknown"   # the status of a legacy result file written before "status" existed
RESULT_SCHEMA = os.path.join(HERE, "castlemist-perf.schema.json")
UNAVAILABLE = "unavailable"


def _finite(v, path, errors):
    if isinstance(v, float) and not math.isfinite(v):
        errors.append("ERROR %s: non-finite number" % path)
    elif isinstance(v, dict):
        for k, x in v.items():
            _finite(x, "%s.%s" % (path, k), errors)
    elif isinstance(v, list):
        for i, x in enumerate(v):
            _finite(x, "%s[%d]" % (path, i), errors)


def _unique_names(items, what, errors):
    seen = set()
    for i, p in enumerate(items):
        n = p.get("name")
        if n in seen:
            errors.append("ERROR %s[%d].name: duplicate pose name %r" % (what, i, n))
        seen.add(n)


def semantic_poses(doc):
    errors = []
    _finite(doc, "poses.json", errors)
    _unique_names(doc["poses"], "poses", errors)
    for i, p in enumerate(doc["poses"]):
        if not p["name"].strip():
            errors.append("ERROR poses[%d].name: empty" % i)
    return errors


def _check_stats(s, path, has_budget, errors, time_series):
    if isinstance(s, str):
        if s != UNAVAILABLE:
            errors.append("ERROR %s: a string series must be %r, got %r" % (path, UNAVAILABLE, s))
        return
    n, mx = s["n"], s["max"]
    for k in ("avg", "median", "p95"):
        if not (0 <= s[k] <= mx + 1e-9):
            errors.append("ERROR %s.%s: %s is outside [0, max=%s]" % (path, k, s[k], mx))
    if s["median"] > s["p95"] + 1e-9:
        errors.append("ERROR %s: median %s above p95 %s" % (path, s["median"], s["p95"]))
    for k in ("overThreshold", "overBudget"):
        if k in s and s[k] > n:
            errors.append("ERROR %s.%s: %d is more than n=%d" % (path, k, s[k], n))
    if time_series and "overThreshold" not in s:
        errors.append("ERROR %s: a time series needs overThreshold" % path)
    if "overBudget" in s and not has_budget:
        errors.append("ERROR %s.overBudget: frameBudgetMs is null" % path)


def _check_estimate(s, path, errors):
    if isinstance(s, str):
        if s != UNAVAILABLE:
            errors.append("ERROR %s: a string series must be %r, got %r" % (path, UNAVAILABLE, s))
        return
    for k in ("overThreshold", "overBudget"):
        if k in s:
            errors.append("ERROR %s.%s: a subtractive estimate has no frame counts" % (path, k))


def run_status(doc):
    """The run's status: "complete", "incomplete", "aborted", or "unknown" for a legacy file without one."""
    return doc.get("status", UNKNOWN)


def semantic_result(doc):
    errors = []
    _finite(doc, "result", errors)
    _unique_names(doc["poses"], "poses", errors)
    estimate = doc.get("kind", "capture") == "subtractive-estimate"
    if estimate and doc["tier"] != "C":
        errors.append("ERROR kind: a subtractive estimate is tier C only, not tier %s" % doc["tier"])
    if estimate and "subtractedFrom" not in doc:
        errors.append("ERROR subtractedFrom: a subtractive estimate names the two captures it came from")
    if not estimate and "subtractedFrom" in doc:
        errors.append("ERROR subtractedFrom: only a subtractive estimate has one")
    if run_status(doc) == "complete":
        for i, p in enumerate(doc["poses"]):
            if p.get("status", "complete") != "complete":
                errors.append("ERROR poses[%d].status: %r in a complete run" % (i, p.get("status")))
            if p.get("problems"):
                errors.append("ERROR poses[%d].problems: listed in a complete run" % i)
            want = (p.get("requested") or {}).get("frames")
            if isinstance(want, int) and not isinstance(want, bool) and p["frames"] < want:
                errors.append("ERROR poses[%d].frames: %d of %d requested in a complete run" % (i, p["frames"], want))
    has_budget = isinstance(doc["frameBudgetMs"], (int, float)) and not isinstance(doc["frameBudgetMs"], bool)
    sources = doc["sources"]
    for i, p in enumerate(doc["poses"]):
        for group, is_time in (("series", True), ("counts", False)):
            for k, s in p.get(group, {}).items():
                path = "poses[%d].%s.%s" % (i, group, k)
                if estimate:
                    _check_estimate(s, path, errors)
                else:
                    _check_stats(s, path, has_budget, errors, is_time)
                if k not in sources:
                    errors.append("ERROR %s: no sources entry for %r" % (path, k))
        for k in p.get("unavailable", {}):
            # A key is in series or in counts; either one holding numbers contradicts the reason.
            if p.get("series", {}).get(k, UNAVAILABLE) != UNAVAILABLE or p.get("counts", {}).get(k, UNAVAILABLE) != UNAVAILABLE:
                errors.append("ERROR poses[%d].unavailable.%s: the series has numbers" % (i, k))
        vr = p.get("visibleRenderers")
        if isinstance(vr, str) and vr != UNAVAILABLE:
            errors.append("ERROR poses[%d].visibleRenderers: must be an integer or %r" % (i, UNAVAILABLE))
    return errors


def check_doc(kind, doc, schema_path=None):
    """Schema and semantic errors of an in-memory document (an empty list when valid)."""
    schema_path = schema_path or (POSES_SCHEMA if kind == "poses" else RESULT_SCHEMA)
    try:
        schema = vm.load_json(schema_path)
    except (OSError, ValueError) as e:
        return ["ERROR schema: cannot read %s: %s" % (schema_path, e)]
    errors = []
    vm.schema_keywords(schema, errors)
    if errors:
        return errors
    errors += vm.check(doc, schema)
    if not errors:
        errors += semantic_poses(doc) if kind == "poses" else semantic_result(doc)
    return errors


def validate(kind, path, schema_path=None):
    """Returns (lines, ok, doc)."""
    schema_path = schema_path or (POSES_SCHEMA if kind == "poses" else RESULT_SCHEMA)
    try:
        schema = vm.load_json(schema_path)
    except (OSError, ValueError) as e:
        return ["ERROR schema: cannot read %s: %s" % (schema_path, e)], False, None
    errors = []
    vm.schema_keywords(schema, errors)
    if errors:
        return errors, False, None
    try:
        doc = vm.load_json(path)
    except (OSError, ValueError) as e:
        return ["ERROR %s: cannot read %s: %s" % (kind, path, e)], False, None
    errors += vm.check(doc, schema)
    if not errors:
        errors += semantic_poses(doc) if kind == "poses" else semantic_result(doc)
    if errors:
        return errors, False, doc
    shown = path.replace("\\", "/")
    if kind == "poses":
        return ["OK poses %s (map=%d poses=%d)" % (shown, doc["map"]["fileId"], len(doc["poses"]))], True, doc
    return ["OK result %s (tier=%s%s status=%s map=%d profile=%s poses=%d)" % (
        shown, doc["tier"], " estimate" if doc.get("kind") == "subtractive-estimate" else "",
        run_status(doc) if "status" in doc else "unknown (legacy, no status)",
        doc["map"]["fileId"], doc["profile"], len(doc["poses"]))], True, doc


def main(argv):
    args = list(argv)
    schema = None
    if "--schema" in args:
        i = args.index("--schema")
        if i + 1 >= len(args):
            print("usage: validate_perf.py poses|result <file>... [--schema <path>]")
            return 2
        schema = args[i + 1]
        del args[i:i + 2]
    if len(args) < 2 or args[0] not in ("poses", "result"):
        print("usage: validate_perf.py poses|result <file>... [--schema <path>]")
        return 2
    ok_all = True
    for path in args[1:]:
        lines, ok, _ = validate(args[0], path, schema)
        for line in lines:
            print(line)
        ok_all = ok_all and ok
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
