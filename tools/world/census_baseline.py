#!/usr/bin/env python
"""Census baseline of a castlemist world export (exhaustive-importer WP02, 2026-11-19).

    python -I tools/world/census_baseline.py <exportDir> [--out <file.json>]

Counts what a full import has to cover, taken from the export alone (manifest.json,
models/*/materials.json, terrain/*_holes.png), so later work packages can prove they
still cover all of it:
  materials / AMATs / profile counts / exporter-'default' AMATs, map lights (by sign,
  zero, flicker curve, sentinel height), clip names x placements (doors, demolish,
  destroy, on/off), particle sidecars, sound models, blit instances, water surfaces,
  hole tiles. Also writes an export fingerprint (manifest size + mtime + version) so a
  later re-export shows up as a changed baseline, not as a regression.
Standard library only; read-only.
"""
import collections
import glob
import json
import os
import struct
import sys
import zlib

DOOR = {"open", "opencol", "close", "closed"}
DEMOLISH = {"demolish", "destroy", "destroyed", "rebuild", "repair", "damage", "hitdamage", "hit"}
ONOFF = {"on", "off", "on04", "on08", "off04", "off08"}


def png_hole_cells(path):
    """Count black (hole) pixels of an 8-bit grey/RGB(A) PNG holes map; None if unreadable."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError:
        return None
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    pos, idat, w = 8, b"", 0
    h = ctype = depth = 0
    while pos < len(data):
        ln, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
        elif typ == b"IDAT":
            idat += body
        pos += 12 + ln
    if depth != 8 or ctype not in (0, 2, 4, 6):
        return None
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * ch
    prev = bytearray(stride)
    holes = 0
    i = 0
    for _ in range(h):
        ft = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - ch] if x >= ch else 0
            b = prev[x]
            c = prev[x - ch] if x >= ch else 0
            if ft == 1:
                line[x] = (line[x] + a) & 255
            elif ft == 2:
                line[x] = (line[x] + b) & 255
            elif ft == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif ft == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        holes += sum(1 for x in range(0, stride, ch) if line[x] < 128)
        prev = line
    return holes


def census(root):
    man_path = os.path.join(root, "manifest.json")
    st = os.stat(man_path)
    with open(man_path, encoding="utf-8") as f:
        m = json.load(f)
    out = collections.OrderedDict()
    out["fingerprint"] = {"manifestBytes": st.st_size, "manifestMtime": int(st.st_mtime), "version": m.get("version"),
                          "mapFileId": (m.get("map") or {}).get("fileId")}

    # Materials.
    prof = collections.Counter()
    amats, def_amats = set(), collections.Counter()
    n_mat = n_default = 0
    particles = 0
    for p in sorted(glob.glob(os.path.join(root, "models", "*", "materials.json"))):
        with open(p, encoding="utf-8") as f:
            d = json.load(f)
        for e in d.get("materials", []):
            n_mat += 1
            prof[e.get("profile")] += 1
            amats.add(e.get("amat"))
            if e.get("profile") == "default":
                n_default += 1
                def_amats[e.get("amat")] += 1
        ps = d.get("particles")
        if ps:
            particles += 1
    out["materials"] = {"materials": n_mat, "amats": len(amats), "default": n_default, "defaultAmats": len(def_amats),
                        "profiles": dict(sorted(prof.items(), key=lambda kv: (-kv[1], str(kv[0])))),
                        "defaultAmatList": dict(sorted(def_amats.items(), key=lambda kv: (-kv[1], kv[0])))}
    out["particleModels"] = particles

    # Placements by clip.
    models = m.get("models", [])
    clips = collections.Counter()
    door = demolish = onoff = blit = colour = layered = 0
    for c in m.get("cells", []):
        for i in c.get("instances", []):
            clip = i.get("clip")
            mi = i.get("model")
            mc = set(x.lower() for x in (models[mi].get("clips") or [])) if isinstance(mi, int) and 0 <= mi < len(models) else set()
            clips[clip] += 1
            if mc & DOOR:
                door += 1
            if mc & DEMOLISH:
                demolish += 1
            if (clip or "").lower() in ONOFF:
                onoff += 1
            if i.get("blit"):
                blit += 1
            if i.get("color"):
                colour += 1
            if i.get("layers"):
                layered += 1
    out["placements"] = {"total": sum(clips.values()), "doorModels": door, "demolishModels": demolish, "onOffClip": onoff,
                         "blit": blit, "colour": colour, "withLayers": layered,
                         "clips": dict(clips.most_common(40))}
    out["soundModels"] = sum(1 for mo in models if mo.get("sounds"))

    # Map lights.
    ml = (m.get("mapLights") or {}).get("lights", [])
    pos = [l for l in ml if (l.get("intensity") or 0) > 0]
    out["mapLights"] = {"total": len(ml), "positive": len(pos),
                        "negative": sum(1 for l in ml if (l.get("intensity") or 0) < 0),
                        "zero": sum(1 for l in ml if (l.get("intensity") or 0) == 0),
                        "positiveWithCurve": sum(1 for l in pos if l.get("curve")),
                        "uniquePositive": len({(tuple(round(x, 2) for x in (l.get("unity") or [])), tuple(l.get("colorBytes") or []))
                                               for l in pos}),
                        "sentinelHeight": sum(1 for l in ml if any(abs(x) >= 999999 * 0.0254 * 0.99 or abs(x) >= 999998
                                                                    for x in (l.get("unity") or [])))}

    # Water and holes.
    w = m.get("water") or {}
    out["water"] = {"plane": w.get("plane"), "surfaces": len(w.get("surfaces") or [])}
    ut = m.get("unityTerrain") or {}
    holes = {}
    for t in ut.get("tiles", []):
        rel = t.get("holes")
        if rel:
            n = png_hole_cells(os.path.join(root, rel))
            if n:
                holes[t.get("id")] = n
    out["holes"] = {"tilesWithHoles": len(holes), "holeCells": sum(holes.values()), "byTile": holes}
    out["zones"] = len((m.get("environment") or {}).get("zones", []))
    out["layers"] = len(m.get("layers", []))
    out["warnings"] = len(m.get("warnings", []))
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    root = argv[1]
    res = census(root)
    text = json.dumps(res, indent=1, sort_keys=False)
    if "--out" in argv:
        o = argv[argv.index("--out") + 1]
        os.makedirs(os.path.dirname(os.path.abspath(o)), exist_ok=True)
        with open(o, "w", encoding="utf-8") as f:
            f.write(text + "\n")
    s = res
    print("CENSUS materials=%d amats=%d default=%d(%d) lights=%d(+%d) door=%d demolish=%d particles=%d sounds=%d blit=%d "
          "surfaces=%d holeTiles=%d holeCells=%d" % (
              s["materials"]["materials"], s["materials"]["amats"], s["materials"]["default"], s["materials"]["defaultAmats"],
              s["mapLights"]["total"], s["mapLights"]["positive"], s["placements"]["doorModels"], s["placements"]["demolishModels"],
              s["particleModels"], s["soundModels"], s["placements"]["blit"], s["water"]["surfaces"],
              s["holes"]["tilesWithHoles"], s["holes"]["holeCells"]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
