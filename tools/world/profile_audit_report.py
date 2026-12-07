#!/usr/bin/env python3
"""WP04 profile audit report: per-field agreement of derive_profile with the hand table, by tier.

Inputs (written by castlemist's own CLI, never by reading the dat here):
  --tabled  <amat-recipe-audit .jsonl>   every tabled AMAT, engine default token, no MODL (ti0 = diffuse stand-in)
  --map     <name>=<profile-audit .jsonl> (repeatable) one world export's materials, real tokens and roles
Writes a Markdown report (--out) with:
  - per field and tier: agree / derivedSuperset / conflict / notDerivable, by AMAT, by material and by triangles;
  - the Read-tier conflict list;
  - the seed check (the 2026-11-18 likeHoles AMATs derive clips=true);
  - the materials.json profile vs the current table (stale rows);
  - the id / trait / default split and the default-profile AMATs with their derived profiles;
  - the gate: fields with zero Read-tier conflicts (both maps, by AMAT) and enough Read-tier samples.
"""
import argparse
import collections
import json
import sys

KINDS = ["agree", "derivedSuperset", "conflict", "notDerivable"]
LIKE_HOLES = [930313, 931317, 2602180, 2599733, 3374291, 2602183, 3376102, 2577380, 2602184, 2581993]
MIN_READ_AMATS = 20  # the gate's minimum sample of distinct Read-tier AMATs that settle the field
# Fields read off uniform names or the output alone, which the tabled audit's role stand-in cannot bias:
# for these the tabled audit's Read-tier AMATs also count toward the gate's sample.
ROLE_FREE = {"envScalar", "unlit", "premultiplyRgbByAlpha"}


def read_jsonl(path):
    rows = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            j = json.loads(line)
            if j.get("done"):
                continue
            rows.append(j)
    return rows


def field_kinds(row):
    """{field: (kind, table, derived)} with the notDerivable fields included."""
    out = {}
    for f in row.get("fields", []):
        out[f["field"]] = (f["kind"], f["table"], f["derived"])
    for n in row.get("notDerivable", []):
        out[n] = ("notDerivable", "", "")
    return out


