"""Recover content OBJECT names and say how sure each one is.

Usage:
  python -I tools/object_names/recover.py --packs <dir> --search <obj_search.exe> --out <dir>
         [--api api-names.tsv] [--trusted words.txt]... [--words words.txt]...
         [--table src/format/content_object_table.cpp]

  --packs    the folder `gw2dat_cli cntc-dump` wrote
  --api      endpoint <TAB> id <TAB> name rows (fetch_api_names.py)
  --trusted  a short word list (the screenshot words)
  --words    a long word list, one label per line
  --table    also write the accepted names as the C++ table the program ships

An object's stored code is the hash of its bare name (no folder in front), 30 bits wide. The
pack strings and the proven folder names are always used as words. A match is accepted only
under one of these rules; everything else is written to guesses.tsv and is not shipped:

  id       the name is the public API name of the object's own data id (or uid)
  path     the name is a segment of the object's own proven folder path (or two joined)
  series   three or more numbered names of one base in one folder ("Cave 01", "Cave 02", ...)
  series+  a numbered name of a base proven by `series`, on an object of the same type, when
           that type has few enough objects (at most 0.02 chance matches for the base)
  cluster  two or more words of one list match in one folder small enough that the list is
           expected to hit it by chance at most 0.02 times
  frequent a pack string or proven folder word matches a code that ten or more folders carry

report.json gives, per rule, the names accepted and the expected number of chance matches
among them. Objects of the credits type (173) are left out: their names are people's names.
"""
import argparse
import bisect
import collections
import json
import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "namespace_names"))
from read_packs import Pack, SLUG, pack_objects, read_types  # noqa: E402
from recover import mangle, variants, read_lines  # noqa: E402

SPACE = 2.0 ** 30
CREDITS_TYPE = 173
CLUSTER_LIMIT = 0.02
FREQUENT_FOLDERS = 10
SERIES_LIMIT = 0.02
SERIES_GAP = 100    # a number further than this from every other member is as likely chance
ABSENT = 0xFFFFFFFF
TABLE_HEAD = """// Written by tools/object_names/recover.py and grow.py: do not edit by hand.
// Recovered content object names, grouped by folder (docs/research/gw2-content-objects.md).
// "@code" starts the folder whose namespace row carries that code. A plain line is one name.
// "base<TAB>width<TAB>ranges" is a numbered run: base, then each number padded to width.
// A name is only a claim: it names the object whose stored code is its hash.
#include "castlemist/format/content_objects.h"

namespace castlemist::cschema {

std::string_view known_object_table() {
    static constexpr char table[] = R"cmobj(
"""
TABLE_TAIL = """
)cmobj";
    return {table, sizeof table - 1};
}

} // namespace castlemist::cschema
"""
NUMBERED = re.compile(r"^(.*?[^0-9])([0-9]+)$")


def read_objects(packs_dir):
    """(folder codes, parents, objects, counts, pack strings). An object is (folder row, code, type, uid, data id).

    The names come from read_packs.pack_objects (the type table's name field and its slot).
    """
    manifest = json.load(open(os.path.join(packs_dir, "cntc_manifest.json"), encoding="utf-8"))
    packs = []
    for entry in sorted(manifest["packs"], key=lambda p: p["fileId"]):
        with open(os.path.join(packs_dir, f"cntc_{entry['baseId']}.bin"), "rb") as fh:
            data = fh.read()
        if data:
            packs.append(Pack(data))
    root = next(p for p in packs if p.array(1)[0] > 0)
    types = read_types(root)
    count, at = root.array(1)
    codes = [root.text(at + 16 * i) for i in range(count)]
    parents = [struct.unpack_from("<I", root.d, at + 16 * i + 12)[0] for i in range(count)]
    objects = []
    strings = set()
    stats = collections.Counter()
    for pack in packs:
        n_strings, s_at = pack.array(9)
        strings.update(pack.text(s_at + 8 * i) for i in range(n_strings))
        for kind, space, _, uid, did, text in pack_objects(pack, types):
            stats["objects"] += 1
            if kind >= len(types) or types[kind][3] == ABSENT:
                stats["type has no name field"] += 1
                continue
            if not text:
                stats["name is null"] += 1
                continue
            prefix, _, code = text.partition(".")
            if space >= len(codes) or prefix != codes[space] or len(code) != 5:
                stats["name is not <folder code>.<code>"] += 1
                continue
            stats["named"] += 1
            objects.append((space, code, kind, uid, did))
    return codes, parents, objects, dict(stats), strings


