"""Find more content names from the proven ones: a word model, folders, and names in sets.

Usage: python -I tools/object_names/grow.py --packs <dir> --words <dir> --bin <dir> --run <dir> <step>...

  --packs  the folder `gw2dat_cli cntc-dump` wrote
  --words  texts.tsv and labels.tsv (read_words.cpp) and, when there, api-names.tsv
           (fetch_api_names.py), keyed.json (`gw2dat_cli text-lines`) and assets.txt (paths)
  --bin    name_grammar.exe, name_families.exe and obj_search.exe
  --run    the state; it starts from the two tables the program ships

Steps, in any order and as often as wanted: objects, folders, sets, sets-deep, check, tables.

objects  Each folder and type is asked for the names the model (grammar.cpp) finds likely there:
         it learns from the proven names near by, of the type, and of all. An object is also
         asked for names made of its own words: its display name and those of what it is tied to.
         P(name) * 2^30 is how much better "this is the name" explains the code than chance
         does. The share of a folder's objects such names reach is worked out for each folder
         from all its hits at once (a folder with one hit in 400 objects gets next to nothing),
         and a name is taken at 999 to 1 or better.
folders  The same for the children of every folder whose name is known. A doubtful folder name
         is also tried as the parent of its own folders: their hits count for it.
sets     Names that share all but the end: numbers, weapons, armour, races, colours... Three
         must lie in one folder and type, close together (families.cpp).
check    Every tenth of the model's names is taken out in turn and asked for again. A name the
         rest no longer supports is dropped.
tables   Write the program's two tables.

Every search also looks for decoys: each code with fixed bit patterns laid over it, codes
nobody uses. A decoy that would be taken is a wrong name of the kind that slips in, so the
decoys taken, for one pattern, are the wrong names to expect. Everything the run folder holds
is game data: keep it out of the repository.
"""
import argparse
import bisect
import collections
import importlib.util
import json
import math
import os
import pickle
import random
import re
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "..", "src", "format")
sys.path.insert(0, os.path.join(HERE, "..", "namespace_names"))
from read_packs import SLUG, Pack, pack_objects, read_types  # noqa: E402
import recover as folder_tool  # noqa: E402  (namespace_names/recover.py)

_spec = importlib.util.spec_from_file_location("object_recover", os.path.join(HERE, "recover.py"))
object_tool = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(object_tool)

mangle = folder_tool.mangle
SPACE = 2.0 ** 30
ABSENT = 0xFFFFFFFF
SKIP = {173, 306, 307}      # people's names; and the two navigation types, named already
TAKE = 0.999
DECOYS = 8
FLOOR = 1e-6                # a name less likely than this can never reach TAKE
B64 = {c: i for i, c in enumerate("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/")}
LETTERS = "".join(B64)
random.seed(5)
MASKS = [random.getrandbits(30) for _ in range(DECOYS)]


def bits(code):
    out = 0
    for c in code:
        out = out * 64 + B64[c]
    return out


def with_decoys(code, count=DECOYS):
    n = bits(code)
    return ["".join(LETTERS[(n ^ mask) >> s & 63] for s in (24, 18, 12, 6, 0)) for mask in [0] + MASKS[:count]]


def part_of(code, parts):
    """Which of @p parts equal shares a code falls in."""
    return (bits(code) * 2654435761 >> 9) % parts


def clean(text):
    """A game text without its marks (docs/research/asset-names.md)."""
    text = re.sub(r'\[pl:"[^"]*"\]|\[[^\]]*\]|%\w+%|<[^>]*>', "", text)
    return re.sub(r"\s+", " ", text).strip()


def spaced(name):
    return re.sub(r"(?<=[a-z0-9])(?=[A-Z])|_", " ", name)


def style_of(name):
    if " " in name:
        return " "
    return "_" if "_" in name else "" if re.search("[a-z][A-Z]", name) else None


# ---- the game's data

# an object: (type, folder row, code, text number); ties: object -> the objects it points at
Data = collections.namedtuple("Data", "codes parents objects ties strings")


