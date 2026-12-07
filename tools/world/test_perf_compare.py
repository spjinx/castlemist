"""Unit tests for validate_perf.py and perf_compare.py: python -I tools/world/test_perf_compare.py

Runs on the synthetic fixtures in tools/world/fixtures/perf (no export, no Unity)."""
import copy
import importlib.util
import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


vp = _load("validate_perf")
pc = _load("perf_compare")
FIX = os.path.join(HERE, "fixtures", "perf")
POSES = os.path.join(FIX, "poses.json")
RA = os.path.join(FIX, "result_a.json")
RB = os.path.join(FIX, "result_b.json")
# The pre-change result_a.json (commit 0c299de), verbatim: no run or pose status, no requested/actual/placement.
LEGACY = os.path.join(FIX, "result_legacy_nostatus.json")


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def run(fn, argv):
    out = io.StringIO()
    with redirect_stdout(out):
        code = fn(argv)
    return code, out.getvalue()


class TempJson:
    def __init__(self, doc):
        self.doc = doc

    def __enter__(self):
        fd, self.path = tempfile.mkstemp(suffix=".json")
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            json.dump(self.doc, f)
        return self.path

    def __exit__(self, *a):
        os.remove(self.path)


def errors_of(kind, doc):
    with TempJson(doc) as p:
        lines, ok, _ = vp.validate(kind, p)
    return ok, "\n".join(lines)


class Poses(unittest.TestCase):
    def test_fixture_valid(self):
        code, out = run(vp.main, ["poses", POSES])
        self.assertEqual(code, 0, out)
        self.assertTrue(out.startswith("OK poses"), out)

    def test_too_few_frames(self):
        d = load(POSES)
        d["poses"][0]["frames"] = 299
        ok, msg = errors_of("poses", d)
        self.assertFalse(ok)
        self.assertIn("below minimum 300", msg)

    def test_duplicate_name(self):
        d = load(POSES)
        d["poses"][1]["name"] = d["poses"][0]["name"]
        ok, msg = errors_of("poses", d)
        self.assertFalse(ok)
        self.assertIn("duplicate pose name", msg)

    def test_bad_height_and_position(self):
        d = load(POSES)
        d["poses"][0]["height"] = "eye"
        d["poses"][1]["position"] = [1, 2]
        ok, msg = errors_of("poses", d)
        self.assertFalse(ok)
        self.assertIn("must be one of", msg)
        self.assertIn("minimum 3", msg)

    def test_pitch_range_and_unknown_key(self):
        d = load(POSES)
        d["poses"][0]["pitch"] = 95
        d["poses"][0]["fov"] = 90
        ok, msg = errors_of("poses", d)
        self.assertFalse(ok)
        self.assertIn("above maximum 90", msg)
        self.assertIn("unexpected property", msg)

    def test_budget_is_a_field(self):
        d = load(POSES)
        del d["frameBudgetMs"]
        ok, msg = errors_of("poses", d)
        self.assertFalse(ok)
        self.assertIn("frameBudgetMs", msg)
        d["frameBudgetMs"] = 11.1
        self.assertTrue(errors_of("poses", d)[0])

    def test_supported_upper_bounds(self):
        # The C# reader narrows to int/long/float: the schema bounds what it can hold.
        for path, value, needle in ((("poses", 0, "frames"), 2147483648, "above maximum 100000"),
                                    (("map", "fileId"), 4294967296, "above maximum 4294967295"),
                                    (("poses", 0, "settleSeconds"), 3601, "above maximum 3600")):
            d = load(POSES)
            o = d
            for k in path[:-1]:
                o = o[k]
            o[path[-1]] = value
            ok, msg = errors_of("poses", d)
            self.assertFalse(ok, path)
            self.assertIn(needle, msg)
        d = load(POSES)
        d["poses"][0]["position"] = [0, 1e7, 0]
        ok, msg = errors_of("poses", d)
        self.assertFalse(ok)
        self.assertIn("above maximum 1000000", msg)
        d = load(POSES)
        d["poses"][0]["frames"] = 100000
        d["map"]["fileId"] = 4294967295
        self.assertTrue(errors_of("poses", d)[0])


