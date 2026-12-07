#!/usr/bin/env python
"""Per-pose deltas between two G3-T2 perf runs (castlemist-perf JSON).

    python -I tools/world/perf_compare.py <before.json> <after.json> [--json] [--series k1,k2,...]
    python -I tools/world/perf_compare.py --subtract <world.json> <empty.json> [-o <estimate.json>] [--allow-incomplete]

Both files are validated first (validate_perf.py result); an invalid file is
exit 1. Poses are matched by name; a pose in only one file is listed, not
compared. A matched pose is compared only when both runs looked from the same
place: the requested position (within 0.01 m), yaw and pitch (0.1 degree,
wrapped) and height, the placement ("clientsim-player", "camera", ...), and
the actual view (0.05 m, 1 degree) must agree. Otherwise the pose is REFUSED
with the reasons and no deltas are printed. A pose whose requested or actual
view is unknown on a side is compared with a WARNING saying so.

For every series and count both poses have, prints before -> after and the
delta of avg, median, p95 and max (and the percentage when before is not 0).
A series that is "unavailable" on either side prints "n/a" with the side
that lacks it, never a zero delta.

Every output starts with each run's tier and status. When the tiers differ
(A editor, B standalone stereo, C client), a "WARNING tiers differ" line says
the deltas are not like-for-like; likewise for a different map, thresholdMs,
profile, series source or kind (capture / subtractive-estimate), and for a run
whose status is not "complete". Exit 0 when every matched pose was compared,
1 when a file is invalid or a pose was refused, 2 on a usage error.

--json prints one JSON object instead (keys: before, after, warnings, poses,
refused, onlyInBefore, onlyInAfter); --series limits the keys compared.

A legacy file written before "status" existed is compared with a warning that
its status is unknown; it is never treated as a complete run.

--subtract writes the Tier C subtractive estimate (castlemist-perf, kind
"subtractive-estimate") of a world capture minus an empty-world capture, both
raw tier C captures: per pose, each statistic is world minus empty, signed.
Poses are matched one-to-one by name, and a matched pair must share the
viewpoint and the frame counts (requested and recorded). A pose missing from
either capture, a different viewpoint or different frame counts makes the
estimate incomplete: the command then fails (exit 1, nothing written) unless
--allow-incomplete is given, which writes it with status "incomplete" and each
left-out pose named in limitations. The estimate is "complete" only when every
pose of both captures matched and both captures are complete. The estimate is
not a distribution and has no frame counts; the two captures stay the
measurements. It is validated before -o is created. Without -o it prints the
JSON. Standard library only.
"""
import importlib.util
import json
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("validate_perf", os.path.join(HERE, "validate_perf.py"))
vp = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(vp)

STATS = ("avg", "median", "p95", "max")
UNAVAILABLE = vp.UNAVAILABLE
REQUESTED_POS_M, REQUESTED_DEG = 0.01, 0.1
ACTUAL_POS_M, ACTUAL_DEG = 0.05, 1.0


def _run_info(doc, path):
    return {"file": path.replace("\\", "/"), "tier": doc["tier"], "profile": doc["profile"], "when": doc["when"],
            "map": doc["map"]["fileId"], "thresholdMs": doc["thresholdMs"], "frameBudgetMs": doc["frameBudgetMs"],
            "fixture": bool(doc.get("fixture", False)), "status": vp.run_status(doc),
            "legacyStatus": "status" not in doc,
            "kind": doc.get("kind", "capture")}


def _angle(a, b):
    d = (a - b) % 360.0
    return min(d, 360.0 - d)


def _view(v):
    """(position, yaw, pitch) from a requested/actual object, or None when it lacks them."""
    if not isinstance(v, dict):
        return None
    pos, yaw, pitch = v.get("position"), v.get("yaw"), v.get("pitch")
    nums = (int, float)
    if not (isinstance(pos, list) and len(pos) == 3 and all(isinstance(x, nums) for x in pos)
            and isinstance(yaw, nums) and isinstance(pitch, nums)):
        return None
    return pos, yaw, pitch


def _view_diff(a, b, pos_tol, deg_tol):
    """Why two views differ, or [] when they agree within the tolerances."""
    why = []
    dist = sum((x - y) ** 2 for x, y in zip(a[0], b[0])) ** 0.5
    if dist > pos_tol:
        why.append("position %.3f m apart" % dist)
    for i, k in ((1, "yaw"), (2, "pitch")):
        d = _angle(a[i], b[i])
        if d > deg_tol:
            why.append("%s %.2f deg apart" % (k, d))
    return why