def pct(a, b):
    return "-" if b == 0 else f"{100.0 * a / b:.1f}%"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tabled", required=True)
    ap.add_argument("--map", action="append", default=[], help="name=path.jsonl")
    ap.add_argument("--out", required=True)
    ap.add_argument("--json-out", help="machine-readable summary (gate, tallies)")
    a = ap.parse_args()

    md = []
    w = md.append
    tabled = read_jsonl(a.tabled)
    maps = []
    for spec in a.map:
        name, path = spec.split("=", 1)
        maps.append((name, read_jsonl(path)))

    fields_order = []
    for r in tabled:
        for f in field_kinds(r):
            if f not in fields_order:
                fields_order.append(f)

    # ---- 1. tabled audit
    w("## 1. Tabled AMATs (engine default token, no MODL)\n")
    ok = [r for r in tabled if "fields" in r]
    w(f"{len(tabled)} AMATs of the hand table were read through castlemist's dat reader; {len(tabled) - len(ok)} failed. "
      "Each recipe comes from `extractAmat(0)` without a model, so texture index 0 is labelled `diffuse` as a "
      "stand-in (not asserted) and every other role is unknown: role-named fields (cutoutRole, opacityRole, "
      "decalMode, projectorRole) are settled only for AMATs with one material texture.\n")
    tab = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
    tab_read_settled = collections.Counter()
    for r in ok:
        for f, (k, _, _) in field_kinds(r).items():
            tab[r["source"]][f][k] += 1
            if r["source"] == "read" and k in ("agree", "derivedSuperset"):
                tab_read_settled[f] += 1
    tabled_read_conflicts = {}
    for tier in ["read", "alias", "signature"]:
        w(f"\n**{tier}** ({sum(1 for r in ok if r['source'] == tier)} AMATs)\n")
        w("| field | agree | superset | conflict | not derivable | agreement (settled) |")
        w("|---|---|---|---|---|---|")
        for f in fields_order:
            c = tab[tier][f]
            settled = c["agree"] + c["derivedSuperset"] + c["conflict"]
            if settled == 0:
                continue
            w(f"| {f} | {c['agree']} | {c['derivedSuperset']} | {c['conflict']} | {c['notDerivable']} | {pct(c['agree'], settled)} |")
            if tier == "read":
                tabled_read_conflicts[f] = c["conflict"]

    # seed check
    w("\n### Seed check: the 2026-11-18 likeHoles AMATs\n")
    by_id = {r["amat"]: r for r in tabled}
    w("| AMAT | tier | derived clips | evidence kind |")
    w("|---|---|---|---|")
    for i in LIKE_HOLES:
        r = by_id.get(i)
        if not r:
            w(f"| {i} | not in the audit | - | - |")
            continue
        k = field_kinds(r).get("clips", ("?", "", ""))
        w(f"| {i} | {r['source']} | {k[2] or 'not derivable'} | {k[0]} |")

    # ---- 2. maps
    gate_tally = collections.defaultdict(lambda: collections.defaultdict(set))  # field -> kind -> {amat} (read tier)
    summary = {"maps": {}}
    for mi, (name, rows) in enumerate(maps):
        w(f"\n## 2.{mi + 1} {name}: materials of the export, real tokens and roles\n")
        mats = [r for r in rows if "how" in r]
        hows = collections.Counter(r["how"] for r in mats)
        amats_by_how = collections.defaultdict(set)
        for r in mats:
            amats_by_how[r["how"]].add(r["amat"])
        all_amats = {r["amat"] for r in mats}
        w(f"- materials: {len(mats)}; AMATs: {len(all_amats)}; models that did not load: "
          f"{sum(1 for r in rows if 'error' in r)}")
        w("- how the profile was chosen (materials / AMATs): " +
          ", ".join(f"{h} {hows[h]} / {len(amats_by_how[h])}" for h in ["id", "trait", "defaultCutout", "default"]))
        tiers = collections.Counter(r["source"] for r in mats if r.get("source"))
        w("- tiers of the tabled materials: " + ", ".join(f"{t} {n}" for t, n in sorted(tiers.items())))
        nodec = sum(1 for r in mats if not r.get("decoded"))
        w(f"- materials with no derivable recipe (no game shader, psIndex -1 or not decoded): {nodec}")
        stale = [r for r in mats if r.get("profileJson") is not None and r["profileJson"] != r["profile"]]
        w(f"- materials.json profile vs the current table: {len(mats) - len(stale)} match, {len(stale)} differ")
        if stale:
            sc = collections.Counter((r["amat"], r["profileJson"], r["profile"]) for r in stale)
            w("\n| AMAT | materials.json profile | current table | materials |")
            w("|---|---|---|---|")
            for (am, pj, pn), n in sorted(sc.items()):
                w(f"| {am} | {pj} | {pn} | {n} |")
        # per field per tier
        tally = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
        tri = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
        amatk = collections.defaultdict(lambda: collections.defaultdict(lambda: collections.defaultdict(set)))
        for r in mats:
            if r["how"] not in ("id", "trait") or "fields" not in r:
                continue
            tier = r["source"]
            for f, (k, _, _) in field_kinds(r).items():
                tally[tier][f][k] += 1
                tri[tier][f][k] += r.get("triangles", 0)
                amatk[tier][f][k].add(r["amat"])
                if tier == "read":
                    gate_tally[f][k].add(r["amat"])
        for tier in ["read", "alias", "signature"]:
            n = sum(1 for r in mats if r.get("source") == tier)
            if n == 0:
                continue
            w(f"\n**{tier}** ({n} materials)\n")
            w("| field | agree (mat / AMAT) | superset | conflict (mat / AMAT) | not derivable | agreement by material | by triangles |")
            w("|---|---|---|---|---|---|---|")
            for f in fields_order:
                c, t, am = tally[tier][f], tri[tier][f], amatk[tier][f]
                settled = c["agree"] + c["derivedSuperset"] + c["conflict"]
                if settled == 0:
                    continue
                st = t["agree"] + t["derivedSuperset"] + t["conflict"]
                w(f"| {f} | {c['agree']} / {len(am['agree'])} | {c['derivedSuperset']} | {c['conflict']} / {len(am['conflict'])} | "
                  f"{c['notDerivable']} | {pct(c['agree'], settled)} | {pct(t['agree'], st)} |")
        # read-tier conflicts
        conf = collections.defaultdict(set)
        for r in mats:
            if r.get("source") != "read" or "fields" not in r:
                continue
            for f, (k, tv, dv) in field_kinds(r).items():
                if k == "conflict":
                    conf[(f, r["profile"], tv, dv)].add(r["amat"])
        if conf:
            w(f"\n**Read-tier conflicts ({name})**\n")
            w("| field | profile | table | derived | AMATs |")
            w("|---|---|---|---|---|")
            for (f, p, tv, dv), ids in sorted(conf.items()):
                w(f"| {f} | {p} | {tv} | {dv} | {', '.join(str(i) for i in sorted(ids))} |")
        # defaults
        defs = collections.defaultdict(list)
        for r in mats:
            if r["how"] in ("default", "defaultCutout"):
                defs[r["amat"]].append(r)
        w(f"\n**Default-profile AMATs ({name}): what they derive to** ({len(defs)} AMATs)\n")
        w("| AMAT | materials | how | derived (known fields that differ from the default row) | unhandled |")
        w("|---|---|---|---|---|")
        diff_counts = collections.Counter()
        for am in sorted(defs):
            rs = defs[am]
            r0 = next((r for r in rs if r.get("decoded")), rs[0])
            diffs = []
            for f, (k, tv, dv) in field_kinds(r0).items():
                if k == "conflict" and f != "supported":
                    diffs.append(f"{f}={dv}")
                    diff_counts[f] += len(rs)
            how = "/".join(sorted({r["how"] for r in rs}))
            unh = "; ".join(r0.get("unhandled", [])) if r0.get("decoded") else "no derivable recipe"
            w(f"| {am} | {len(rs)} | {how} | {', '.join(diffs) or '-'} | {unh or '-'} |")
        summary["maps"][name] = {"materials": len(mats), "amats": len(all_amats), "how": hows,
                                 "defaultAmats": len(defs), "defaultDerivedDiffers": diff_counts,
                                 "stale": len(stale)}

    # ---- 3. gate
    w("\n## 3. Gate\n")
    w("A field is gated in when\n"
      "- it has **zero Read-tier conflicts** (by AMAT) over the materials of every map audited (real tokens, real roles),\n"
      "- and zero Read-tier conflicts in the tabled audit,\n"
      f"- and at least **{MIN_READ_AMATS} distinct Read-tier AMATs** settle it (agree or superset) in the map audits; for "
      "a field that does not depend on texture roles (" + ", ".join(sorted(ROLE_FREE)) + ") the tabled audit's Read-tier "
      "AMATs count too.\n")
    w("| field | map read AMATs agree | superset | map read conflicts | tabled read settled | tabled read conflicts | gate |")
    w("|---|---|---|---|---|---|---|")
    gate = []
    for f in fields_order:
        g = gate_tally[f]
        agree, sup = len(g["agree"]), len(g["derivedSuperset"])
        con_any = len(g["conflict"])
        if agree + sup + con_any == 0 or f in ("supported", "name"):
            continue
        tcon = tabled_read_conflicts.get(f, 0)
        sample = len(g["agree"] | g["derivedSuperset"])
        if f in ROLE_FREE:
            sample = max(sample, tab_read_settled[f])
        passed = con_any == 0 and tcon == 0 and sample >= MIN_READ_AMATS
        if passed:
            gate.append(f)
        w(f"| {f} | {agree} | {sup} | {con_any} | {tab_read_settled[f]} | {tcon} | {'**yes**' if passed else 'no'} |")
    w("\n`supported` and `name` are scored apart and never gated (the table's unsupported rows are a choice, not a "
      "shader fact; a derived row keeps the name `default`).\n")
    w(f"\nGated fields: {', '.join(gate) if gate else 'none'}\n")
    summary["gate"] = gate
    with open(a.out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(md) + "\n")
    if a.json_out:
        with open(a.json_out, "w", encoding="utf-8") as f:
            json.dump(summary, f, indent=1, default=lambda o: dict(o) if isinstance(o, collections.Counter) else str(o))
    print(json.dumps({"gate": gate}))


if __name__ == "__main__":
    sys.exit(main())
