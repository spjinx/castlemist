"""WP08 (exhaustive importer): the AMAT twin table, tools/unity/Castlemist/Editor/Data/amat_twins.json.

A "tabled" AMAT is one the importer or exporter handles by its id: an integer literal in the code (comments stripped) of
the Unity material builders or the exporter's profile table. Two AMATs are twins when GW2 draws them with the very same
pixel shader blob (psHash, the raw-blob FNV-1a 64 of the amat-census). An AMAT nobody tabled whose shader facts carry the
psHash of exactly one tabled AMAT is drawn as that AMAT (its own constants and textures still come from its own entry).

Hashes come from two places:
  * gw2dat_cli amat-hashes: each tabled id's default-token pixel shader;
  * the map exports' shader_facts.json + materials.json: the variant a map actually draws (real MODL tokens).
A psHash claimed by two or more tabled AMATs is ambiguous (the code may treat them differently) and is left out.

usage: python tools/world/amat_twins.py --cli <gw2dat_cli.exe> --dat <Gw2.dat> --template <tpl.json> \
           [--export <world export dir> ...] [--out <json>] [--work <dir>]
       python tools/world/amat_twins.py --check    (no dat: fails when the code names an id literal the table has not
                                                    seen, i.e. the table is stale and must be regenerated)
The exporter reads the table (profile_match ByTwin, after the id rows and the legacy-untagged trait); Unity follows the
export's shaderFacts.profileMatch {how: "twin"} (AmatTwins.Apply).
"""
import argparse, glob, json, os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
UNITY = os.path.join(ROOT, 'tools', 'unity', 'Castlemist', 'Editor')
SOURCES = (
    [os.path.join(UNITY, n) for n in ('CastlemistMaterials.cs', 'PoiyomiMaterials.cs', 'ParticleEffects.cs')]
    + sorted(glob.glob(os.path.join(UNITY, 'CastlemistCensus*.cs')))
    + [os.path.join(ROOT, 'src', 'exportgltf', 'shader_profiles.cpp')]
)


def strip_comments(s):
    s = re.sub(r'/\*.*?\*/', ' ', s, flags=re.S)
    s = re.sub(r'"(?:\\.|[^"\\])*"', '""', s)            # string literals ("0x10006565000" etc.)
    return re.sub(r'//[^\n]*', ' ', s)


def tabled_ids():
    ids = set()
    for p in SOURCES:
        code = strip_comments(open(p, encoding='utf-8').read())
        # AMAT ids are 4..8 digit decimals; floats (0.5, 1e-4), hex and member names are excluded by the boundaries
        for m in re.finditer(r'(?<![\w.])(\d{4,8})(?![\w.])', code):
            v = int(m.group(1))
            if v >= 10000:
                ids.add(v)
    return ids


def cli_hashes(a, ids, work):
    os.makedirs(work, exist_ok=True)
    idf, out = os.path.join(work, 'tabled_ids.txt'), os.path.join(work, 'tabled_hashes.jsonl')
    open(idf, 'w').write('\n'.join(map(str, sorted(ids))))
    subprocess.run([a.cli, 'amat-hashes', '--dat', a.dat, '--template', a.template, '--ids-file', idf, '--out', out],
                   check=True, stdout=subprocess.DEVNULL)
    rows = [json.loads(l) for l in open(out, encoding='utf-8') if l.strip()]
    return ({r['amat']: r['psHash'] for r in rows if 'psHash' in r},
            {r['amat']: r['profile'] for r in rows if 'psHash' in r and r.get('profile')})


def export_hashes(exp):
    """amat -> {psHash} from one world export's materials.json files and its shader facts table."""
    out = {}
    for mp in glob.glob(os.path.join(exp, 'models', '*', 'materials.json')):
        d = json.load(open(mp, encoding='utf-8'))
        rel = d.get('shaderFactsFile')
        if not rel:
            continue
        tp = os.path.normpath(os.path.join(os.path.dirname(mp), rel))
        table = TABLES.get(tp)
        if table is None:
            table = TABLES[tp] = json.load(open(tp, encoding='utf-8')).get('facts', {}) if os.path.exists(tp) else {}
        for m in d.get('materials', []):
            f = table.get(m.get('shaderFactsRef') or '')
            if m.get('amat') and f and f.get('psHash'):
                out.setdefault(int(m['amat']), set()).add(f['psHash'])
    return out


TABLES = {}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--cli')
    ap.add_argument('--dat')
    ap.add_argument('--template')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--export', action='append', default=[])
    ap.add_argument('--out', default=os.path.join(UNITY, 'Data', 'amat_twins.json'))
    ap.add_argument('--work', default=os.path.join(ROOT, 'build', 'amat_twins'))
    a = ap.parse_args()

    ids = tabled_ids()
    if a.check:
        doc = json.load(open(a.out, encoding='utf-8'))
        new = sorted(ids - set(doc.get('literals', [])))
        if new:
            print(f'amat_twins.json is stale: {len(new)} id literal(s) in the code it has not seen: {new[:20]}')
            sys.exit(1)
        print(f'amat_twins.json covers all {len(ids)} id literals')
        return
    if not (a.cli and a.dat and a.template):
        ap.error('--cli, --dat and --template are required to generate')
    hashes, profiles = cli_hashes(a, ids, a.work)
    by_amat = {k: {v} for k, v in hashes.items()}       # only ids that read as AMATs
    seen = {}
    for exp in a.export:
        for amat, hs in export_hashes(exp).items():
            seen.setdefault(amat, set()).update(hs)
    for amat, hs in seen.items():
        if amat in by_amat:
            by_amat[amat] |= hs
    owners = {}
    for amat, hs in by_amat.items():
        for h in hs:
            if int(h, 16) == 0:
                continue                                  # no pixel shader blob: never a twin
            owners.setdefault(h, set()).add(amat)
    twins = {h: {'amat': min(o), 'profile': profiles.get(min(o))} for h, o in owners.items() if len(o) == 1}
    ambiguous = {h: sorted(o) for h, o in owners.items() if len(o) > 1}
    # what the table would do to the exports it was given: untabled AMATs that gain a twin
    gained = {}
    for amat, hs in seen.items():
        if amat in by_amat:
            continue
        hits = sorted({twins[h]['amat'] for h in hs if h in twins})
        if len(hits) == 1:
            gained[amat] = hits[0]
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    doc = {
        'version': 1,
        'note': 'generated by tools/world/amat_twins.py; psHash -> the one tabled AMAT that GW2 draws with that pixel shader',
        'tabled': sorted(by_amat),
        'literals': sorted(ids),
        'twins': dict(sorted(twins.items())),
        'ambiguous': dict(sorted(ambiguous.items())),
    }
    with open(a.out, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(doc, f, indent=1)
        f.write('\n')
    print(f'literals {len(ids)}, tabled AMATs {len(by_amat)}, twin hashes {len(twins)}, ambiguous {len(ambiguous)}')
    print(f'export AMATs seen {len(seen)}, untabled that gain a twin {len(gained)}')
    for amat, t in sorted(gained.items()):
        print(f'  {amat} -> {t}')


if __name__ == '__main__':
    main()