def viewpoint(p, q):
    """(refusals, warnings) for comparing pose p (before) with q (after)."""
    refuse, warn = [], []
    ra, rb = _view(p.get("requested")), _view(q.get("requested"))
    if ra is None or rb is None:
        warn.append("requested view unknown in %s" % " and ".join(s for s, v in (("before", ra), ("after", rb)) if v is None))
    else:
        refuse += ["requested " + w for w in _view_diff(ra, rb, REQUESTED_POS_M, REQUESTED_DEG)]
    ha, hb = (p.get("requested") or {}).get("height"), (q.get("requested") or {}).get("height")
    if ha is not None and hb is not None and ha != hb:
        refuse.append("requested height %s vs %s" % (ha, hb))
    pa, pb = p.get("placement"), q.get("placement")
    if pa is None or pb is None:
        warn.append("placement unknown in %s" % " and ".join(s for s, v in (("before", pa), ("after", pb)) if v is None))
    elif pa != pb:
        refuse.append("placement %s vs %s" % (pa or "none", pb or "none"))
    aa, ab = _view(p.get("actual")), _view(q.get("actual"))
    if aa is None or ab is None:
        warn.append("actual view unknown in %s" % " and ".join(s for s, v in (("before", aa), ("after", ab)) if v is None))
    else:
        refuse += ["actual " + w for w in _view_diff(aa, ab, ACTUAL_POS_M, ACTUAL_DEG)]
    return refuse, warn


def _delta(a, b):
    if isinstance(a, str) or isinstance(b, str):
        missing = [side for side, v in (("before", a), ("after", b)) if isinstance(v, str)]
        return {"unavailable": missing}
    out = {}
    for k in STATS:
        d = b[k] - a[k]
        out[k] = {"before": a[k], "after": b[k], "delta": d, "pct": (d / a[k] * 100.0) if a[k] else None}
    for k in ("overThreshold", "overBudget"):
        if k in a or k in b:
            out[k] = {"before": a.get(k), "after": b.get(k)}
    out["n"] = {"before": a["n"], "after": b["n"]}
    return out


def compare(before, after, before_path="before", after_path="after", only=None):
    """Returns the comparison as a dict (the --json shape)."""
    ia, ib = _run_info(before, before_path), _run_info(after, after_path)
    warnings = []
    if ia["tier"] != ib["tier"]:
        warnings.append("tiers differ (%s vs %s): the deltas mix measurement methods and are not like-for-like"
                        % (ia["tier"], ib["tier"]))
    if ia["map"] != ib["map"]:
        warnings.append("maps differ (%d vs %d)" % (ia["map"], ib["map"]))
    if ia["thresholdMs"] != ib["thresholdMs"]:
        warnings.append("thresholdMs differs (%s vs %s): overThreshold counts are not comparable"
                        % (ia["thresholdMs"], ib["thresholdMs"]))
    if ia["frameBudgetMs"] != ib["frameBudgetMs"]:
        warnings.append("frameBudgetMs differs (%s vs %s): overBudget counts are not comparable"
                        % (ia["frameBudgetMs"], ib["frameBudgetMs"]))
    if ia["profile"] != ib["profile"]:
        warnings.append("profiles differ (%s vs %s)" % (ia["profile"], ib["profile"]))
    if ia["fixture"] or ib["fixture"]:
        warnings.append("a synthetic fixture is involved: its numbers are not measurements")
    for side, info in (("before", ia), ("after", ib)):
        if info["legacyStatus"]:
            warnings.append("the %s run has no status (a legacy file written before status existed): unknown, not a "
                            "verified complete run; its poses may be partial or not held" % side)
        elif info["status"] != "complete":
            warnings.append("the %s run is %s, not complete: its poses may be partial or not held" % (side, info["status"]))
    if ia["kind"] != ib["kind"]:
        warnings.append("kinds differ (%s vs %s): an estimate is a difference, not a capture" % (ia["kind"], ib["kind"]))
    sa, sb = before["sources"], after["sources"]
    for k in sorted(set(sa) & set(sb)):
        if (only is None or k in only) and sa[k] != sb[k]:
            warnings.append("series %s has a different source (%s vs %s)" % (k, _src(sa[k]), _src(sb[k])))

    pa = {p["name"]: p for p in before["poses"]}
    pb = {p["name"]: p for p in after["poses"]}
    poses, refused = [], []
    for p in before["poses"]:
        name = p["name"]
        if name not in pb:
            continue
        q = pb[name]
        why, warn = viewpoint(p, q)
        if why:
            refused.append({"name": name, "reasons": why})
            continue
        row = {"name": name, "frames": {"before": p["frames"], "after": q["frames"]}, "series": {}, "missing": {},
               "warnings": warn}
        for group in ("series", "counts"):
            ga, gb = p.get(group, {}), q.get(group, {})
            for k in list(ga) + [x for x in gb if x not in ga]:
                if only is not None and k not in only:
                    continue
                if k in ga and k in gb:
                    row["series"][k] = _delta(ga[k], gb[k])
                else:
                    row["missing"][k] = "only before" if k in ga else "only after"
        poses.append(row)
    return {"before": ia, "after": ib, "warnings": warnings, "poses": poses, "refused": refused,
            "onlyInBefore": [n for n in pa if n not in pb], "onlyInAfter": [n for n in pb if n not in pa]}