def read_data(packs_dir):
    manifest = json.load(open(os.path.join(packs_dir, "cntc_manifest.json"), encoding="utf-8"))
    packs = []
    for entry in sorted(manifest["packs"], key=lambda p: p["fileId"]):
        with open(os.path.join(packs_dir, f"cntc_{entry['baseId']}.bin"), "rb") as fh:
            packs.append(Pack(fh.read()))
    root = next(i for i, p in enumerate(packs) if p.array(1)[0] > 0)
    types = read_types(packs[root])
    count, at = packs[root].array(1)
    codes = [packs[root].text(at + 16 * i) for i in range(count)]
    parents = [struct.unpack_from("<I", packs[root].d, at + 16 * i + 12)[0] for i in range(count)]
    source = open(os.path.join(SRC, "content_text_names.cpp"), encoding="utf-8").read()
    text_at = {int(a): int(b) for a, b in re.findall(r'^\s*\{(\d+), (\d+)(?:, true)?\},', source, re.M)}
    text_at[45] = 360       # maps: docs/research/gw2-map-names.md
    objects, places, strings = [], [], set()
    for pack in packs:
        first, place = len(objects), {}
        i_at, (size, c_at), (n_strings, s_at) = pack.array(3)[1], pack.array(10), pack.array(9)
        strings.update(s for s in (pack.text(s_at + 8 * i) for i in range(n_strings)) if s and not SLUG.match(s))
        for i, (kind, space, _, _, _, name) in enumerate(pack_objects(pack, types)):
            offset = struct.unpack_from("<I", pack.d, i_at + 16 * i + 4)[0]
            place[offset] = first + i
            text = 0
            if kind in text_at and offset + text_at[kind] + 4 <= size:
                text = struct.unpack_from("<I", pack.d, c_at + offset + text_at[kind])[0]
            prefix, _, code = name.partition(".")
            objects.append((kind, space, code if space < count and prefix == codes[space] else "", text))
        places.append(place)
    ties = [[] for _ in objects]
    for p, pack in enumerate(packs):
        starts, c_at = sorted(places[p]), pack.array(10)[1]
        n_far, f_at = pack.array(5)
        n_near, l_at = pack.array(4)
        far = dict(struct.unpack_from("<II", pack.d, f_at + 8 * i) for i in range(n_far))
        near = [(at, p) for at in struct.unpack_from(f"<{n_near}I", pack.d, l_at) if at not in far]
        for at, target in near + [(at, root + n) for at, n in far.items()]:
            if target >= len(packs):
                continue
            to = places[target].get(struct.unpack_from("<I", pack.d, c_at + at)[0])
            if to is not None:
                ties[places[p][starts[bisect.bisect_right(starts, at) - 1]]].append(to)
    return tuple(Data(codes, parents, objects, ties, strings))


def read_words(words_dir):
    """(text number -> text, API names, model labels, asset path parts)."""
    def lines(name):
        path = os.path.join(words_dir, name)
        if not os.path.exists(path):
            return []
        with open(path, encoding="utf-8", errors="replace") as fh:
            return [line.rstrip("\r\n") for line in fh]
    texts = {}
    for line in lines("texts.tsv"):
        number, _, text = line.partition("\t")
        texts[int(number)] = clean(text)
    if os.path.exists(os.path.join(words_dir, "keyed.json")):
        for row in json.load(open(os.path.join(words_dir, "keyed.json"), encoding="utf-8"))["lines"]:
            if row["text"]:
                texts.setdefault(row["textId"], clean(row["text"]))
    api = {line.split("\t")[2] for line in lines("api-names.tsv") if line.count("\t") >= 2}
    labels = set()
    for line in lines("labels.tsv"):
        cells = line.split("\t")
        if len(cells) == 3 and cells[1] == "mat":
            labels.update(spaced(p) for p in cells[2].split(":") if not re.search(r"AmatShader|^\w+Shader", p))
    assets = {spaced(part.rsplit(".", 1)[0]) for line in lines("assets.txt") for part in line.split("\\")}
    return texts, api, labels, assets


def shipped_objects(data):
    """The shipped object names: (folder row, type, code) -> (name, "table")."""
    rows = collections.defaultdict(list)
    for row, code in enumerate(data.codes):
        rows[code].append(row)
    here = collections.defaultdict(set)
    for kind, space, code, _ in data.objects:
        if code:
            here[space, code].add(kind)
    table = open(os.path.join(SRC, "content_object_table.cpp"), encoding="ascii").read()
    out, folder = {}, []
    for line in filter(None, table.split('R"cmobj(')[1].split(')cmobj"')[0].splitlines()):
        if line.startswith("@"):
            folder = rows[line[1:]]
            continue
        cells, names = line.split("\t"), [line]
        if len(cells) == 3:
            names = []
            for span in cells[2].split(","):
                a, _, b = span.partition("-")
                names += [cells[0] + str(n).zfill(int(cells[1])) for n in range(int(a), int(b or a) + 1)]
        for name in names:
            code = mangle(name)
            for row in folder:
                for kind in here.get((row, code), ()):
                    out[row, kind, code] = (name, "table")
    return out


# ---- the evidence

RATES = [0] + [10 ** (-5 + k / 4) for k in range(20)] + [0.97]


def fit_rates(size, proven, mass, weights):
    """The log likelihood of a group's hits and misses at each of RATES."""
    out = []
    for rate in RATES:
        miss = 1 - rate * mass
        fit = (size - proven - len(weights)) * math.log(miss)
        if proven:
            fit += proven * math.log(rate) if rate else -1e9
        out.append(fit + sum(math.log(miss + rate * w) for w in weights))
    return out


