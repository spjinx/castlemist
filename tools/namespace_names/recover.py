"""Recover content namespace names from word lists, and say how sure each one is.

Usage:
  python -I tools/namespace_names/recover.py --data <dir> --search <ns_search.exe> --out <dir>
         [--known names.txt]... [--trusted words.txt]... [--plain words.txt]...
         [--words words.txt]... [--patterns] [--table src/format/content_namespace_table.cpp]

  --data     the folder read_packs.py wrote (namespaces.tsv)
  --known    full dotted names proven earlier, one per line; each is checked again by its hash
  --trusted  a short word list: a match is accepted as it is
  --plain    a list of a few thousand good names (the API's): a match of a line as written,
             or of one whole word of it, is accepted as it is; its other spellings are --words
  --words    a long word list: a match is accepted only with a second proof (below)
  --table    also write the accepted names as the C++ table the program ships
  --patterns also trust numbered names the game is seen to use (Ch01B, E1R4, Season 3...)

Every word is hashed under every named parent (search.cpp). A match is one 30-bit hash, so a
list of W words tried under a parent with K distinct child codes gives W * K / 2^30 chance
matches. A matched row is accepted when its parent is accepted and one of these holds:
  - it is in a --known list;
  - its word is trusted: from a --trusted list, a pattern, or a segment of a name accepted
    elsewhere;
  - its word is a --plain one;
  - one of its own children matched too (two independent hashes).
A row matched by two spellings, or sharing its code with a sibling, is refused.

Writes <out>/names.txt (accepted full names, sorted) and <out>/report.json: the counts and the
expected number of chance matches among the accepted names, per kind of proof, and
<out>/refused.txt (matched once, not accepted).
"""
import argparse
import base64
import collections
import hashlib
import json
import os
import re
import struct
import subprocess
import sys

SPACE = 2.0 ** 30
TABLE_HEAD = """// Written by tools/namespace_names/recover.py and tools/object_names/grow.py: do not edit by hand.
// Recovered content namespace names, one per line, sorted. Each is only a claim until
// verify_namespace_names() finds a row whose stored code is its hash under a verified parent
// (docs/research/gw2-content-namespaces.md).
#include "castlemist/format/content_names.h"

namespace castlemist::cschema {

std::string_view known_namespace_table() {
    static constexpr char table[] = R"cmns(
"""
TABLE_TAIL = """
)cmns";
    return {table, sizeof table - 1};
}

} // namespace castlemist::cschema
"""