def _src(s):
    return "/".join(str(s[k]) for k in ("source", "marker", "category") if k in s)


def _num(v):
    return "%.3f" % v if isinstance(v, float) and v != int(v) else "%d" % v if isinstance(v, (int, float)) else str(v)


def format_text(res):
    a, b = res["before"], res["after"]
    lines = ["COMPARE before=%s tier=%s status=%s profile=%s when=%s" % (a["file"], a["tier"], a["status"], a["profile"], a["when"]),
             "        after=%s tier=%s status=%s profile=%s when=%s" % (b["file"], b["tier"], b["status"], b["profile"], b["when"])]
    lines += ["WARNING " + w for w in res["warnings"]]
    for row in res["poses"]:
        lines.append("POSE %s (tier %s -> %s; frames %d -> %d)" % (row["name"], a["tier"], b["tier"],
                                                                    row["frames"]["before"], row["frames"]["after"]))
        for w in row["warnings"]:
            lines.append("  WARNING %s" % w)
        for k, d in row["series"].items():
            if "unavailable" in d:
                lines.append("  %-26s n/a (unavailable in %s)" % (k, " and ".join(d["unavailable"])))
                continue
            parts = []
            for s in STATS:
                x = d[s]
                pct = "" if x["pct"] is None else " %+.1f%%" % x["pct"]
                parts.append("%s %s -> %s (%+.3f%s)" % (s, _num(x["before"]), _num(x["after"]), x["delta"], pct))
            extra = ""
            for s in ("overThreshold", "overBudget"):
                if s in d:
                    extra += " %s %s -> %s" % (s, d[s]["before"], d[s]["after"])
            lines.append("  %-26s %s%s" % (k, "; ".join(parts), extra))
        for k, why in row["missing"].items():
            lines.append("  %-26s n/a (%s)" % (k, why))
    for r in res["refused"]:
        lines.append("REFUSED pose %s: not the same viewpoint (%s); no deltas" % (r["name"], "; ".join(r["reasons"])))
    for n in res["onlyInBefore"]:
        lines.append("ONLY_BEFORE pose %s" % n)
    for n in res["onlyInAfter"]:
        lines.append("ONLY_AFTER pose %s" % n)
    return lines


def _frames(p):
    """(requested frames, recorded frames) of a pose; requested None when unknown."""
    want = (p.get("requested") or {}).get("frames")
    return (want if isinstance(want, int) and not isinstance(want, bool) else None), p["frames"]