def folder_names(codes, parents, table_path):
    """Folder row -> proven full name, from the shipped namespace table, each checked by hash."""
    text = open(table_path, encoding="ascii").read().split('R"cmns(')[1].split(')cmns"')[0]
    by_parent = collections.defaultdict(list)
    for name in (line for line in text.splitlines() if line):
        if "." in name:
            by_parent[name.rsplit(".", 1)[0]].append(name)
    kids = collections.defaultdict(list)
    for row, parent in enumerate(parents):
        if parent != ABSENT:
            kids[parent].append(row)
    roots = [r for r, p in enumerate(parents) if p == ABSENT and codes[r] == mangle("Gw2")]
    out = {roots[0]: "Gw2"} if len(roots) == 1 else {}
    queue = list(out)
    while queue:
        row = queue.pop()
        want = {mangle(n): n for n in by_parent.get(out[row], ())}
        seen = collections.Counter(codes[k] for k in kids[row])
        for kid in kids[row]:
            if codes[kid] in want and seen[codes[kid]] == 1:
                out[kid] = want[codes[kid]]
                queue.append(kid)
    return out


def ascii_name(text):
    return 0 < len(text) <= 96 and all(" " <= c <= "~" for c in text) and text == text.strip()


def search(exe, codes_file, names, mode, out_dir, threads):
    bases = os.path.join(out_dir, "bases.txt")
    with open(bases, "w", encoding="ascii", newline="\n") as fh:
        fh.writelines(n + "\n" for n in sorted(names))
    run = subprocess.run([exe, codes_file, bases, mode, threads], capture_output=True, text=True, check=True)
    hits = [line.split("\t") for line in run.stdout.splitlines()]
    return hits, int(run.stderr.split()[-1])