class Evidence:
    """How many of a group's objects the tried names reach, and how sure each hit is.

    A hit weighs P(name) * 2^30. An object is reached at some rate that its group shares; the
    rate is not known, so every hit is weighed over all of RATES, by how well each explains the
    whole group: its hits, its misses and its names proven before.
    """

    def __init__(self, groups):
        """groups: key -> (kind, objects, proven, probability of all names tried, hit weights)."""
        self.kind = {key: g[0] for key, g in groups.items()}
        self.mass = {key: min(g[3], 0.98) for key, g in groups.items()}
        self.fit = {key: fit_rates(g[1], g[2], self.mass[key], g[4]) for key, g in groups.items()}
        self.all, self.kinds = [1 / len(RATES)] * len(RATES), {}
        for _ in range(6):
            total, kinds = [0.02] * len(RATES), collections.defaultdict(lambda: [0.0] * len(RATES))
            for key, fit in self.fit.items():
                for i, share in enumerate(self.rates(key, fit)):
                    total[i] += share
                    kinds[self.kind[key]][i] += share
            self.all, self.kinds = [x / sum(total) for x in total], dict(kinds)

    def rates(self, key, fit):
        kind, prior = self.kinds.get(self.kind[key]), self.all
        if kind is not None:
            prior = [(a + 3 * b) / (sum(kind) + 3) for a, b in zip(kind, self.all)]
        top = max(fit)
        shares = [math.exp(max(a - top, -700)) * b for a, b in zip(fit, prior)]
        return [s / sum(shares) for s in shares]

    def sure(self, key, weight, counted):
        """The chance that a hit of @p weight is right; a decoy is not in the group's count yet."""
        mass, fit = self.mass[key], self.fit[key]
        if not counted:
            fit = [a + math.log(1 - r * mass + r * weight) - math.log(1 - r * mass) for a, r in zip(fit, RATES)]
        return sum(s * r * weight / (1 - r * mass + r * weight) for s, r in zip(self.rates(key, fit), RATES))


class Report:
    def __init__(self, what):
        self.what, self.taken, self.doubt, self.decoys = what, [], [], collections.Counter()

    def weigh(self, evidence, key, hits, real):
        """hits: code -> {name: weight}; real: the codes that are no decoys."""
        for code, names in hits.items():
            weight, name = sum(names.values()), max(names, key=names.get)
            sure = evidence.sure(key, weight, code in real) * names[name] / weight
            if code not in real:
                self.decoys.update(t for t in (0.5, 0.9, 0.99, TAKE) if sure >= t)
            elif sure >= TAKE:
                self.taken.append((key, code, name, sure))
            elif sure > 0.003:
                self.doubt.append((key, code, name, sure))

    def show(self, tried):
        print(json.dumps({"step": self.what, "names_tried": tried, "taken": len(self.taken),
                          "expected_wrong_by_the_model": round(sum(1 - x[3] for x in self.taken), 3),
                          "expected_wrong_by_decoys": self.decoys[TAKE] / DECOYS,
                          "in_doubt_over_half": sum(x[3] > 0.5 for x in self.doubt)}), flush=True)


# ---- the run