def subtract(world, empty, world_path="world", empty_path="empty", allow_incomplete=False):
    """The tier C subtractive estimate (a castlemist-perf dict) of world minus empty. Poses are matched one-to-one by
    name; a pose missing on either side, another viewpoint or other frame counts is left out. Raises ValueError when
    the two are not raw tier C captures of one map, when no pose matched, or (unless allow_incomplete) when any pose
    was left out. The status is complete only when every pose of both captures matched and both are complete."""
    for name, d in (("world", world), ("empty", empty)):
        if d["tier"] != "C" or d.get("kind", "capture") != "capture":
            raise ValueError("%s: not a raw tier C capture (tier %s, kind %s)" % (name, d["tier"], d.get("kind", "capture")))
    if world["map"]["fileId"] != empty["map"]["fileId"]:
        raise ValueError("maps differ (%d vs %d)" % (world["map"]["fileId"], empty["map"]["fileId"]))
    ref = {p["name"]: p for p in empty["poses"]}
    names = {p["name"] for p in world["poses"]}
    limits = ["Tier C subtractive estimate: each statistic is the world capture's minus the empty-world capture's, "
              "signed and computed per statistic; it is not a distribution (a difference of p95s is not the p95 of a "
              "difference). The two captures are the measurements."]
    omitted, notes, poses = [], [], []
    for p in world["poses"]:
        q = ref.get(p["name"])
        if q is None:
            omitted.append("pose %s: not in the empty-world capture" % p["name"])
            continue
        why, warn = viewpoint(p, q)
        if why:
            omitted.append("pose %s: not the same viewpoint (%s)" % (p["name"], "; ".join(why)))
            continue
        fw, fe = _frames(p), _frames(q)
        if fw != fe:
            omitted.append("pose %s: frame counts differ (world requested %s recorded %d, empty-world requested %s recorded %d)"
                           % (p["name"], fw[0], fw[1], fe[0], fe[1]))
            continue
        notes += ["pose %s: %s" % (p["name"], w) for w in warn]
        out = {k: p[k] for k in ("name", "requested", "actual", "placement") if k in p}
        out["frames"] = p["frames"]
        for group in ("series", "counts"):
            ga, gb = p.get(group, {}), q.get(group, {})
            res = {}
            for k in ga:
                if k not in gb:
                    continue
                a, b = ga[k], gb[k]
                if isinstance(a, str) or isinstance(b, str):
                    res[k] = UNAVAILABLE
                else:
                    res[k] = dict({s: a[s] - b[s] for s in STATS}, n=min(a["n"], b["n"]))
            out[group] = res
        out["notes"] = ["world frames %d, empty-world frames %d" % (p["frames"], q["frames"])]
        poses.append(out)
    omitted += ["pose %s: not in the world capture" % q["name"] for q in empty["poses"] if q["name"] not in names]
    if not poses:
        raise ValueError("no pose of the world capture has a matching empty-world pose (%s)" % "; ".join(omitted))
    if omitted and not allow_incomplete:
        raise ValueError("incomplete: %s (--allow-incomplete writes the estimate marked incomplete)" % "; ".join(omitted))
    statuses = (vp.run_status(world), vp.run_status(empty))
    complete = not omitted and statuses == ("complete", "complete")
    limits += [o + "; left out" for o in omitted] + notes
    if statuses != ("complete", "complete"):
        limits.append("the captures are %s (world) and %s (empty world), not both complete" % statuses)
    est = {"format": "castlemist-perf", "version": 1, "tier": "C", "kind": "subtractive-estimate",
           "status": "complete" if complete else "incomplete",
           "subtractedFrom": {"world": os.path.basename(world_path), "reference": os.path.basename(empty_path)},
           "map": world["map"], "profile": world["profile"], "when": world["when"], "thresholdMs": world["thresholdMs"],
           "frameBudgetMs": world["frameBudgetMs"], "environment": world["environment"],
           "sources": {k: v for k, v in world["sources"].items() if k in empty["sources"]},
           "poses": poses, "limitations": limits}
    if world.get("fixture") or empty.get("fixture"):
        est["fixture"] = True
    return est


def _subtract_main(args):
    usage = "usage: perf_compare.py --subtract <world.json> <empty.json> [-o <estimate.json>] [--allow-incomplete]"
    allow = "--allow-incomplete" in args
    if allow:
        args.remove("--allow-incomplete")
    out = None
    if "-o" in args:
        i = args.index("-o")
        if i + 1 >= len(args):
            print(usage)
            return 2
        out = args[i + 1]
        del args[i:i + 2]
    if len(args) != 2:
        print(usage)
        return 2
    docs = []
    for path in args:
        lines, ok, doc = vp.validate("result", path)
        if not ok:
            print("\n".join(lines))
            return 1
        docs.append(doc)
    try:
        est = subtract(docs[0], docs[1], args[0], args[1], allow)
    except ValueError as e:
        print("ERROR subtract: %s" % e)
        return 1
    errors = vp.check_doc("result", est)   # before anything is written
    if errors:
        print("\n".join(errors))
        print("ERROR subtract: the estimate does not validate; nothing written")
        return 1
    text = json.dumps(est, indent=1)
    if out is None:
        print(text)
        return 0
    try:
        with open(out, "x", encoding="utf-8", newline="\n") as f:
            f.write(text + "\n")
    except FileExistsError:
        print("ERROR subtract: %s exists (never overwritten)" % out)
        return 1
    lines, ok, _ = vp.validate("result", out)
    print("\n".join(lines))
    if est["status"] != "complete":
        print("WARNING subtract: the estimate is incomplete (see its limitations)")
    return 0 if ok else 1


def main(argv):
    args = list(argv)
    if args and args[0] == "--subtract":
        return _subtract_main(args[1:])
    as_json = "--json" in args
    if as_json:
        args.remove("--json")
    only = None
    if "--series" in args:
        i = args.index("--series")
        if i + 1 >= len(args):
            print("usage: perf_compare.py <before.json> <after.json> [--json] [--series k1,k2]")
            return 2
        only = set(x for x in args[i + 1].split(",") if x)
        del args[i:i + 2]
    if len(args) != 2:
        print("usage: perf_compare.py <before.json> <after.json> [--json] [--series k1,k2]")
        return 2
    docs = []
    bad = False
    for path in args:
        lines, ok, doc = vp.validate("result", path)
        if not ok:
            for line in lines:
                print(line)
            bad = True
        docs.append(doc)
    if bad:
        return 1
    res = compare(docs[0], docs[1], args[0], args[1], only)
    if as_json:
        print(json.dumps(res, indent=1, sort_keys=True))
    else:
        print("\n".join(format_text(res)))
    return 1 if res["refused"] else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
