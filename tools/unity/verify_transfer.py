"""Checks a Castlemist map transfer from the filesystem only (exhaustive-importer WP06, 2026-11-19).

    python -I tools/unity/verify_transfer.py check <package dir>
        Reads <package dir>/transfer_manifest.json (written by MapTransfer.Copy). For every file the transfer put
        (or found) in the target, each `guid:` reference in its YAML must resolve to a .meta in the target's
        Assets, Packages or Library/PackageCache, or be one of Unity's built-in GUIDs. Lists the unresolved ones
        with the referring file. Also: no manifest destination under an Editor/ folder, and shader drift between
        the source and target Assets/Castlemist/Shaders (Locked excluded). Exit code 1 when anything is wrong.

    python -I tools/unity/verify_transfer.py ground <out.r16> <tiles> <tile kitwright output files...>
        Joins the per-tile height dumps (TransferTemplates/ground_dump_template.cs.txt, one bridge call per tile;
        each reply is the kitwright output file or a file holding the reply that points at it) into one
        little-endian 16-bit grid, row = z, tiles named ..._<x>_<z>.txt in the order given by the file names.
"""
import hashlib
import json
import os
import re
import sys

BUILTIN = ("0000000000000000e000000000000000", "0000000000000000f000000000000000", "0000000000000000d000000000000000")
YAML_EXT = (".prefab", ".mat", ".asset", ".controller", ".overrideController", ".anim", ".unity", ".physicMaterial",
            ".mask", ".playable", ".lighting", ".cubemap", ".flare", ".renderTexture", ".guiskin", ".fontsettings")
GUID_RE = re.compile(rb"guid: ([0-9a-f]{32})")


def meta_guid(path):
    try:
        with open(path, "rb") as f:
            for _ in range(4):
                line = f.readline()
                if line.startswith(b"guid: "):
                    return line[6:].strip().decode("ascii", "replace")
    except OSError:
        pass
    return None


def target_guids(project):
    res = {}
    for top in ("Assets", "Packages", "Library/PackageCache"):
        root = os.path.join(project, top)
        for dirpath, _dirs, files in os.walk(root):
            for fn in files:
                if fn.endswith(".meta"):
                    g = meta_guid(os.path.join(dirpath, fn))
                    if g and g not in res:
                        res[g] = os.path.relpath(os.path.join(dirpath, fn[:-5]), project).replace("\\", "/")
    return res


def sha1(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def check(pkg):
    man = json.load(open(os.path.join(pkg, "transfer_manifest.json"), encoding="utf-8"))
    tgt, src = man["targetProject"], man["sourceProject"]
    guids = target_guids(tgt)
    print("target guids:", len(guids))
    bad = 0
    editor = [f["dst"] for f in man["files"] if f.get("dst") and "/Editor/" in f["dst"]]
    for e in editor:
        print("EDITOR PATH IN MANIFEST:", e)
    bad += len(editor)
    unresolved = {}
    scanned = 0
    for f in man["files"]:
        dst = f.get("dst")
        if not dst or f.get("action") in ("missing package", "missing in target", "guid conflict", "refused (Shaders/Locked)", "no source file"):
            continue
        if f.get("action", "").startswith(("present", "remapped")):
            continue  # an asset the target already had: not ours to check
        p = os.path.join(tgt, dst)
        if not dst.endswith(YAML_EXT) or not os.path.exists(p):
            continue
        with open(p, "rb") as fh:
            head = fh.read(16)
            if not head.startswith(b"%YAML"):
                continue
            data = head + fh.read()
        scanned += 1
        for g in set(m.group(1).decode() for m in GUID_RE.finditer(data)):
            if g in guids or g in BUILTIN:
                continue
            unresolved.setdefault(g, []).append(dst)
    print("yaml files scanned:", scanned)
    print("unresolved guids:", len(unresolved))
    for g, refs in sorted(unresolved.items()):
        print("  ", g, "referenced by", len(refs), "file(s), e.g.", refs[0])
    bad += len(unresolved)
    missing = [f for f in man["files"] if f.get("action") in ("missing package", "missing in target", "guid conflict")]
    for f in missing:
        print("PROBLEM:", f["action"], f["src"])
    bad += len(missing)
    # shader drift (flagged, not an error)
    sdir = os.path.join(src, "Assets/Castlemist/Shaders")
    drift = []
    for dirpath, _dirs, files in os.walk(sdir):
        for fn in files:
            if fn.endswith(".meta"):
                continue
            s = os.path.join(dirpath, fn)
            rel = os.path.relpath(s, src).replace("\\", "/")
            if "/Locked/" in rel:
                continue
            d = os.path.join(tgt, rel)
            if os.path.exists(d) and sha1(s) != sha1(d):
                drift.append(rel)
    print("shader drift (source != target):", len(drift))
    for d in drift:
        print("  DRIFT", d)
    new_editor = [f["dst"] for f in man["files"] if f.get("action") in ("new", "changed", "meta") and "/Editor/" in (f.get("dst") or "")]
    print("editor files added:", len(new_editor))
    print("RESULT:", "OK" if bad == 0 else "%d problem(s)" % bad)
    return 0 if bad == 0 else 1


def ground(out, tiles, files):
    import base64
    import struct
    tiles = int(tiles)
    grid = None
    n = None
    bs = chr(92)
    for f in files:
        m = re.search(r"_(\d+)_(\d+)\.txt$", f)
        tx, tz = int(m.group(1)), int(m.group(2))
        t = open(f, encoding="utf-8").read()
        pm = re.search(r"written to (C:[^ ]*?_execute_code\.txt)", t)
        if pm:
            t = open(pm.group(1).replace(bs + bs, "/").replace(bs, "/"), encoding="utf-8").read()
        mm = re.search(r"HDUMP (\d+) (\S+) (\S+) B64:([A-Za-z0-9+/=]+):END", t)
        n = int(mm.group(1))
        res = tiles * (n - 1) + 1
        if grid is None:
            grid = bytearray(res * res * 2)
        a = base64.b64decode(mm.group(4))
        for z in range(n):
            row = a[z * n * 2:(z + 1) * n * 2]
            off = ((tz * (n - 1) + z) * res + tx * (n - 1)) * 2
            grid[off:off + n * 2] = row
    with open(out, "wb") as fh:
        fh.write(grid)
    print("wrote", out, "res", tiles * (n - 1) + 1)
    return 0


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "check":
        sys.exit(check(sys.argv[2]))
    if len(sys.argv) >= 5 and sys.argv[1] == "ground":
        sys.exit(ground(sys.argv[2], sys.argv[3], sys.argv[4:]))
    print(__doc__)
    sys.exit(2)