def capture_c(median, p95, mx=20):
    """A raw tier C capture of one pose with one series."""
    d = load(RA)
    d["tier"] = "C"
    d["frameBudgetMs"] = None
    d["sources"] = {"frameMs": {"source": "PresentMon", "column": "MsBetweenPresents"}}
    pose = d["poses"][0]
    pose["series"] = {"frameMs": {"n": 300, "avg": median, "median": median, "p95": p95, "max": mx, "overThreshold": 10}}
    pose["counts"] = {}
    pose["unavailable"] = {}
    d["poses"] = [pose]
    return d


class Results(unittest.TestCase):
    def test_fixtures_valid(self):
        code, out = run(vp.main, ["result", RA, RB])
        self.assertEqual(code, 0, out)
        self.assertEqual(out.count("OK result"), 2, out)

    def test_zero_is_not_unavailable(self):
        d = load(RA)
        d["poses"][0]["series"]["gpuMs"] = "0"
        ok, msg = errors_of("result", d)
        self.assertFalse(ok)
        self.assertIn("must be 'unavailable'", msg)

    def test_stats_consistency(self):
        d = load(RA)
        s = d["poses"][0]["series"]["mainThreadMs"]
        s["p95"] = s["max"] + 1
        s["overThreshold"] = s["n"] + 1
        ok, msg = errors_of("result", d)
        self.assertFalse(ok)
        self.assertIn("outside [0, max", msg)
        self.assertIn("more than n=", msg)

    def test_time_series_needs_threshold_count(self):
        d = load(RA)
        del d["poses"][0]["series"]["mainThreadMs"]["overThreshold"]
        ok, msg = errors_of("result", d)
        self.assertFalse(ok)
        self.assertIn("needs overThreshold", msg)

    def test_over_budget_needs_budget(self):
        d = load(RB)
        d["frameBudgetMs"] = None
        ok, msg = errors_of("result", d)
        self.assertFalse(ok)
        self.assertIn("frameBudgetMs is null", msg)

    def test_unavailable_reason_with_numbers(self):
        d = load(RB)
        d["poses"][0]["unavailable"] = {"gpuMs": "said unavailable"}
        ok, msg = errors_of("result", d)
        self.assertFalse(ok)
        self.assertIn("unavailable.gpuMs: the series has numbers", msg)
        d = load(RB)
        d["poses"][0]["unavailable"] = {"batches": "said unavailable"}
        ok, msg = errors_of("result", d)
        self.assertIn("unavailable.batches: the series has numbers", msg)

    def test_series_needs_source_and_tier(self):
        d = load(RA)
        del d["sources"]["playerLoopMs"]
        d["tier"] = "D"
        ok, msg = errors_of("result", d)
        self.assertFalse(ok)
        self.assertIn("must be one of", msg)
        d["tier"] = "A"
        ok, msg = errors_of("result", d)
        self.assertIn("no sources entry for 'playerLoopMs'", msg)

    def test_status_optional_and_consistent(self):
        d = load(RA)
        del d["status"]   # a legacy v1 file: valid, status unknown, not complete
        ok, msg = errors_of("result", d)
        self.assertTrue(ok, msg)
        self.assertIn("status=unknown (legacy, no status)", msg)
        self.assertEqual(vp.run_status(d), "unknown")
        d = load(RA)
        d["status"] = "done"
        self.assertFalse(errors_of("result", d)[0])
        d = load(RA)
        d["poses"][0]["status"] = "incomplete"
        d["poses"][0]["problems"] = ["view not held"]
        ok, msg = errors_of("result", d)
        self.assertFalse(ok)
        self.assertIn("poses[0].status: 'incomplete' in a complete run", msg)
        self.assertIn("poses[0].problems: listed in a complete run", msg)
        d["status"] = "incomplete"
        self.assertTrue(errors_of("result", d)[0])   # kept as a diagnosis, valid as an incomplete run
        d = load(RA)
        d["poses"][0]["frames"] = 12
        ok, msg = errors_of("result", d)
        self.assertIn("12 of 300 requested in a complete run", msg)
        d["status"] = "aborted"
        self.assertTrue(errors_of("result", d)[0])

    def test_tier_c_estimate_valid_raw_delta_invalid(self):
        # The review's case: world median 10, p95 12; empty world median 8, p95 11.
        world, empty = capture_c(10, 12), capture_c(8, 11)
        self.assertTrue(errors_of("result", world)[0])
        self.assertTrue(errors_of("result", empty)[0])
        est = pc.subtract(world, empty, "w.json", "e.json")
        s = est["poses"][0]["series"]["frameMs"]
        self.assertEqual((s["median"], s["p95"]), (2, 1))   # median above p95: a difference, not a distribution
        self.assertEqual(est["kind"], "subtractive-estimate")
        self.assertEqual(est["subtractedFrom"], {"world": "w.json", "reference": "e.json"})
        ok, msg = errors_of("result", est)
        self.assertTrue(ok, msg)
        # The same numbers presented as a raw capture are rejected.
        raw = copy.deepcopy(est)
        del raw["kind"]
        del raw["subtractedFrom"]
        raw["poses"][0]["series"]["frameMs"]["overThreshold"] = 0
        ok, msg = errors_of("result", raw)
        self.assertFalse(ok)
        self.assertIn("median 2 above p95 1", msg)
        # A negative difference is a legal estimate, and the estimate's own rules hold.
        neg = pc.subtract(capture_c(8, 11), capture_c(10, 12))
        self.assertTrue(errors_of("result", neg)[0])
        bad = copy.deepcopy(est)
        bad["poses"][0]["series"]["frameMs"]["overThreshold"] = 3
        bad["tier"] = "A"
        del bad["subtractedFrom"]
        ok, msg = errors_of("result", bad)
        self.assertFalse(ok)
        self.assertIn("no frame counts", msg)
        self.assertIn("tier C only", msg)
        self.assertIn("names the two captures", msg)

    def test_subtract_refuses_non_captures_and_other_viewpoints(self):
        world, empty = capture_c(10, 12), capture_c(8, 11)
        with self.assertRaises(ValueError):
            pc.subtract(load(RA), empty)
        moved = copy.deepcopy(empty)
        moved["poses"][0]["requested"]["position"][0] += 5
        with self.assertRaises(ValueError):   # its only pose is left out
            pc.subtract(world, moved)
        with tempfile.TemporaryDirectory() as t:
            w, e, o = (os.path.join(t, n) for n in ("w.json", "e.json", "est.json"))
            for path, doc in ((w, world), (e, empty)):
                with open(path, "w", encoding="utf-8") as f:
                    json.dump(doc, f)
            code, out = run(pc.main, ["--subtract", w, e, "-o", o])
            self.assertEqual(code, 0, out)
            self.assertIn("OK result", out)
            self.assertIn("estimate", out)
            code, out = run(pc.main, ["--subtract", w, e, "-o", o])
            self.assertEqual(code, 1, out)
            self.assertIn("never overwritten", out)
            code, out = run(pc.main, [w, o])
            self.assertIn("kinds differ (capture vs subtractive-estimate)", out)

    def test_ftm_alignment_fields(self):
        # R6 PERF2: the optional alignment verdict validates; an unknown verdict does not; files without it still do.
        d = load(RA)
        d["poses"][0]["ftmFrames"] = {"attribution": "unavailable", "accepted": 0, "unverified": 0, "unattributed": 0,
                                      "drained": True, "maxDrainFrames": 30, "alignment": "not-shown",
                                      "alignmentDetail": "the frame times were too even",
                                      "unavailableReason": "clock agreement not shown: the frame times were too even"}
        ok, msg = errors_of("result", d)
        self.assertTrue(ok, msg)
        d["poses"][0]["ftmFrames"]["alignment"] = "maybe"
        ok, msg = errors_of("result", d)
        self.assertFalse(ok)
        del d["poses"][0]["ftmFrames"]["alignment"]
        del d["poses"][0]["ftmFrames"]["alignmentDetail"]
        ok, msg = errors_of("result", d)
        self.assertTrue(ok, msg)

    def test_legacy_file_without_status(self):
        doc = load(LEGACY)
        self.assertNotIn("status", doc)
        code, out = run(vp.main, ["result", LEGACY])
        self.assertEqual(code, 0, out)
        self.assertIn("status=unknown (legacy, no status)", out)
        # Compared with a warning, both ways; never "complete".
        code, out = run(pc.main, [LEGACY, RA])
        self.assertEqual(code, 0, out)
        self.assertIn("status=unknown", out.splitlines()[0])
        self.assertIn("WARNING the before run has no status (a legacy file written before status existed)", out)
        res = pc.compare(load(RA), doc)
        self.assertEqual(res["after"]["status"], "unknown")
        self.assertTrue(any("the after run has no status" in w for w in res["warnings"]), res["warnings"])
        self.assertIn("requested view unknown in after", res["poses"][0]["warnings"])
        # Never a complete subtraction input.
        world, empty = capture_c(10, 12), capture_c(8, 11)
        del empty["status"]
        est = pc.subtract(world, empty)
        self.assertEqual(est["status"], "incomplete")
        self.assertTrue(any("unknown (empty world)" in l for l in est["limitations"]), est["limitations"])

    def test_subtract_one_to_one(self):
        # R4 P14: two complete captures, one matching pose and one at another viewpoint. Before: a "complete"
        # estimate of the first pose only. Now: refused, or written incomplete with the omission named.
        world, empty = capture_c(10, 12), capture_c(8, 11)
        second = copy.deepcopy(world["poses"][0])
        second["name"] = "vista"
        world["poses"].append(second)
        moved = copy.deepcopy(second)
        moved["requested"]["position"][0] += 5
        empty["poses"].append(moved)
        with self.assertRaises(ValueError) as e:
            pc.subtract(world, empty)
        self.assertIn("pose vista: not the same viewpoint", str(e.exception))
        est = pc.subtract(world, empty, allow_incomplete=True)
        self.assertEqual(est["status"], "incomplete")
        self.assertEqual([p["name"] for p in est["poses"]], ["hotspot0"])
        self.assertTrue(any(l.startswith("pose vista: not the same viewpoint") and l.endswith("left out") for l in est["limitations"]))
        self.assertTrue(errors_of("result", est)[0])
        # A pose only in the empty-world capture is an omission too (the world loop alone missed it).
        world, empty = capture_c(10, 12), capture_c(8, 11)
        extra = copy.deepcopy(empty["poses"][0])
        extra["name"] = "interior"
        empty["poses"].append(extra)
        with self.assertRaises(ValueError) as e:
            pc.subtract(world, empty)
        self.assertIn("pose interior: not in the world capture", str(e.exception))
        # Different frame counts: requested 300 vs 450 (complete runs). Before: complete, then rejected by its own validator.
        world, empty = capture_c(10, 12), capture_c(8, 11)
        empty["poses"][0]["requested"]["frames"] = 450
        empty["poses"][0]["frames"] = 450
        self.assertTrue(errors_of("result", empty)[0])
        with self.assertRaises(ValueError) as e:
            pc.subtract(world, empty)
        self.assertIn("frame counts differ (world requested 300 recorded 300, empty-world requested 450 recorded 450)", str(e.exception))
        with self.assertRaises(ValueError) as e:   # its only pose left out: nothing to estimate, even incomplete
            pc.subtract(world, empty, allow_incomplete=True)
        self.assertIn("no pose of the world capture has a matching empty-world pose", str(e.exception))
        # All matched: complete, and valid.
        est = pc.subtract(capture_c(10, 12), capture_c(8, 11))
        self.assertEqual(est["status"], "complete")
        self.assertTrue(errors_of("result", est)[0])

    def test_subtract_cli_incomplete(self):
        world, empty = capture_c(10, 12), capture_c(8, 11)
        second = copy.deepcopy(world["poses"][0])
        second["name"] = "vista"
        world["poses"].append(second)
        with tempfile.TemporaryDirectory() as t:
            w, e, o = (os.path.join(t, n) for n in ("w.json", "e.json", "est.json"))
            for path, doc in ((w, world), (e, empty)):
                with open(path, "w", encoding="utf-8") as f:
                    json.dump(doc, f)
            code, out = run(pc.main, ["--subtract", w, e, "-o", o])
            self.assertEqual(code, 1, out)
            self.assertIn("pose vista: not in the empty-world capture", out)
            self.assertFalse(os.path.exists(o), "nothing written on failure")
            code, out = run(pc.main, ["--subtract", w, e, "-o", o, "--allow-incomplete"])
            self.assertEqual(code, 0, out)
            self.assertIn("status=incomplete", out)
            self.assertIn("WARNING subtract: the estimate is incomplete", out)
            self.assertEqual(load(o)["status"], "incomplete")