def write_table(path, accepted, codes):
    """accepted: (folder row, name) pairs. Numbered names of one base become one run line."""
    by_folder = collections.defaultdict(set)
    for row, name in accepted:
        by_folder[codes[row]].add(name)
    lines = []
    for code in sorted(by_folder):
        lines.append("@" + code)
        runs = collections.defaultdict(list)
        plain = []
        for name in by_folder[code]:
            m = NUMBERED.match(name)
            if m and len(m.group(2)) <= 6:
                runs[m.group(1)].append(m.group(2))
            else:
                plain.append(name)
        for base in sorted(runs):
            by_width = collections.defaultdict(list)       # pad width -> numbers
            for digits in runs[base]:
                natural = len(str(int(digits)))
                by_width[len(digits) if len(digits) > natural else 0].append(int(digits))
            # "02".."09" and "10".."176" are one run of width 2: fold the unpadded numbers into
            # a padded width when every one of them is at least that wide.
            for width in sorted((w for w in by_width if w), reverse=True):
                if by_width[0] and all(len(str(n)) >= width for n in by_width[0]):
                    by_width[width] += by_width.pop(0)
                    break
            for width, numbers in sorted(by_width.items()):
                if len(numbers) < 3:
                    plain.extend(base + str(n).zfill(width) for n in numbers)
                    continue
                numbers.sort()
                spans, start = [], numbers[0]
                for a, b in zip(numbers, numbers[1:] + [None]):
                    if b != a + 1:
                        spans.append(str(start) if start == a else f"{start}-{a}")
                        start = b
                lines.append(f"{base}\t{max(width, 1)}\t{','.join(spans)}")
        lines.extend(sorted(plain))
    with open(path, "w", encoding="ascii", newline="\n") as fh:
        fh.write(TABLE_HEAD + "\n".join(lines) + TABLE_TAIL)


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--packs", required=True)
    ap.add_argument("--search", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--api")
    ap.add_argument("--trusted", action="append", default=[])
    ap.add_argument("--words", action="append", default=[])
    ap.add_argument("--table")
    ap.add_argument("--threads", default="6")
    here = os.path.dirname(os.path.abspath(__file__))
    ap.add_argument("--namespace-table",
                    default=os.path.join(here, "..", "..", "src", "format", "content_namespace_table.cpp"))
    args = ap.parse_args(argv)
    os.makedirs(args.out, exist_ok=True)

    codes, parents, all_objects, census, strings = read_objects(args.packs)
    folders = folder_names(codes, parents, args.namespace_table)
    objects = [o for o in all_objects if o[2] != CREDITS_TYPE]
    by_code = collections.defaultdict(list)
    for o in objects:
        by_code[o[1]].append(o)
    pairs = {(o[0], o[1]) for o in objects}
    folder_size = collections.Counter(row for row, _ in pairs)
    code_folders = collections.Counter(code for _, code in pairs)
    type_size = collections.Counter(o[2] for o in objects)
    codes_file = os.path.join(args.out, "codes.txt")
    with open(codes_file, "w", encoding="ascii", newline="\n") as fh:
        fh.writelines(c + "\n" for c in sorted(by_code))

    # Word lists, smallest first. A later list contains the earlier ones.
    segments = {s for name in folders.values() for s in name.split(".")}
    trusted = set(segments)
    for path in args.trusted:
        trusted.update(read_lines(path))
    strings = {s for s in strings if not SLUG.match(s)}
    for path in args.words:
        strings.update(read_lines(path))
    strings = {s.strip() for s in strings if not s.startswith("Audio/")}
    api_rows = []
    if args.api:
        for line in read_lines(args.api):
            endpoint, ident, name = line.split("\t")
            api_rows.append((endpoint, ident, name))
    api_names = {name for _, _, name in api_rows}
    levels = [("trusted", {w for w in trusted if ascii_name(w)})]
    levels.append(("strings", levels[-1][1] | {w for w in strings if ascii_name(w)}))
    levels.append(("api", levels[-1][1] | {w for w in api_names if ascii_name(w)}))
    spelled = set()
    for word in levels[1][1]:
        spelled |= variants(word)
    levels.append(("variants", levels[-1][1] | {w for w in spelled if ascii_name(w)}))
    level_of = {}
    for index, (_, words) in enumerate(levels):
        for word in words:
            level_of.setdefault(word, index)

    accepted = {}                                  # (folder row, code) -> (name, rule)
    expected = collections.Counter()
    trials = collections.Counter()

    def accept(row, code, name, rule):
        if mangle(name) != code:
            sys.exit("internal error: " + name + " does not hash to " + code)
        accepted.setdefault((row, code), (name, rule))

    # Rule "id": the API name of the object's own id.
    by_id = collections.defaultdict(list)
    for o in objects:
        for ident in {o[3], o[4]} - {None}:
            by_id[str(ident)].append(o)
    for endpoint, ident, name in api_rows:
        if not ascii_name(name):
            continue
        code = mangle(name)
        for o in by_id.get(ident, ()):
            trials["id"] += 1
            if o[1] == code:
                accept(o[0], code, name, "id")
    expected["id"] = trials["id"] / SPACE

    # Rule "path": a segment of the object's own folder path, or two neighbours joined.
    for row, full in folders.items():
        if not folder_size[row]:
            continue
        parts = full.split(".")
        candidates = set(parts)
        for a, b in zip(parts, parts[1:]):
            candidates.update((a + " " + b, b + " " + a, a + b, b + a))
        for part in parts:
            candidates.update((part + "s", part[:-1] if part.endswith("s") else part))
        for name in candidates:
            if not ascii_name(name):
                continue
            trials["path"] += folder_size[row]
            code = mangle(name)
            if (row, code) in pairs:
                accept(row, code, name, "path")
    expected["path"] = trials["path"] / SPACE

    # Plain words: every list, once.
    plain_hits, attempts = search(args.search, codes_file, levels[-1][1], "plain", args.out, args.threads)
    hits_in = collections.defaultdict(list)        # folder row -> (level, name, code)
    for code, name, _, _, _ in plain_hits:
        for o in by_code[code]:
            hits_in[o[0]].append((level_of[name], name, code))

    # Rule "cluster".
    for row, hits in hits_in.items():
        for index, (label, words) in enumerate(levels):
            chance = len(words) * folder_size[row] / SPACE
            if chance > CLUSTER_LIMIT:
                break
            mine = {(name, code) for level, name, code in hits if level <= index}
            if len({code for _, code in mine}) < 2:
                continue
            by = collections.Counter(code for _, code in mine)
            for name, code in mine:
                if by[code] == 1:                   # two spellings of one code: refused
                    accept(row, code, name, "cluster")
            expected["cluster"] += chance
            break
    # Two chance matches in a folder with no real one.
    for row, size in folder_size.items():
        usable = [len(words) * size / SPACE for _, words in levels if len(words) * size / SPACE <= CLUSTER_LIMIT]
        if usable:
            expected["cluster, both by chance"] += max(usable) ** 2 / 2

    # Rule "frequent": a code many folders carry.
    frequent = {code for code, n in code_folders.items() if n >= FREQUENT_FOLDERS}
    expected["frequent"] = len(levels[1][1]) * len(frequent) / SPACE
    spellings = collections.defaultdict(set)
    for code, name, _, _, _ in plain_hits:
        if code in frequent and level_of[name] <= 1:
            spellings[code].add(name)
    for code, names in spellings.items():
        if len(names) == 1:
            for o in by_code[code]:
                accept(o[0], code, next(iter(names)), "frequent")

    # Numbered names.
    numbered_hits, more = search(args.search, codes_file, levels[-1][1], "numbered", args.out, args.threads)
    attempts += more
    series = collections.defaultdict(set)          # (folder row, base, separator) -> (code, name, type)
    for code, name, base, fmt, _ in numbered_hits:
        for o in by_code[code]:
            series[(o[0], base, int(fmt) // 4)].add((code, name, o[2]))
    proven_bases = collections.defaultdict(set)    # (base, separator) -> types
    for (row, base, sep), members in series.items():
        if len({code for code, _, _ in members}) < 3:
            continue
        numbers = {code: int(re.search(r"(\d+)\)?$", name).group(1)) for code, name, _ in members}
        near = {code for code, n in numbers.items()
                if any(other != code and abs(m - n) <= SERIES_GAP for other, m in numbers.items())}
        if len(near) < 3:
            continue
        for code, name, kind in members:
            if code not in near:
                continue
            accept(row, code, name, "series")
            proven_bases[(base, sep)].add(kind)
    # Three chance matches of one base in one folder: bases * sum over folders of e^3 / 6.
    tries = 1110                                   # numbers tried for one base and separator
    expected["series"] = len(levels[-1][1]) * 4 * sum(
        (tries * size / SPACE) ** 3 / 6 for size in folder_size.values())
    # A proven base elsewhere, on the same type: only when that type is small enough that
    # the base's numbers are expected to hit it by chance at most SERIES_LIMIT times.
    for (base, sep), kinds in list(proven_bases.items()):
        chance = tries * sum(type_size[k] for k in kinds) / SPACE
        if chance > SERIES_LIMIT:
            del proven_bases[(base, sep)]
        else:
            expected["series+"] += chance
    for (row, base, sep), members in series.items():
        kinds = proven_bases.get((base, sep))
        if not kinds:
            continue
        for code, name, kind in members:
            if kind in kinds:
                accept(row, code, name, "series+")
    # The base without a number, beside its own proven series.
    for (row, base, sep) in [k for k, v in series.items() if len({c for c, _, _ in v}) >= 3]:
        trials["series base"] += folder_size[row]
        if (row, mangle(base)) in pairs:
            accept(row, mangle(base), base, "series")
    expected["series"] += trials["series base"] / SPACE

    # What is left: one-off matches, kept apart as guesses.
    guesses = []
    for row, hits in hits_in.items():
        for level, name, code in hits:
            if (row, code) not in accepted:
                guesses.append((row, code, name, levels[level][0]))
    by_rule = collections.Counter(rule for _, rule in accepted.values())
    object_rule = {}
    for o in objects:
        hit = accepted.get((o[0], o[1]))
        if hit:
            object_rule[o] = hit
    per_type = collections.Counter(o[2] for o in object_rule)
    named_type = collections.Counter(o[2] for o in all_objects)
    report = {
        "census": census,
        "named_objects": len(all_objects),
        "distinct_folder_code_pairs": len({(o[0], o[1]) for o in all_objects}),
        "distinct_codes": len({o[1] for o in all_objects}),
        "folders_with_named_objects": len({o[0] for o in all_objects}),
        "named_objects_in_a_proven_folder": sum(1 for o in all_objects if o[0] in folders),
        "credits_objects_left_out": len(all_objects) - len(objects),
        "word_lists": {label: len(words) for label, words in levels},
        "api_rows": len(api_rows),
        "hashes": attempts,
        "accepted_names": len(accepted),
        "objects_named": len(object_rule),
        "by_rule": dict(by_rule),
        "expected_chance_matches": {k: round(v, 4) for k, v in expected.items()},
        "expected_chance_matches_total": round(sum(expected.values()), 3),
        "guesses": len(guesses),
        "guesses_expected_by_chance": round(len(levels[-1][1]) * len(pairs) / SPACE, 1),
        "per_type": {str(k): [per_type[k], named_type[k]] for k in sorted(named_type)},
    }
    def path_of(row):
        out = []
        while row != ABSENT and len(out) < 16:
            out.append(folders[row].rsplit(".", 1)[-1] if row in folders else "~" + codes[row])
            row = parents[row]
        return ".".join(reversed(out))

    with open(os.path.join(args.out, "names.tsv"), "w", encoding="ascii", newline="\n") as fh:
        for (row, code), (name, rule) in sorted(accepted.items(), key=lambda kv: (path_of(kv[0][0]), kv[1][0])):
            kinds = sorted({o[2] for o in by_code[code] if o[0] == row})
            fh.write(f"{path_of(row)}\t{name}\t{rule}\t{','.join(map(str, kinds))}\n")
    with open(os.path.join(args.out, "guesses.tsv"), "w", encoding="ascii", newline="\n") as fh:
        fh.writelines(f"{path_of(r)}\t{n}\t{c}\t{lvl}\n" for r, c, n, lvl in sorted(guesses))
    with open(os.path.join(args.out, "report.json"), "w", encoding="utf-8", newline="\n") as fh:
        json.dump(report, fh, indent=1)
    if args.table:
        write_table(args.table, [(row, name) for (row, _), (name, _) in accepted.items()], codes)
    print(json.dumps({k: v for k, v in report.items() if k != "per_type"}))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
