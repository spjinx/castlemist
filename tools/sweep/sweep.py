"""Runs gw2sweep over a Gw2.dat in many processes and adds the results up.

  python sweep.py --exe build/fast/bin/gw2sweep.exe --dat Gw2.dat --index gw2_index.db
                  --template gw2_packfile.json --work DIR [--mode read|glb|cut|npc|armor]
                  [--types MODL,ASND,texture:CTEX] [--per-type N] [--ids FILE] [--jobs 10]

read: every type of the index, N entries of each spread evenly (0 = all). glb, cut: N models.
npc: N NPCs. armor: N armor sets, race and gender in turn. Results land in
DIR/<mode>.tsv, one line per entry (gw2sweep.cpp says what a line holds); a second run
goes on where the first stopped. A worker that dies costs one id: it is written down
as CRASH and the rest of its list goes to a new worker.
"""
import argparse
import collections
import os
import queue
import sqlite3
import subprocess
import threading
import time


def spread(ids, n):
    """N ids at even steps, or all of them."""
    if not n or n >= len(ids):
        return ids
    return [ids[i * len(ids) // n] for i in range(n)]


def pick_read(index, types, per_type):
    db = sqlite3.connect("file:%s?mode=ro" % index.replace("\\", "/"), uri=True)
    groups = collections.defaultdict(list)
    for base, kind, container, magic in db.execute("select base_id, type, container, magic from entries order by base_id"):
        name = container if kind == "packfile" else "texture:" + magic if kind == "texture" else kind
        groups[name].append(base)
    wanted = [t for t in types.split(",") if t] if types else sorted(groups)
    out = []
    for name in wanted:
        for group in groups if name == "texture" else [name]:
            if name != "texture" or group.startswith("texture:"):
                out += spread(groups[group], per_type)
    return out


def listing(args, mode):
    path = os.path.join(args.work, mode + ".txt")
    if not os.path.exists(path):
        subprocess.run([args.exe, "--mode", mode, "--dat", args.dat, "--index", args.index, "--template", args.template,
                        "--out", path, "--cmap", os.path.join(args.work, "cmap.bin")], check=True)
    with open(path, encoding="utf-8", errors="replace") as f:
        return [line.rstrip("\n").split("\t") for line in f]


def pick(args):
    if args.ids:
        with open(args.ids) as f:
            return [int(x) for x in f.read().split()]
    if args.mode == "read":
        return pick_read(args.index, args.types, args.per_type)
    if args.mode in ("glb", "cut"):
        db = sqlite3.connect("file:%s?mode=ro" % args.index.replace("\\", "/"), uri=True)
        rows = db.execute("select distinct e.base_id from entries e join chunks c using(base_id) join file_ids f using(base_id) "
                          "where e.container='MODL' and c.fourcc='GEOM' order by 1")
        return spread([r[0] for r in rows], args.per_type)
    if args.mode == "npc":
        rows = listing(args, "list-npc")
        # Half with a model of their own, half dressed on a race's body.
        own = [int(r[0]) for r in rows if r[1] != "0"]
        dressed = [int(r[0]) for r in rows if r[1] == "0" and r[2] != "0"]
        n = args.per_type
        return spread(own, n and (n + 1) // 2) + spread(dressed, n and (n + 1) // 2)
    rows = [r for r in listing(args, "list-armor") if int(r[1]) >= 3]
    return [int(r[0]) * 100 + i % 5 * 10 + i // 5 % 2 for i, r in enumerate(spread(rows, args.per_type))]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("exe", "dat", "index", "template", "work"):
        ap.add_argument("--" + name, required=True)
    ap.add_argument("--mode", default="read", choices=["read", "glb", "cut", "npc", "armor"])
    ap.add_argument("--types", default="")
    ap.add_argument("--per-type", type=int, default=0)
    ap.add_argument("--ids")
    ap.add_argument("--out", help="results file; default DIR/<mode>.tsv")
    ap.add_argument("--jobs", type=int, default=10)
    ap.add_argument("--chunk", type=int, default=2000)
    ap.add_argument("--lods", action="store_true", help="models: only the levels-of-detail column, without pictures and clips")
    ap.add_argument("--limit", type=int, default=60, help="seconds per entry")
    ap.add_argument("--limit-mb", type=int, default=6000)
    args = ap.parse_args()
    os.makedirs(args.work, exist_ok=True)
    out = args.out or os.path.join(args.work, args.mode + ".tsv")
    done = set()
    if os.path.exists(out):
        with open(out, encoding="utf-8", errors="replace") as f:
            done = {int(line.split("\t", 1)[0]) for line in f if line[:1].isdigit()}
    ids = [i for i in dict.fromkeys(pick(args)) if i not in done]
    size = max(1, min(args.chunk, len(ids) // (args.jobs * 4) + 1))
    todo = queue.Queue()
    for i in range(0, len(ids), size):
        todo.put(ids[i:i + size])
    print("%d to do, %d done before, %d lists of %d" % (len(ids), len(done), todo.qsize(), size), flush=True)
    if args.mode in ("npc", "armor"):
        listing(args, "list-" + args.mode)  # builds the shared content map once, before the workers read it
    lock = threading.Lock()
    count = [0, 0]
    failed = []

    def work(slot):
        base = os.path.join(args.work, "w%s%d" % (args.mode, slot))
        while not failed:
            try:
                rest = todo.get_nowait()
            except queue.Empty:
                return
            while rest and not failed:
                with open(base + ".ids", "w") as f:
                    f.write("\n".join(map(str, rest)))
                if os.path.exists(base + ".out"):
                    os.remove(base + ".out")
                cmd = [args.exe, "--mode", args.mode, "--dat", args.dat, "--index", args.index, "--template", args.template,
                       "--ids", base + ".ids", "--out", base + ".out", "--cmap", os.path.join(args.work, "cmap.bin"),
                       "--limit", str(args.limit), "--limit-mb", str(args.limit_mb)]
                if args.lods:
                    cmd += ["--lods", "1"]
                if args.mode != "read":
                    cmd += ["--tmp", base + ".tmp"]
                code = subprocess.run(cmd, creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)).returncode
                lines = []
                if os.path.exists(base + ".out"):
                    with open(base + ".out", encoding="utf-8", errors="replace") as f:
                        lines = [line for line in f.read().split("\n") if line.count("\t") >= 5]
                if code == 2:
                    failed.append("the worker could not start")
                    return
                if code and len(lines) < len(rest) and not (lines and lines[-1].split("\t")[2] in ("CRASH", "HANG", "MEMORY")):
                    lines.append("%d\t?\tCRASH\t0\t0\texit code 0x%x, no word from the worker" % (rest[len(lines)], code & 0xFFFFFFFF))
                with lock:
                    with open(out, "a", encoding="utf-8") as f:
                        f.writelines(line + "\n" for line in lines)
                    count[0] += len(lines)
                    count[1] += sum(line.split("\t")[2] != "ok" for line in lines)
                rest = rest[len(lines):]

    start = time.time()
    threads = [threading.Thread(target=work, args=(i,)) for i in range(args.jobs)]
    for t in threads:
        t.start()
    while any(t.is_alive() for t in threads):
        time.sleep(2)
        if int(time.time() - start) % 60 < 2:
            print("%d s: %d of %d, %d with a finding" % (time.time() - start, count[0], len(ids), count[1]), flush=True)
    for slot in range(args.jobs):
        for end in (".ids", ".out"):
            path = os.path.join(args.work, "w%s%d%s" % (args.mode, slot, end))
            if os.path.exists(path):
                os.remove(path)
    if failed:
        raise SystemExit(failed[0])
    summary(out)
    print("%.0f s" % (time.time() - start))


def summary(out):
    kinds = collections.defaultdict(collections.Counter)
    first = {}
    with open(out, encoding="utf-8") as f:
        for line in f:
            c = line.rstrip("\n").split("\t")
            kinds[c[1]]["tried"] += 1
            for code in c[2].split(","):
                kinds[c[1]][code] += 1
                first.setdefault((c[1], code), []).append(c[0])
    for kind in sorted(kinds):
        n = kinds[kind]
        print("%-8s tried %d, ok %d" % (kind, n["tried"], n["ok"]))
        for code, k in n.most_common():
            if code not in ("tried", "ok"):
                print("    %-20s %6d  %s" % (code, k, " ".join(first[(kind, code)][:6])))


if __name__ == "__main__":
    main()