def mangle(full):
    """The five-character name code (docs/research/gw2-content-namespaces.md), on its own here
    so every accepted name is checked a second time without search.cpp."""
    digest = hashlib.sha256(full.encode("utf-16-le")).digest()
    folded = 0xcbf29ce484222325
    for word in struct.unpack("<8I", digest):
        for _ in range(4):
            folded = ((folded ^ word) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
            word >>= 8
    return base64.b64encode(struct.pack("<Q", folded)).decode("ascii")[:5]


def segment_ok(word):
    return (0 < len(word) <= 64 and word[0] != " " and word[-1] != " "
            and all(" " <= c <= "~" and c != "." for c in word))


def read_lines(path):
    """The lines of a word list; a line that starts with # is a comment."""
    with open(path, encoding="utf-8", errors="replace") as fh:
        return [line.rstrip("\r\n") for line in fh if not line.startswith("#")]


def variants(text):
    """A label as candidate segments: itself, its tokens, CamelCase parts and short joins."""
    out = set()
    text = text.strip()
    if segment_ok(text):
        out.add(text)
    tokens = re.findall(r"[A-Za-z0-9_']+", text)
    for n in range(1, 5):                      # runs of whole words, as written
        for i in range(len(tokens) - n + 1):
            run = tokens[i:i + n]
            for joiner in (" ", "", "_"):
                out.add(joiner.join(run))
            out.add("".join(w[:1].upper() + w[1:] for w in run))
    for token in tokens:
        parts = [p for p in re.findall(r"[A-Z]+(?![a-z])|[A-Z]?[a-z]+|[0-9]+", token) if p]
        for n in range(1, 5):
            for i in range(len(parts) - n + 1):
                out.add("".join(parts[i:i + n]))
        for p in parts:
            out.add(p.lower())
            out.add(p[:1].upper() + p[1:])
    return {w for w in out if len(w) >= 2 and segment_ok(w) and re.search("[A-Za-z]", w)}


def plain_words(text):
    """A label as written and each whole word of it."""
    text = text.strip()
    out = {t for t in re.findall(r"[A-Za-z0-9_']+", text) if len(t) >= 2}
    if segment_ok(text):
        out.add(text)
    return {w for w in out if segment_ok(w) and re.search("[A-Za-z]", w)}


def patterns():
    """Numbered names of the kinds already proven: chapters, episodes, raid wings, seasons."""
    out = set()
    digits = range(1, 10)
    for n in range(0, 31):
        out.update(f"Ch{n:02d}{letter}" for letter in ("", "A", "B", "C", "D", "E", "F"))
        out.update((f"Chapter {n}", f"Chapter{n:02d}"))
    for n in range(1, 13):
        out.update((f"E{n}", f"Ep{n}", f"Episode {n}", f"Expac{n:02d}", f"Expac{n}", f"X{n:02d}",
                    f"Expansion{n:02d}", f"Expansion{n}", f"Expansion {n}", f"X{n:02d} Story"))
    for a in digits:
        out.update((f"C{a}", f"R{a}", f"W{a}", f"S{a}", f"T{a}", f"QR{a}", f"Season {a}", f"Wing {a}",
                    f"Wing{a}", f"Act {a}", f"Act{a}", f"Part {a}", f"Tier {a}", f"Tier{a}", f"Phase {a}",
                    f"Stage {a}", f"Living World Season {a}", f"LWS{a}", f"Level {a}"))
        for b in digits:
            out.update((f"E{a}R{b}", f"S{a}E{b}", f"S{a}e{b}", f"W{a}B{b}"))
    for n in range(0, 13):
        out.update((f"Ep{n}", f"Season{n}", f"X{n:02d} Launch Content"))
    for noun in ("Marker", "Point", "Node", "Station", "Boss", "Shrine", "Monster", "Closet", "Chair",
                 "Quest", "Portal", "Door", "Display", "Test", "Template", "Festival", "Script"):
        out.update((noun, noun + ("es" if noun.endswith("s") else "s")))
    return out


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    ap.add_argument("--search", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--known", action="append", default=[])
    ap.add_argument("--trusted", action="append", default=[])
    ap.add_argument("--plain", action="append", default=[])
    ap.add_argument("--words", action="append", default=[])
    ap.add_argument("--patterns", action="store_true")
    ap.add_argument("--table")
    ap.add_argument("--threads", default="4")
    ap.add_argument("--root", default="Gw2")
    args = ap.parse_args(argv)
    os.makedirs(args.out, exist_ok=True)

    code, parent, children = {}, {}, collections.defaultdict(list)
    for line in read_lines(os.path.join(args.data, "namespaces.tsv")):
        row, c, p = line.split("\t")
        code[int(row)], parent[int(row)] = c, int(p)
        if int(p) >= 0:
            children[int(p)].append(int(row))
    shared = set()                               # rows whose code a sibling also carries
    for kids in children.values():
        seen = collections.Counter(code[k] for k in kids)
        shared.update(k for k in kids if seen[code[k]] > 1)

    known = set()
    for path in args.known:
        known.update(n for n in read_lines(path) if n)
    trusted = set()
    for path in args.trusted:
        for line in read_lines(path):
            trusted |= variants(line)
    for name in known:
        trusted.update(s for s in name.split(".")[1:] if segment_ok(s))
    if args.patterns:
        trusted |= patterns()
    plain = set()
    for path in args.plain:
        for line in read_lines(path):
            plain |= plain_words(line)
    words = trusted | plain
    for path in args.words + args.plain:
        for line in read_lines(path):
            words |= variants(line)
    word_file = os.path.join(args.out, "words.txt")
    with open(word_file, "w", encoding="ascii", newline="\n") as fh:
        fh.writelines(w + "\n" for w in sorted(words))

    targets = os.path.join(args.out, "targets.tsv")
    with open(targets, "w", encoding="ascii", newline="\n") as fh:
        for row, p in parent.items():
            if p >= 0 and len(code[row]) == 5:
                fh.write(f"{p}\t{code[row]}\t{row}\n")

    # The whole match tree, a level at a time: every matched row is searched in turn.
    roots = [r for r, p in parent.items() if p < 0 and code[r] == mangle(args.root)]
    if len(roots) != 1:
        sys.exit("no single root row carries the code of " + args.root)
    matches = collections.defaultdict(set)       # row -> spellings that matched under its parent
    name = {roots[0]: args.root}
    frontier = list(roots)
    attempts = 0
    while frontier:
        parents_file = os.path.join(args.out, "parents.tsv")
        with open(parents_file, "w", encoding="ascii", newline="\n") as fh:
            fh.writelines(f"{r}\t{name[r]}\n" for r in frontier if children[r])
        run = subprocess.run([args.search, targets, parents_file, word_file, args.threads],
                             capture_output=True, text=True, check=True)
        attempts += int(run.stderr.split()[-1])
        found = collections.defaultdict(set)
        for line in run.stdout.splitlines():
            _, row, word = line.split("\t")
            found[int(row)].add(word)
        frontier = []
        for row, spellings in found.items():
            matches[row] = spellings
            if len(spellings) == 1 and row not in shared:
                name[row] = name[parent[row]] + "." + next(iter(spellings))
                frontier.append(row)
        print(f"searched; {len(name)} rows named so far, {attempts} hashes", file=sys.stderr)

    # Acceptance, repeated until the trusted words stop growing.
    refused = collections.Counter()
    first_proof = {}
    while True:
        accepted = set(roots)
        order = sorted((r for r in name if r not in accepted), key=lambda r: name[r].count("."))
        refused.clear()
        for row in order:
            if parent[row] not in accepted:
                continue
            word = name[row].rsplit(".", 1)[1]
            if name[row] in known:
                how = "known"
            elif any(k in name for k in children[row]):
                how = "child"
            elif word in trusted:
                how = "trusted word"
            elif word in plain:
                how = "plain word"
            else:
                refused["no second proof"] += 1
                continue
            first_proof.setdefault(row, how)
            accepted.add(row)
        grown = {name[r].rsplit(".", 1)[1] for r in accepted if r not in roots} - trusted
        if not grown:
            break
        trusted |= grown
    refused["two spellings"] = sum(1 for r, s in matches.items() if len(s) > 1)
    refused["code shared with a sibling"] = sum(1 for r in matches if r in shared)

    kids_codes = {p: len({code[k] for k in children[p]}) for p in accepted if children[p]}
    exposure = sum(kids_codes.values())
    e_trusted = len(trusted) * exposure / SPACE
    e_plain = len(plain - trusted) * exposure / SPACE
    grand = sum(len({code[g] for g in children[k]}) for p in kids_codes for k in children[p])
    e_child = (len(words) / SPACE) ** 2 * grand
    for r in accepted:
        if mangle(name[r]) != code[r] or (r not in roots and name[parent[r]] + "." + name[r].rsplit(".", 1)[1] != name[r]):
            sys.exit("internal error: " + name[r] + " does not hash to its row")
    names = sorted(name[r] for r in accepted)
    with open(os.path.join(args.out, "names.txt"), "w", encoding="ascii", newline="\n") as fh:
        fh.writelines(n + "\n" for n in names)
    if args.table:
        with open(args.table, "w", encoding="ascii", newline="\n") as fh:
            fh.write(TABLE_HEAD + "\n".join(names) + TABLE_TAIL)
    by_depth = collections.Counter(n.count(".") for n in names)
    by_proof = collections.Counter(first_proof[r] for r in accepted if r in first_proof)
    report = {
        "rows": len(code), "accepted": len(names), "known_given": len(known),
        "known_confirmed": by_proof["known"], "words": len(words), "trusted_words": len(trusted),
        "plain_words": len(plain), "child_codes_under_accepted_parents": exposure,
        "hashes": attempts, "by_depth": dict(sorted(by_depth.items())), "by_proof": dict(by_proof),
        "refused": dict(refused),
        "expected_chance_matches": {"trusted_words": e_trusted, "plain_words": e_plain,
                                    "child_proof": e_child,
                                    "single_matches_refused": len(words) * exposure / SPACE},
    }
    with open(os.path.join(args.out, "refused.txt"), "w", encoding="ascii", newline="\n") as fh:
        fh.writelines(n + "\n" for n in sorted(name[r] for r in name if r not in accepted))
    with open(os.path.join(args.out, "report.json"), "w", encoding="utf-8", newline="\n") as fh:
        json.dump(report, fh, indent=1)
    print(json.dumps(report))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