class Run:
    def __init__(self, args):
        self.dir, self.bin, self.threads = args.run, args.bin, args.threads
        os.makedirs(self.dir, exist_ok=True)
        data = self.load("data")
        if data is None:
            data = read_data(args.packs)
            self.store("data", data)
        self.data = Data(*data)
        self.texts, self.api, self.labels, self.assets = read_words(args.words)
        state = self.load("state")
        if state is None:
            rows = object_tool.folder_names(self.data.codes, self.data.parents,
                                            os.path.join(SRC, "content_namespace_table.cpp"))
            state = {"folders": rows, "names": shipped_objects(self.data), "near": []}
        self.folders, self.names, self.near = state["folders"], state["names"], state["near"]
        self.groups = collections.defaultdict(set)      # (folder row, type) -> codes
        for kind, space, code, _ in self.data.objects:
            if code and kind not in SKIP:
                self.groups[space, kind].add(code)
        self.numbers = {}                               # a context of the model -> its number
        self.corpus()

    def path(self, name):
        return os.path.join(self.dir, name)

    def load(self, name):
        if not os.path.exists(self.path(name + ".pkl")):
            return None
        with open(self.path(name + ".pkl"), "rb") as fh:
            return pickle.load(fh)

    def store(self, name, what):
        with open(self.path(name + ".pkl"), "wb") as fh:
            pickle.dump(what, fh, -1)

    def save(self):
        self.store("state", {"folders": self.folders, "names": self.names, "near": self.near})

    def write(self, name, lines):
        with open(self.path(name), "w", encoding="ascii", newline="\n") as fh:
            fh.writelines(line + "\n" for line in lines)
        return self.path(name)

    def call(self, exe, *args):
        done = subprocess.run([os.path.join(self.bin, exe), *args], capture_output=True, text=True, check=True,
                              creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
        return done.stdout.splitlines()

    def corpus(self):
        """General text: counts of the phrases between punctuation, short ones three times."""
        counts = collections.Counter()

        def add(text, n):
            for part in re.split(r'[.,:;!?()"/\n|]+', text):
                words = [w.strip("'-") for w in re.findall(r"[A-Za-z0-9][A-Za-z0-9'\-]*", part)]
                words = [w for w in words if w and len(w) < 25][:40]
                if not words:
                    continue
                times = n * (3 if len(words) < 6 else 1)
                capital = " ".join(w[:1].upper() + w[1:] for w in words)
                counts[capital] += times
                if len(words) < 8 and capital != " ".join(words):
                    counts[" ".join(words)] += times / 3
        for text in set(self.texts.values()) | self.data.strings | self.assets | self.labels:
            add(text, 1)
        for text in self.api:
            add(text, 0.5)
        for text in folder_tool.read_lines(os.path.join(HERE, "..", "namespace_names", "words", "devtools-yt2.txt")):
            add(text, 20)
        for name in self.folders.values():
            for part in name.split(".")[1:]:
                counts[part] += 2
        self.phrases = {text: n for text, n in counts.items() if text.isascii()}
        self.write("corpus.tsv", (f"{n:.2f}\t{text}" for text, n in self.phrases.items()))

    def number(self, *context):
        return self.numbers.setdefault(context, len(self.numbers) + 1)

    @staticmethod
    def own_parts(full):
        return full.split(".")[1:][::-1][:4]

    def with_own(self, name, full):
        """The name with the parts of its folder path as "$a" (the folder itself), "$b"..."""
        out = " " + name + " "
        for k, part in enumerate(self.own_parts(full)):
            out = out.replace(" " + part + " ", " $" + "abcd"[k] + " ")
        return out.strip()

    def job(self, number, contexts, floor, most, style, prefix, codes, full):
        return "\t".join((str(number), ",".join(map(str, contexts)), str(floor), str(most), style, prefix,
                          ",".join(d for c in codes for d in with_decoys(c)), ",".join(self.own_parts(full))))

    def grammar(self, name, train, jobs):
        """({job: {(code, name): P}}, {job: (names tried, their P in all)})."""
        hits, tried = collections.defaultdict(lambda: collections.defaultdict(float)), {}
        for line in self.call("name_grammar.exe", self.path("corpus.tsv"), self.write(name + "-train.tsv", train),
                              self.write(name + "-jobs.tsv", jobs), str(self.threads)):
            cells = line.split("\t")
            if cells[0] == "J":
                tried[int(cells[1])] = (int(cells[2]), float(cells[3]))
            else:
                hits[int(cells[1])][cells[2], cells[4]] += float(cells[3])
        return hits, tried

    # -- objects

    def object_contexts(self, folder, kind):
        out, row = [self.number("group", folder, kind), self.number("folder", folder)], self.data.parents[folder]
        for _ in range(3):
            if row == ABSENT or self.folders.get(row) in ("Gw2", "Gw2.Common", "Gw2.World", "Gw2.World.Tyria"):
                break
            out += [self.number("under", row, kind), self.number("under", row)]
            row = self.data.parents[row]
        return out + [self.number("type", kind), self.number("all")]

    def object_training(self, left_out=frozenset(), doubtful=()):
        """What name_grammar learns: the proven names but @p left_out, the folders' own words, and
        @p doubtful names ((folder, type), name) a little less."""
        known = [(k[0], k[1], v[0]) for k, v in self.names.items() if k[1] not in SKIP and k not in left_out]
        uses, lines = collections.Counter(n for _, _, n in known), []
        for folder, kind, name, sure in [(*k, 1) for k in known] + [(*g, n, 0.8) for g, n in doubtful]:
            contexts = self.object_contexts(folder, kind)
            near, wide = (",".join(map(str, c)) for c in (contexts[:2], contexts[2:]))
            weight = sure / math.sqrt(uses[name] or 1)
            for text in sorted({name, spaced(name)}):
                lines.append(f"{near}\t{sure}\t{text}")
                general = self.with_own(text, self.folders.get(folder, ""))
                if general != text:
                    lines.append(f"{wide}\t{weight * 0.6:.3f}\t{general}")
                    weight *= 0.4
                lines.append(f"{wide}\t{weight:.3f}\t{text}")
        for folder in {g[0] for g in self.groups}:
            parts = [p for p in self.folders.get(folder, "").split(".")[1:] if p not in ("Common", "World", "Tyria")]
            here = self.number("folder", folder)
            lines += [f"{here}\t0.5\t{' '.join(parts[i:])}" for i in range(len(parts))]
            lines += [f"{here}\t0.3\t{p}" for p in parts]
        return lines

    def object_words(self, targets):
        """(group, code) -> its display name and those, and the names, of the objects tied to it."""
        near = [[] for _ in self.data.objects]
        for i, tied in enumerate(self.data.ties):
            for j in set(tied):
                near[i].append(j)
                if len(near[j]) < 40:
                    near[j].append(i)
        shown = []
        for kind, _, _, number in self.data.objects:
            text = self.texts.get(number, "") if number else ""
            shown.append(text if text.isascii() and 1 < len(text) < 70 else "")
        out = collections.defaultdict(collections.Counter)
        for i, (kind, folder, code, _) in enumerate(self.data.objects):
            if not code or code not in targets.get((folder, kind), ()):
                continue
            words = out[(folder, kind), code]
            if shown[i]:
                words[shown[i]] += 1.5
            for j in near[i] if len(near[i]) <= 30 else ():
                k2, f2, c2, _ = self.data.objects[j]
                if (f2, k2, c2) in self.names and k2 not in SKIP:
                    words[self.names[f2, k2, c2][0]] += 2
                if shown[j]:
                    words[shown[j]] += 0.5
        return {k: w for k, w in out.items() if w}

    def whole_names(self, targets):
        """Texts, API names and the runs of words in them as whole names: group -> {(code, name): P}."""
        chance = collections.defaultdict(float)

        def add(names, share):
            names = {n for n in names if object_tool.ascii_name(n) and len(n) > 1}
            for n in names:
                chance[n] += share / len(names)
        add(self.texts.values(), 0.1)
        add(self.api, 0.1)
        for counts, share in zip(self.word_runs(4), (0.1, 0.1, 0.05, 0.03)):
            ranked = sorted(counts, key=lambda w: (-counts[w], w))
            for cut in (1000, 10000, 100000, len(ranked)):
                add(ranked[:cut], share / 4)
        where = collections.defaultdict(list)
        for group, codes in targets.items():
            for code in codes:
                for c in with_decoys(code):
                    where[c].append(group)
        found = collections.defaultdict(dict)
        for line in self.call("obj_search.exe", self.write("whole-codes.txt", where),
                              self.write("whole.txt", chance), "plain", str(self.threads)):
            code, name = line.split("\t")[:2]
            for group in where[code]:
                found[group][code, name] = chance[name]
        return found

    def word_runs(self, longest):
        runs = [collections.Counter() for _ in range(longest)]
        for text, n in self.phrases.items():
            words = text.split()
            for size in range(1, longest + 1):
                for i in range(len(words) - size + 1):
                    runs[size - 1][" ".join(words[i:i + size])] += n
        return runs

    def search_objects(self, what, targets, training, proven):
        """Weigh the names found for @p targets (group -> codes). The codes are searched in as
        many parts as @p training has lists of lines, each with its own."""
        styles = collections.defaultdict(collections.Counter)
        for (_, kind, _), (name, _) in self.names.items():
            styles[kind][style_of(name)] += 1
        words = self.object_words(targets)
        hits = collections.defaultdict(lambda: collections.defaultdict(float))
        mass, total = collections.Counter(), 0
        for part, lines in enumerate(training):
            jobs, meta = [], []
            for group, codes in targets.items():
                mine = sorted(c for c in codes if part_of(c, len(training)) == part)
                if not mine:
                    continue
                contexts, full = self.object_contexts(*group), self.folders.get(group[0], "")
                seen = styles[group[1]]
                for style in (" ", "", "_"):
                    if style == " " or seen[style] * 20 > seen[" "]:
                        jobs.append(self.job(len(jobs), contexts, FLOOR, 3_000_000, style, "", mine, full))
                        meta.append((group, style, False))
                for code in mine:
                    if (group, code) not in words:
                        continue
                    here = self.number("object", group, code)
                    for text, n in words[group, code].most_common(12):
                        plain = re.sub(r"[:,;!?()\"/]|'s\b|\b(the|The|a|of|of the)\b", " ", text)
                        for line in sorted({" ".join(re.findall(r"[\w'&\-]+", t)) for t in (text, plain)} - {""}):
                            lines.append(f"{here}\t{n}\t{line}")
                    jobs.append(self.job(len(jobs), [here] + contexts, FLOOR, 600_000, " ", "", [code], full))
                    meta.append((group, " ", True))
            found, tried = self.grammar(f"{what}{part}", lines, jobs)
            for i, (count, share) in tried.items():
                total += count
                if meta[i][1:] == (" ", False):
                    mass[meta[i][0]] = max(mass[meta[i][0]], share)
            for i, names in found.items():
                group, style, _ = meta[i]
                for (code, name), p in names.items():
                    if style == " " or style_of(name) is not None:
                        hits[group][code, name] += p * (1 if style == " " else 0.1)
        for group, names in self.whole_names(targets).items():
            for key, p in names.items():
                hits[group][key] += p
        by_code = {g: collections.defaultdict(dict) for g in targets}
        for group, names in hits.items():
            for (code, name), p in names.items():
                by_code[group][code][name] = p * SPACE
        evidence = Evidence({g: (g[1], len(self.groups[g]), proven[g], mass[g],
                                 [sum(by_code[g][c].values()) for c in codes if c in by_code[g]])
                             for g, codes in targets.items()})
        report = Report(what)
        for group, codes in targets.items():
            report.weigh(evidence, group, by_code[group], codes)
        report.show(total)
        return report

    def objects(self):
        targets = {g: {c for c in codes if (*g, c) not in self.names} for g, codes in self.groups.items()}
        targets = {g: codes for g, codes in targets.items() if codes}
        # The doubtful names of the last round teach too, but never the half they are in.
        training = [self.object_training(doubtful=[(g, n) for g, c, n in self.near if part_of(c, 2) != k
                                                   and (*g, c) not in self.names]) for k in (0, 1)]
        report = self.search_objects("objects", targets, training, collections.Counter((f, k) for f, k, _ in self.names))
        for group, code, name, _ in report.taken:
            self.names[(*group, code)] = (name, "model")
        self.near = [(g, c, n) for g, c, n, sure in report.doubt if sure > 0.9]
        self.save()

    def check(self):
        asked = {k for k, v in self.names.items() if v[1] == "model"}
        targets, proven = collections.defaultdict(set), collections.Counter((f, k) for f, k, _ in self.names)
        for folder, kind, code in asked:
            targets[folder, kind].add(code)
            proven[folder, kind] -= 1
        training = [self.object_training({k for k in asked if part_of(k[2], 10) == t}) for t in range(10)]
        report = self.search_objects("check", targets, training, proven)
        sure = {(*g, c): p for g, c, n, p in report.taken + report.doubt if self.names[(*g, c)][0] == n}
        for key in sorted(k for k in asked if sure.get(k, 0) < 0.99):
            print("dropped", key[1], self.folder_path(key[0]), "|", self.names.pop(key)[0], round(sure.get(key, 0), 4))
        self.save()

    # -- folders

    def folder_path(self, row):
        out = []
        while row != ABSENT and len(out) < 16:
            out.append(self.folders[row].rsplit(".", 1)[-1] if row in self.folders else "~" + self.data.codes[row])
            row = self.data.parents[row]
        return ".".join(reversed(out))

    def folder_contexts(self, full):
        parts = full.split(".")
        out = [self.number("children of", full), self.number("children of", *parts[-2:]),
               self.number("children of any", parts[-1])]
        out += [self.number("below", ".".join(parts[:k])) for k in range(len(parts) - 1, 1, -1)]
        return out + [self.number("folders"), self.number("object names")]

    def folder_step(self):
        codes, parents = self.data.codes, self.data.parents
        children = collections.defaultdict(list)
        for row, parent in enumerate(parents):
            if parent != ABSENT:
                children[parent].append(row)
        for parent, rows in children.items():       # not the rows whose code a sibling carries too
            seen = collections.Counter(codes[r] for r in rows)
            children[parent] = [r for r in rows if seen[codes[r]] == 1]

        lines, uses = [], collections.Counter(n.rsplit(".", 1)[-1] for n in self.folders.values())
        for full in self.folders.values():
            parent, _, name = full.rpartition(".")
            if not parent:
                continue
            contexts, weight = self.folder_contexts(parent)[:-1], 1 / math.sqrt(uses[name])
            wide = ",".join(map(str, contexts[1:]))
            for text in sorted({name, spaced(name)}):
                lines.append(f"{contexts[0]}\t1\t{text}")
                general = self.with_own(text, parent)
                if general != text:
                    weight /= 2
                    lines.append(f"{wide}\t{weight:.3f}\t{general}")
                lines.append(f"{wide}\t{weight:.3f}\t{text}")
        for name in sorted({v[0] for k, v in self.names.items() if k[1] not in SKIP}):
            lines.append(f"{self.number('object names')}\t0.3\t{name}")
        below = collections.defaultdict(collections.Counter)    # words of the objects under a row

        def lift(row, text, n):
            for _ in range(8):
                if row == ABSENT or row in self.folders:
                    break
                below[row][text] += n
                row, n = parents[row], n * 0.8
        for (row, kind, _), (name, _) in self.names.items():
            if kind not in SKIP:
                lift(row, name, 1)
        for _, row, _, number in self.data.objects:
            text = self.texts.get(number, "") if number and row < len(codes) else ""
            if text.isascii() and 1 < len(text) < 50:
                lift(row, text, 0.3)

        def ask(name, asked):
            """asked: (key, folder path, rows, own words or None) -> weights, masses, names tried."""
            jobs, meta = [], []
            for key, full, rows, words in asked:
                contexts = self.folder_contexts(full)
                if words:
                    here = self.number("words below", rows[0])
                    contexts, single = [here] + contexts, collections.Counter()
                    for text, n in words.most_common(60):
                        lines.append(f"{here}\t{min(n, 3):.2f}\t{text}")
                        for word in text.split():
                            single[word] += n
                    lines.extend(f"{here}\t{min(n, 5):.2f}\t{w}" for w, n in single.most_common(12))
                for style in (" ", "") if words else (" ", "", "_"):
                    jobs.append(self.job(len(jobs), contexts, FLOOR if style == " " else 3 * FLOOR, 3_000_000, style,
                                         full + ".", [codes[r] for r in rows], full))
                    meta.append((key, style, bool(words)))
            found, tried = self.grammar(name, lines, jobs)
            weights, mass = collections.defaultdict(lambda: collections.defaultdict(dict)), collections.Counter()
            for i, (_, share) in tried.items():
                if meta[i][1:] == (" ", False):
                    mass[meta[i][0]] = share
            for i, names in found.items():
                key, style, _ = meta[i]
                for (code, text), p in names.items():
                    if style == " " or re.search("[a-z0-9][A-Z]|_", text):
                        old = weights[key][code].get(text, 0)
                        weights[key][code][text] = old + p * SPACE * (1 if style == " " else 0.2)
            return weights, mass, sum(t[0] for t in tried.values())

        left = {p: [r for r in children.get(p, ()) if r not in self.folders] for p in self.folders}
        left = {p: rows for p, rows in left.items() if rows}
        asked = [(p, self.folders[p], rows, None) for p, rows in left.items()]
        asked += [(p, self.folders[p], [r], below[r]) for p, rows in left.items() for r in rows if r in below]
        weights, mass, tried = ask("folders", asked)
        evidence = Evidence({p: ("folder", len(children[p]), len(children[p]) - len(rows), mass[p],
                                 [sum(weights[p][codes[r]].values()) for r in rows if codes[r] in weights[p]])
                             for p, rows in left.items()})
        report = Report("folders")
        row_of = {p: {codes[r]: r for r in rows} for p, rows in left.items()}
        for p in left:
            report.weigh(evidence, p, weights[p], row_of[p])
        report.show(tried)
        for p, code, name, _ in report.taken:
            self.folders[row_of[p][code]] = self.folders[p] + "." + name
        doubt = [(row_of[p][code], self.folders[p] + "." + name, sure) for p, code, name, sure in report.doubt]
        doubt = [d for d in doubt if children.get(d[0])]
        if doubt:
            weights, mass, tried = ask("doubt", [(full, full, children[row], None) for row, full, _ in doubt])
            proved = 0
            for row, full, sure in doubt:
                own = {codes[r] for r in children[row]}
                hits = [sum(names.values()) for code, names in weights[full].items() if code in own]
                fit = fit_rates(len(own), 0, min(mass[full], 0.98), hits)
                top = max(fit)
                odds = math.log(sure / (1 - sure)) + top
                odds += math.log(sum(math.exp(max(a - top, -700)) * b for a, b in zip(fit, evidence.all)))
                if odds > math.log(TAKE / (1 - TAKE)) and row not in self.folders:
                    self.folders[row] = full
                    proved += 1
            print(json.dumps({"step": "folders by their own folders", "names_tried": tried, "taken": proved}))
        self.save()

    # -- sets

    def ends(self):
        """(sets of endings that number, all sets), each as (how many are tried first, endings)."""
        def numbers(before, width, first, count=400):
            return [before + str(n).zfill(width) for n in range(first, first + count)]

        def each(text):
            return [" " + w for w in text.split()]
        numbered = [numbers(s, w, 1) for s in (" ", "_", "") for w in (1, 2, 3)] + [numbers(" - ", 1, 1)]
        numbered.append([f" ({n})" for n in range(1, 300)])
        ends = numbered + [[""] + numbers(s, w, 2) for s in (" ", "_", "") for w in (1, 2)]
        ends += [numbers(" ", w, 0) for w in (1, 2)] + [[s + c for c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ"] for s in " _"]
        ends += [numbers(f" {word} ", 1, 1, 80) for word in ("Level", "Lvl", "Tier", "Phase", "Stage")]
        ends += [numbers(" T", 1, 1, 80), numbers(" Chapter ", 2, 1, 30)]
        ends += [each(t) for t in (
            "Asura Charr Human Norn Sylvari Tengu Skritt", "Small Medium Large Tiny Huge Giant", "Low Med High Medium",
            "Start End Loop Hit Cast Impact Projectile Miss Charge", "Light Medium Heavy Boss Elite",
            "North South East West Northeast Northwest Southeast Southwest Center", "Day Night Dawn Dusk",
            "Copper Iron Steel Mithril Orichalcum Darksteel", "Fine Masterwork Rare Exotic Ascended Legendary Basic")]
        ends.append([f" {r} {g}" for r in ("Human", "Norn", "Charr", "Asura", "Sylvari") for g in ("Male", "Female")])
        wide = [each(t) for t in (
            "Axe Dagger Sword Staff Mace Pistol Rifle Shield Focus Scepter Greatsword Hammer Torch Warhorn Longbow"
            " Shortbow Harpoon Spear Trident Speargun Bow Backpack",
            "Boots Coat Gloves Helm Leggings Shoulders Aquatic Headgear Pants Chest Head Legs Feet Hands",
            "Red Blue Green Yellow White Black Purple Orange Pink Brown Gray Grey",
            "Elementalist Engineer Guardian Mesmer Necromancer Ranger Revenant Thief Warrior",
            "Gold Silver Bronze Common Platinum", "Veteran Elite Champion Legendary Normal Boss")]
        wide.append([f" {a} {b}" for b in "Boots Coat Gloves Helm Leggings Shoulders Headgear Pants Hands Feet Legs"
                     " Chest Head".split() for a in ("Light", "Medium", "Heavy")])
        return [(4, e) for e in numbered], [(4, e) for e in ends] + [(min(6, len(e)), e) for e in wide]

    def sets(self, deep=False):
        numbered, sets = self.ends()
        words, starts = collections.Counter(self.word_runs(1)[0]), collections.defaultdict(set)
        for name in {v[0] for k, v in self.names.items() if k[1] not in SKIP}:
            parts = name.split()
            words.update({w: 50 for w in parts})
            for k in (1, 2, 3):
                if len(parts) > k:
                    starts[" ".join(parts[:k])].add(parts[k])
        words = sorted(words, key=lambda w: (-words[w], w))
        capital = [w for w in words if w[0].isupper()]
        starts = sorted(starts, key=lambda s: (-len(starts[s]), s))
        if deep:
            runs = [(numbered, [capital[:25000], capital[:25000]]), (sets, [capital[:9000], capital[:9000]]),
                    (sets, [starts[:40], capital[:4000], capital[:1500]])]
        else:
            phrases = [p for run in self.word_runs(4)[1:] for p in run]
            parts = sorted({p for full in self.folders.values() for p in full.split(".")})
            runs = [(sets, [words]), (sets, [phrases]), (sets, [parts]), (sets, [starts[:400], capital]),
                    (sets, [starts[:400], parts]), (sets, [starts[:40], phrases])]
        where = collections.defaultdict(list)       # code -> (group, decoy or not)
        for group, codes in self.groups.items():
            for code in codes:
                for i, c in enumerate(with_decoys(code, 1)):
                    where[c].append((group, i))
        codes_file = self.write("set-codes.txt", where)
        for k, (use, lists) in enumerate(runs):
            files = [self.write(f"set-words{i}.txt", words) for i, words in enumerate(lists)]
            table = self.write("sets.tsv", ("\t".join([str(probes), "3", *e]) for probes, e in use))
            taken = decoys = 0
            for line in self.call("name_families.exe", codes_file, table, " ", str(self.threads), *files):
                which, base, found = line.split("\t")
                by_group = collections.defaultdict(dict)
                for i in map(int, found.split(",")):
                    name = base + use[int(which)][1][i]
                    for group in where.get(mangle(name), ()):
                        by_group[group][i] = name
                for (group, decoy), members in by_group.items():
                    order = sorted(members)
                    # A member far from the others is as likely chance.
                    close = [i for n, i in enumerate(order) if (n and i - order[n - 1] <= 20)
                             or (n + 1 < len(order) and order[n + 1] - i <= 20)]
                    if len(close) < 3:
                        continue
                    if decoy:
                        decoys += len(close)
                        continue
                    for i in close:
                        key = (*group, mangle(members[i]))
                        taken += key not in self.names
                        if key not in self.names or self.names[key][1] == "model":
                            self.names[key] = (members[i], "set")
            print(json.dumps({"step": f"sets {k}{' deep' if deep else ''}", "bases": math.prod(map(len, lists)),
                              "sets": len(use), "taken": taken, "expected_wrong_by_decoys": decoys}), flush=True)
            self.save()

    # -- the program's tables

    def tables(self):
        accepted = {(folder, name) for (folder, _, _), (name, _) in self.names.items()}
        object_tool.write_table(os.path.join(SRC, "content_object_table.cpp"), sorted(accepted), self.data.codes)
        rows = sorted(set(self.folders.values()))
        with open(os.path.join(SRC, "content_namespace_table.cpp"), "w", encoding="ascii", newline="\n") as fh:
            fh.write(folder_tool.TABLE_HEAD + "\n".join(rows) + folder_tool.TABLE_TAIL)
        print(json.dumps({"step": "tables", "object_names": len(accepted), "folders": len(rows),
                          "by_type": dict(collections.Counter(k for _, k, _ in self.names).most_common()),
                          "by_rule": collections.Counter(v[1] for v in self.names.values())}))


def main(argv):
    parser = argparse.ArgumentParser()
    for name in ("--packs", "--words", "--bin", "--run"):
        parser.add_argument(name, required=True)
    parser.add_argument("--threads", type=int, default=6)
    parser.add_argument("steps", nargs="+", choices=("objects", "folders", "sets", "sets-deep", "check", "tables"))
    args = parser.parse_args(argv)
    run = Run(args)
    steps = {"objects": run.objects, "folders": run.folder_step, "sets": run.sets,
             "sets-deep": lambda: run.sets(True), "check": run.check, "tables": run.tables}
    for step in args.steps:
        steps[step]()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