class Compare(unittest.TestCase):
    def setUp(self):
        self.res = pc.compare(load(RA), load(RB), RA, RB)

    def test_tiers_labelled_and_warned(self):
        self.assertEqual(self.res["before"]["tier"], "A")
        self.assertEqual(self.res["after"]["tier"], "B")
        self.assertTrue(any(w.startswith("tiers differ (A vs B)") for w in self.res["warnings"]), self.res["warnings"])
        self.assertTrue(any("synthetic fixture" in w for w in self.res["warnings"]))
        self.assertTrue(any("frameBudgetMs differs" in w for w in self.res["warnings"]))
        self.assertTrue(any("series mainThreadMs has a different source" in w for w in self.res["warnings"]))

    def test_deltas(self):
        p0 = self.res["poses"][0]
        self.assertEqual(p0["name"], "hotspot0")
        m = p0["series"]["mainThreadMs"]
        self.assertEqual(m["median"]["delta"], -2.5)
        self.assertAlmostEqual(m["median"]["pct"], -25.0)
        self.assertEqual(m["max"]["delta"], -4)
        self.assertEqual(m["overThreshold"], {"before": 280, "after": 100})
        self.assertEqual(m["overBudget"], {"before": None, "after": 10})
        self.assertEqual(p0["series"]["batches"]["avg"]["delta"], -200)

    def test_unavailable_never_zero(self):
        p0 = self.res["poses"][0]
        self.assertEqual(p0["series"]["gpuMs"], {"unavailable": ["before"]})
        self.assertEqual(p0["series"]["playerLoopMs"], {"unavailable": ["after"]})
        p1 = self.res["poses"][1]
        self.assertEqual(p1["missing"]["playerLoopMs"], "only before")
        self.assertNotIn("gpuMs", p1["series"])

    def test_unmatched_poses(self):
        self.assertEqual(self.res["onlyInBefore"], ["onlyInA"])
        self.assertEqual(self.res["onlyInAfter"], ["onlyInB"])
        self.assertEqual([p["name"] for p in self.res["poses"]], ["hotspot0", "hotspot1"])

    def test_same_tier_no_tier_warning(self):
        a = load(RA)
        b = copy.deepcopy(a)
        b["poses"][0]["series"]["mainThreadMs"]["median"] = 9
        res = pc.compare(a, b)
        self.assertFalse(any(w.startswith("tiers differ") for w in res["warnings"]))
        self.assertEqual(res["poses"][0]["series"]["mainThreadMs"]["median"]["delta"], -1)

    def test_text_output(self):
        code, out = run(pc.main, [RA, RB])
        self.assertEqual(code, 0, out)
        lines = out.splitlines()
        self.assertTrue(lines[0].startswith("COMPARE before=") and "tier=A" in lines[0])
        self.assertIn("tier=B", lines[1])
        self.assertIn("WARNING tiers differ (A vs B)", out)
        self.assertIn("POSE hotspot0 (tier A -> B; frames 300 -> 300)", out)
        self.assertIn("gpuMs                      n/a (unavailable in before)", out)
        self.assertIn("median 10 -> 7.500 (-2.500 -25.0%)", out)
        self.assertIn("ONLY_BEFORE pose onlyInA", out)
        self.assertIn("ONLY_AFTER pose onlyInB", out)

    def test_series_filter_and_json(self):
        code, out = run(pc.main, [RA, RB, "--json", "--series", "gpuMs"])
        self.assertEqual(code, 0, out)
        res = json.loads(out)
        self.assertEqual(set(res["poses"][0]["series"]), {"gpuMs"})

    def test_other_viewpoint_is_refused(self):
        a = load(RA)
        for change in (lambda p: p["requested"]["position"].__setitem__(0, 614),          # spawn edited: 1 m
                       lambda p: p["requested"].__setitem__("yaw", 183),                  # 1 degree
                       lambda p: p.__setitem__("placement", "camera"),                    # ClientSim fallback
                       lambda p: p["actual"]["position"].__setitem__(2, 194.2),           # actual view moved
                       lambda p: p["actual"].__setitem__("pitch", 5)):
            b = copy.deepcopy(a)
            change(b["poses"][0])
            res = pc.compare(a, b)
            self.assertEqual([r["name"] for r in res["refused"]], ["hotspot0"])
            self.assertEqual([p["name"] for p in res["poses"]], ["hotspot1", "onlyInA"])
            with TempJson(a) as pa, TempJson(b) as pb:
                code, out = run(pc.main, [pa, pb])
            self.assertEqual(code, 1, out)
            self.assertIn("REFUSED pose hotspot0: not the same viewpoint", out)
            self.assertNotIn("POSE hotspot0", out)

    def test_viewpoint_tolerances_and_wrap(self):
        a = load(RA)
        b = copy.deepcopy(a)
        b["poses"][0]["requested"]["position"][0] += 0.005
        b["poses"][0]["actual"]["position"][1] += 0.04
        b["poses"][0]["actual"]["yaw"] = 182 - 360 + 0.5    # -177.5 is 0.5 degree from 182
        res = pc.compare(a, b)
        self.assertEqual(res["refused"], [])
        self.assertEqual(len(res["poses"]), 3)

    def test_unknown_view_warns_and_status_warns(self):
        a = load(RA)
        b = copy.deepcopy(a)
        b["poses"][0]["actual"] = None
        del b["poses"][1]["requested"]
        b["status"] = "incomplete"
        b["poses"][0]["status"] = "incomplete"
        res = pc.compare(a, b)
        self.assertEqual(res["refused"], [])
        self.assertIn("actual view unknown in after", res["poses"][0]["warnings"])
        self.assertIn("requested view unknown in after", res["poses"][1]["warnings"])
        self.assertTrue(any("the after run is incomplete" in w for w in res["warnings"]), res["warnings"])
        self.assertIn("  WARNING actual view unknown in after", "\n".join(pc.format_text(res)))

    def test_invalid_input_is_exit_1(self):
        d = load(RA)
        d["poses"][0]["series"]["gpuMs"] = 0
        with TempJson(d) as p:
            code, out = run(pc.main, [p, RB])
        self.assertEqual(code, 1, out)
        self.assertIn("ERROR", out)


if __name__ == "__main__":
    unittest.main(verbosity=1)
