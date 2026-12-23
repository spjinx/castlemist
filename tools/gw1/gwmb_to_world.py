#!/usr/bin/env python
"""GuildWarsMapBrowser (GWMB) GW1 map export -> castlemist world export folder.

    python tools/gw1/gwmb_to_world.py <gwmbFolder> <outDir> [options]

<gwmbFolder> holds map_<hash>.json, model_0x<HASH>_gwmb.json and <hash>.png files written by GWMB
("Export map", or headless: GuildWarsMapBrowser.exe --dat <Gw.dat> --out <dir> --export-map <hash>).
<outDir> becomes a castlemist world export (manifest.json, models/, textures/, terrain/, cells/,
sky/, probe.glb) that Unity's Castlemist > World importer reads like a GW2 map. Then run the .fbx
step (--fbx here, or blender -b --factory-startup -P tools/blender/castlemist_world.py -- --to-fbx
<outDir>) and validate with tools/world/validate_manifest.py <outDir>.

Frames: GWMB's GW1 frame is left-handed, x east, y up, z north (GWMB reads the file's (X, Y, Z)
as (X, -Z, Y)); castlemist map space is the file's own frame, x east, y north, z down, so
map = (x, z, -y) x unit. See README.md for the unit, the prop rotation and the material rules.
"""
import argparse
import glob
import json
import math
import os
import re
import shutil
import subprocess
import sys
import time

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gwmb_terrain as gt          # noqa: E402
import gwmb_models as gm           # noqa: E402
import gwmb_normals                # noqa: E402
from gwmb_glb import Glb           # noqa: E402

VERSION = "gw1-converter 1"
C_U = np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0]], float)     # map -> Unity (x, -z, y)
TO_BLENDER = [[1, 0, 0], [0, 1, 0], [0, 0, -1]]
SEGMENTS = 32            # GW1 terrain chunk: 32 x 32 cells (the file's own chunks)
TILE_CHUNKS = 4          # Unity Terrain tile: 4 x 4 chunks -> heightmapResolution 129
CELL_CHUNKS = 2          # castlemist cell: 2 x 2 chunks (settings.cellMaxChunks 4)


def log(msg):
    print("[%7.1fs] %s" % (time.time() - T0, msg), flush=True)


def setting(value, status, source):
    return {"value": value, "status": status, "source": source}


def quat_from_matrix(m):
    """Unit quaternion (x, y, z, w) of a proper rotation matrix (validator's _quat_matrix inverse)."""
    t = m[0, 0] + m[1, 1] + m[2, 2]
    if t > 0:
        s = math.sqrt(t + 1.0) * 2
        w, x, y, z = 0.25 * s, (m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s
    elif m[0, 0] > m[1, 1] and m[0, 0] > m[2, 2]:
        s = math.sqrt(1.0 + m[0, 0] - m[1, 1] - m[2, 2]) * 2
        w, x, y, z = (m[2, 1] - m[1, 2]) / s, 0.25 * s, (m[0, 1] + m[1, 0]) / s, (m[0, 2] + m[2, 0]) / s
    elif m[1, 1] > m[2, 2]:
        s = math.sqrt(1.0 + m[1, 1] - m[0, 0] - m[2, 2]) * 2
        w, x, y, z = (m[0, 2] - m[2, 0]) / s, (m[0, 1] + m[1, 0]) / s, 0.25 * s, (m[1, 2] + m[2, 1]) / s
    else:
        s = math.sqrt(1.0 + m[2, 2] - m[0, 0] - m[1, 1]) * 2
        w, x, y, z = (m[1, 0] - m[0, 1]) / s, (m[0, 2] + m[2, 0]) / s, (m[1, 2] + m[2, 1]) / s, 0.25 * s
    q = np.array([x, y, z, w])
    return q / np.linalg.norm(q)


def v3(d):
    return np.array([d["x"], d["y"], d["z"]], float)


def gw1v_to_map(v):
    return np.array([v[0], v[2], -v[1]], float)


def prop_rotation(p):
    """The prop's rotation in map space. GWMB's export carries the file's two vectors with its sign
    hacks: model_up = file up vector A, model_look = (-Bx, -By, Bz) for the file's forward vector B
    (both in GWMB's frame). Local +Y (north) goes to B, local +Z (down) to -A, local +X to B x -A:
    for every upright prop this is exactly the matrix GWMB draws (rows right, up, look); for tilted
    props GWMB's rows are not orthonormal, this is (README "Prop rotation")."""
    A = gw1v_to_map(v3(p["model_up"]))
    lk = v3(p["model_look"])
    B = gw1v_to_map(np.array([-lk[0], -lk[1], lk[2]]))
    na, nb = np.linalg.norm(A), np.linalg.norm(B)
    if na < 1e-6 or nb < 1e-6:
        return None
    A /= na
    B = B - A * (A @ B)
    nb = np.linalg.norm(B)
    if nb < 1e-6:
        return None
    B /= nb
    Z = -A
    X = np.cross(B, Z)
    return np.stack([X, B, Z], 1)


# ------------------------------------------------------------------ environment helpers
def rgb_to_hsl(r, g, b):
    mx, mn = max(r, g, b), min(r, g, b)
    l = (mx + mn) / 2
    if mx == mn:
        return 0.0, 0.0, l
    d = mx - mn
    s = d / (2 - mx - mn) if l > 0.5 else d / (mx + mn)
    if mx == r:
        h = (g - b) / d + (6 if g < b else 0)
    elif mx == g:
        h = (b - r) / d + 2
    else:
        h = (r - g) / d + 4
    return h / 6, s, l


def hsl_to_rgb(h, s, l):
    if s == 0:
        return l, l, l

    def hue(p, q, t):
        t %= 1.0
        if t < 1 / 6:
            return p + (q - p) * 6 * t
        if t < 1 / 2:
            return q
        if t < 2 / 3:
            return p + (q - p) * (2 / 3 - t) * 6
        return p
    q = l * (1 + s) if l < 0.5 else l + s - l * s
    p = 2 * l - q
    return hue(p, q, h + 1 / 3), hue(p, q, h), hue(p, q, h - 1 / 3)


def env_pick(env, key):
    """The environment record GWMB uses: selection's index when present, else 0."""
    lst = env.get(key) or []
    if not lst:
        return None
    sel = env.get("selection")
    idx = 0
    if isinstance(sel, dict):
        k = {"fog": "fog", "lighting": "lighting", "sky": "sky", "sky_textures": "sky_texture",
             "water": "water", "wind": "wind_settings_index"}.get(key, key)
        for cand in (k, k + "_settings_index", k + "_index"):
            if isinstance(sel.get(cand), int):
                idx = sel[cand]
                break
    return lst[idx] if 0 <= idx < len(lst) else lst[0]


# ------------------------------------------------------------------ main
def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src", help="GWMB export folder (map_<hash>.json, model_*.json, *.png)")
    ap.add_argument("out", help="castlemist world export folder to write (created; existing files replaced)")
    ap.add_argument("--unit", type=float, default=0.02 / 0.0254,
                    help="map units (GW2 inches, 0.0254 m) per GW1 unit; default 0.7874 = 0.02 m per GW1 unit "
                         "(README 'Unit'); 1 reads GW1 units as inches")
    ap.add_argument("--texels-per-chunk", type=int, default=1024,
                    help="terrain albedo texels per 32-cell chunk (3072 GW1 units); a tile is 4 x 4 chunks (default 1024 -> 4096)")
    ap.add_argument("--cell-texels-per-chunk", type=int, default=256, help="mesh-mode cell albedo texels per chunk")
    ap.add_argument("--terrain-gain", type=float, default=1.4, help="TerrainRevPixelShader's colour x 1.4")
    ap.add_argument("--terrain-shadow", type=float, default=0.5,
                    help="weight 0..1 of GW1's per-vertex terrain shadow byte multiplied into the albedo (default 0.5)")
    ap.add_argument("--alpha-cutoff", type=float, default=0.5)
    ap.add_argument("--fade-mid-fraction", type=float, default=0.15,
                    help="alpha materials with more than this fraction of semi-transparent texels are Fade, else Cutout")
    ap.add_argument("--force-cutout", action="store_true", help="every alpha material Cutout")
    ap.add_argument("--max-bake", type=int, default=1024, help="largest baked mod map (multi-UV GW1 layers)")
    ap.add_argument("--normal-maps", action="store_true", help="use new models' GW1 normal maps (convention UNPROVEN)")
    ap.add_argument("--no-additive", dest="additive", action="store_false",
                    help="draw GW1's flag-1/2 glow layers as alpha materials instead of additive")
    ap.add_argument("--additive-layers", choices=("reflection", "emission", "bake"), default="reflection",
                    help="GW1's flag-3/5 shine layers: packed specular/smoothness mask (default), an emission map, "
                         "or baked into the base colour as GWMB draws them")
    ap.add_argument("--gloss", type=float, default=0.8, help="scale of the shine weight in the packed mask")
    ap.add_argument("--no-animations", dest="animations", action="store_false",
                    help="leave GW1's animated props static (bind pose)")
    ap.add_argument("--generate-normals", type=float, default=2.0,
                    help="strength of the normal maps generated from colour for props and terrain tiles (0 = none)")
    ap.add_argument("--terrain-normal-size", type=int, default=2048, help="terrain tile normal map size (<= albedo)")
    ap.add_argument("--hold-roots", default="",
                    help="comma-separated model hashes (hex or decimal), or 'all': hold those models' root bones at "
                         "their bind pose (off by default: the roots carry real motion, e.g. the lighthouse beam)")
    ap.add_argument("--no-hold-body", dest="hold_body", action="store_false",
                    help="let the static body bones (origin, no keys) inherit their GWMB parent's motion, as GWMB draws them")
    ap.add_argument("--walls", dest="no_walls", action="store_false",
                    help="add pathing boundary walls (off by default since 2026-11-10: GW1 pathing has edges round every "
                         "prop and obstacle, so the walls made the map an invisible maze)")
    ap.add_argument("--wall-height", type=float, default=1200.0, help="boundary wall height above the ground, GW1 units")
    ap.add_argument("--wall-grid", type=float, default=24.0, help="pathing raster resolution, GW1 units")
    ap.add_argument("--no-prop-colliders", action="store_true", help="no opaque-prop render meshes as colliders")
    ap.add_argument("--lod-distances", type=float, nargs=2, default=[3500.0, 7500.0],
                    help="LOD switch distances in GW1 units (GW1's are not in the export; default GW2's 3500 / 7500)")
    ap.add_argument("--models", default=None, help="comma-separated model hashes (hex or decimal) to convert only these")
    ap.add_argument("--fbx", action="store_true", help="run Blender castlemist_world.py --to-fbx on the result")
    ap.add_argument("--blender", default=None, help="blender.exe for --fbx (default: newest under Program Files)")
    a = ap.parse_args(argv[1:])
    a.hold_roots = ["all"] if a.hold_roots.strip() == "all" else [
        int(x, 16) if x.lower().startswith("0x") else int(x) for x in a.hold_roots.split(",") if x.strip()]
    convert(a)
    return 0


def convert(a):
    global T0
    T0 = time.time()
    src, out = a.src, a.out
    k = a.unit
    maps = sorted(glob.glob(os.path.join(src, "map_*.json")))
    if not maps:
        raise SystemExit("no map_<hash>.json in " + src)
    os.makedirs(out, exist_ok=True)
    for sub in ("models", "textures", "terrain", "cells", "sky"):
        shutil.rmtree(os.path.join(out, sub), ignore_errors=True)
    for sub in ("models", "textures/gen", "terrain", "cells", "sky/day/baked"):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
    warnings = []
    log("loading " + maps[0])
    with open(maps[0], encoding="utf-8") as f:
        mj = json.load(f)
    file_hash = int(mj["filehash"])

    # ---------------------------------------------------------------- terrain grid
    grid = gt.TerrainGrid(mj, warnings)
    log("terrain grid %d x %d (%s export), real rows %d..%d cols %d..%d"
        % (grid.rows, grid.cols, grid.format, grid.r0, grid.r1, grid.c0, grid.c1))
    layers = grid.quad_layers()
    if grid.format == "v8":
        diff = gt.check_against_v8(grid, layers, mj, limit=20000)
        log("terrain layers vs the export's atlas UVs: max diff %.3g" % diff)
    mips = gt.load_tiles(mj["terrain"]["textures"], src, warnings)
    dx = grid.dx
    chunk = SEGMENTS * dx                                 # GW1 units
    ncx = int(math.ceil((grid.c1 - grid.c0) / SEGMENTS))
    ncy = int(math.ceil((grid.r1 - grid.r0) / SEGMENTS))
    X0 = grid.min_x + grid.c0 * dx                        # west edge, GW1 x
    YT = grid.min_z + grid.r1 * grid.dz                   # north edge, GW1 z (= map y)
    XR = grid.min_x + grid.c1 * dx
    YB = grid.min_z + grid.r0 * grid.dz
    hk = grid.H * k                                       # Unity-up heights, map units

    def height_at(x, y):
        """Terrain height (GW1 y) at GW1 (x, z), bilinear on the grid."""
        gx = np.clip((np.asarray(x) - grid.min_x) / dx, grid.c0, grid.c1 - 1e-6)
        gz = np.clip((np.asarray(y) - grid.min_z) / grid.dz, grid.r0, grid.r1 - 1e-6)
        i = np.floor(gx).astype(int)
        j = np.floor(gz).astype(int)
        s, t = gx - i, gz - j
        H = grid.H
        return (H[j, i] * (1 - s) * (1 - t) + H[j, i + 1] * s * (1 - t) + H[j + 1, i] * (1 - s) * t
                + H[j + 1, i + 1] * s * t)

    # ---------------------------------------------------------------- Unity Terrain tiles
    ntx = int(math.ceil(ncx / TILE_CHUNKS))
    nty = int(math.ceil(ncy / TILE_CHUNKS))
    n = SEGMENTS * TILE_CHUNKS + 1
    hmin, hmax = float(hk[grid.r0:grid.r1 + 1, grid.c0:grid.c1 + 1].min()), float(hk[grid.r0:grid.r1 + 1, grid.c0:grid.c1 + 1].max())
    if hmax - hmin < 1:
        hmax = hmin + 1
    res = a.texels_per_chunk * TILE_CHUNKS
    shadow = a.terrain_shadow if (grid.SB is not None and a.terrain_shadow > 0) else None
    if grid.SB is None and a.terrain_shadow > 0:
        warnings.append("terrain: no shadow_map_byte grid in the export: the GW1 terrain shadow is not baked in")
    tiles, checks = [], []
    tile_images = {}
    for ty in range(nty):
        for tx in range(ntx):
            cx0, cy0 = tx * TILE_CHUNKS, ty * TILE_CHUNKS
            cx1, cy1 = min(ncx, cx0 + TILE_CHUNKS) - 1, min(ncy, cy0 + TILE_CHUNKS) - 1
            tid = "t%d_%d" % (cx0, cy0)
            cols = np.clip(grid.c0 + cx0 * SEGMENTS + np.arange(n), 0, grid.cols - 1)
            rows_n = grid.r1 - (cy0 * SEGMENTS + np.arange(n))          # north-index j -> grid row
            rows = np.clip(rows_n, 0, grid.rows - 1)
            Hn = hk[np.ix_(rows, cols)]                                   # [j north, i]
            h16 = np.clip(np.rint((Hn - hmin) / (hmax - hmin) * 65535), 0, 65535).astype("<u2")
            h16 = h16[::-1]                                               # row 0 south
            h16.tofile(os.path.join(out, "terrain", tid + ".r16"))
            # holes: cell (i, j) north-index is surface when inside the real grid
            ci = grid.c0 + cx0 * SEGMENTS + np.arange(n - 1)
            rj = grid.r1 - (cy0 * SEGMENTS + np.arange(n - 1)) - 1
            surf = (rj[:, None] >= grid.r0) & (ci[None, :] < grid.c1)
            holes_rel = None
            if not surf.all():
                holes_rel = "terrain/%s_holes.png" % tid
                Image.fromarray(np.where(surf, 255, 0).astype(np.uint8), "L").convert("RGB").save(os.path.join(out, holes_rel))
            xw = X0 + cx0 * chunk
            yn = YT - cy0 * chunk
            log("baking terrain tile %s (%d x %d)" % (tid, res, res))
            alb = gt.bake_albedo(grid, layers, mips, xw, yn, TILE_CHUNKS * chunk, res, gain=a.terrain_gain, shadow=shadow)
            tile_images[(cx0, cy0)] = alb
            normal_rel = None
            if a.generate_normals > 0:
                # Fine grain only (small blur), RGBA as castlemist's terrain tiles: rgb the normal (Y+ north),
                # a the wet mask (0: GW1 ground is never wet); the albedo's alpha (the specular mask) 0: matte.
                ns = min(a.terrain_normal_size, res)
                small = np.asarray(Image.fromarray(alb).resize((ns, ns), Image.LANCZOS), np.float32) / 255.0
                nm = gwmb_normals.normal_map(small, a.generate_normals, max(2.0, ns / 512.0), wrap=False)
                nrgba = np.concatenate([(nm * 255 + 0.5).astype(np.uint8), np.zeros((ns, ns, 1), np.uint8)], -1)
                normal_rel = "terrain/%s_normal.png" % tid
                Image.fromarray(nrgba, "RGBA").save(os.path.join(out, normal_rel))
                Image.fromarray(np.concatenate([alb, np.zeros(alb.shape[:2] + (1,), np.uint8)], -1), "RGBA").save(
                    os.path.join(out, "terrain", tid + "_albedo.png"))
            else:
                Image.fromarray(alb, "RGB").save(os.path.join(out, "terrain", tid + "_albedo.png"))
            tiles.append({
                "id": tid, "chunks": [cx0, cy0, cx1, cy1],
                "position": [xw * k, hmin, (yn - TILE_CHUNKS * chunk) * k],
                "size": [TILE_CHUNKS * chunk * k, hmax - hmin, TILE_CHUNKS * chunk * k],
                "heights": "terrain/%s.r16" % tid, "holes": holes_rel,
                "albedo": "terrain/%s_albedo.png" % tid, "albedoSize": [res, res], "normal": normal_rel,
                "details": [], "trees": None,
            })
            # check points: grid vertices of the real area (exact heightmap samples)
            for (i, j) in ((8, 8), (n // 2, n // 2), (n - 9, 16), (24, n - 25)):
                r_, c_ = grid.r1 - (cy0 * SEGMENTS + j), grid.c0 + cx0 * SEGMENTS + i
                if grid.r0 <= r_ <= grid.r1 and grid.c0 <= c_ <= grid.c1 and len(checks) < 64:
                    checks.append({"unity": [(xw + i * dx) * k, (yn - j * grid.dz) * k], "height": float(hk[r_, c_])})
    unity_terrain = {
        "tileChunks": TILE_CHUNKS, "heightmapResolution": n, "detailResolution": 256, "detailCellUnits": 48,
        "heightRange": {"min": hmin, "max": hmax}, "fadeQualityScale": 1.0, "tiles": tiles,
        "detailPrototypes": [], "treePrototypes": [], "check": checks,
    }

    # ---------------------------------------------------------------- models
    want = None
    if a.models:
        want = set(int(x, 16) if x.lower().startswith("0x") else int(x) for x in a.models.split(","))
    model_files = {}
    for p in glob.glob(os.path.join(src, "model_0x*_gwmb.json")):
        mm = re.match(r"model_0x([0-9A-Fa-f]+)_gwmb\.json$", os.path.basename(p))
        if mm:
            model_files[int(mm.group(1), 16)] = p
    placed = []
    for p in mj.get("models") or []:
        if p["model_hash"] not in placed:
            placed.append(p["model_hash"])
    pool = gm.TexturePool(src, out, warnings)
    models, results, index_of, card_models = [], {}, {}, {}
    for h in placed:
        if want is not None and h not in want:
            continue
        idx = len(models)
        index_of[h] = idx
        entry = {"index": idx, "fileId": h, "folder": None, "glb": None, "fbx": None, "materials": None,
                 "triangles": 0, "textureBytes": 0, "clips": [], "darkDecalMaterials": [], "uvScroll": [],
                 "status": "failed"}
        p = model_files.get(h)
        card = emitter_texture(p)
        if card is not None and card in card_models:
            # one shared card model per sprite texture, so the placements instance
            index_of[h] = card_models[card]
            continue
        if card is not None:
            card_models[card] = idx
        if p is None:
            entry["error"] = "model_0x%X_gwmb.json not in the export" % h
            warnings.append("model 0x%X (%d): not in the export, its placements are skipped" % (h, h))
            models.append(entry)
            continue
        r = gm.convert_model(p, h, out, pool, k, a)
        results[h] = r
        entry["status"] = r.status
        if r.error:
            entry["error"] = r.error
        if r.status == "ok":
            entry["clips"] = list(r.clips)
            if r.anim_note:
                warnings.append("model 0x%X (%d): animated, clip '%s' looped on every placement: %s" % (h, h, r.clips[0], r.anim_note))
            entry.update({"folder": "models/%d" % h, "glb": "models/%d/%d.glb" % (h, h),
                          "materials": "models/%d/materials.json" % h, "triangles": r.triangles,
                          "textureBytes": r.texture_bytes})
            if r.levels > 1:
                tris = [r.lod_tris[0], min(r.lod_tris[1], r.lod_tris[0]), min(r.lod_tris[2], r.lod_tris[1], r.lod_tris[0])]
                entry["lods"] = {"levels": 3, "distances": [d * k for d in a.lod_distances],
                                 "distanceSource": ["default", "default"], "lodOverride": None, "triangles": tris}
        for w in r.warnings:
            warnings.append("model 0x%X: %s" % (h, w))
        for e in r.materials:
            for w in e["warnings"]:
                warnings.append("model 0x%X %s: %s" % (h, e["name"], w))
        models.append(entry)
        if len(models) % 25 == 0:
            log("models %d / %d" % (len(models), len(placed)))
    log("models done: %d (%d ok)" % (len(models), sum(1 for m in models if m["status"] == "ok")))

    # ---------------------------------------------------------------- cells + instances
    ncx_c = int(math.ceil(ncx / CELL_CHUNKS))
    ncy_c = int(math.ceil(ncy / CELL_CHUNKS))
    cells = {}
    for cyc in range(ncy_c):
        for cxc in range(ncx_c):
            cx0, cy0 = cxc * CELL_CHUNKS, cyc * CELL_CHUNKS
            cx1, cy1 = min(ncx, cx0 + CELL_CHUNKS) - 1, min(ncy, cy0 + CELL_CHUNKS) - 1
            w_, h_ = cx1 - cx0 + 1, cy1 - cy0 + 1
            rect = [(X0 + cx0 * chunk) * k, (YT - (cy1 + 1) * chunk) * k, (X0 + (cx1 + 1) * chunk) * k, (YT - cy0 * chunk) * k]
            origin = [(rect[0] + rect[2]) / 2, (rect[1] + rect[3]) / 2, 0.0]
            cid = "c%d_%d_%dx%d" % (cx0, cy0, w_, h_)
            cells[(cxc, cyc)] = {"id": cid, "chunks": [cx0, cy0, cx1, cy1], "rect": rect, "origin": origin,
                                 "glb": "cells/%s.glb" % cid, "fbx": None, "albedo": None, "albedoSize": None,
                                 "water": None, "colliderParts": 0, "colliderTriangles": 0, "propColliders": [],
                                 "budget": {"triangles": 0, "textureMB": 0.0, "split": False, "overBudget": False},
                                 "instances": [], "_col": []}
    skipped = written = 0
    bad_rot = 0
    for pi, p in enumerate(mj.get("models") or []):
        h = p["model_hash"]
        if want is not None and h not in want:
            continue
        mi = index_of.get(h)
        if mi is None or models[mi]["status"] != "ok":
            skipped += 1
            continue
        R = prop_rotation(p)
        if R is None:
            bad_rot += 1
            R = np.eye(3)
        s = float(p["scale"])
        t = gw1v_to_map(v3(p["world_pos"])) * k
        cxc = int(np.clip((t[0] / k - X0) // (chunk * CELL_CHUNKS), 0, ncx_c - 1))
        cyc = int(np.clip((YT - t[1] / k) // (chunk * CELL_CHUNKS), 0, ncy_c - 1))
        cell = cells[(cxc, cyc)]
        M = np.eye(4)
        M[:3, :3] = R * s
        M[:3, 3] = t
        o = np.array(cell["origin"])
        ut = C_U @ (t - o)
        q = quat_from_matrix(C_U @ R @ C_U.T)
        clips = models[mi].get("clips") or []
        cell["instances"].append({
            "prop": pi, "model": mi, "group": "propArray", "clip": clips[0] if clips else None,
            "m": [float(x) for x in M.T.reshape(-1)],
            "unity": {"t": [float(x) for x in ut], "r": [float(x) for x in q], "s": s},
        })
        cell["budget"]["triangles"] += models[mi]["triangles"]
        r = results.get(h)
        if r is not None and r.collider is not None and not a.no_prop_colliders:
            cell["_col"].append((r.collider, M))
        written += 1
    if bad_rot:
        warnings.append("%d placements have a degenerate rotation in the export: placed unrotated" % bad_rot)
    log("instances: %d written, %d skipped" % (written, skipped))

    # ---------------------------------------------------------------- environment, water
    env = mj.get("environment") if isinstance(mj.get("environment"), dict) else None
    water_rec = env_pick(env, "water") if env else None
    water_h = float(water_rec.get("surface_base_height", 0.0)) if water_rec else None
    water_png = None
    if water_rec:
        tex = water_rec.get("color_texture") or {}
        p = os.path.join(src, tex.get("png") or "%s.png" % tex.get("file_hash"))
        try:
            wim = Image.open(p).convert("RGB").resize((256, 256))
            alpha = Image.new("L", wim.size, int(255 * 0.6))
            wim.putalpha(alpha)
            water_png = "cells/water.png"
            wim.save(os.path.join(out, water_png))
        except OSError:
            warnings.append("water: colour texture %s missing: the water uses a flat colour" % p)
    if water_rec and water_png is None:
        rgba = water_rec.get("pattern_rgba") or [40, 60, 80, 150]
        Image.new("RGBA", (16, 16), tuple(int(x) for x in rgba[:3]) + (153,)).save(os.path.join(out, "cells/water.png"))
        water_png = "cells/water.png"

    # ---------------------------------------------------------------- walls from pathing
    walls = None
    if not a.no_walls:
        walls = pathing_walls(mj.get("pathing"), height_at, a.wall_grid, a.wall_height, warnings)
        if walls is not None:
            log("pathing walls: %d quads" % (walls.shape[0]))

    # ---------------------------------------------------------------- cell glbs
    cell_res = a.cell_texels_per_chunk * CELL_CHUNKS
    for (cxc, cyc), c in cells.items():
        write_cell(c, out, grid, hk, k, X0, YT, chunk, tile_images, a, water_h, water_png, walls, cell_res)
    cell_list = [cells[key] for key in sorted(cells, key=lambda q: (q[1], q[0]))]
    for c in cell_list:
        c.pop("_col", None)

    # ---------------------------------------------------------------- sky, light, probe, spawn
    sky = write_sky(env, src, out, warnings)
    light, environment = light_and_env(env, k, warnings)
    probe_z = -(hmax + 1000 * k)
    write_probe(out)
    frame_probe = {"glb": "probe.glb", "fbx": None, "map": [0.0, 0.0, probe_z], "unity": [0.0, -probe_z, 0.0],
                   "expect": {"unity": {"east": [1.0, 0.0, 0.0], "north": [0.0, 0.0, 1.0], "up": [0.0, 1.0, 0.0]},
                              "blender": {"east": [1.0, 0.0, 0.0], "north": [0.0, 1.0, 0.0], "up": [0.0, 0.0, 1.0]},
                              "lengths": [3, 2, 1]}}
    sx, sy = (X0 + XR) / 2, (YT + YB) / 2
    pts = spawn_point(mj.get("pathing"))
    if pts is not None:
        sx, sy = pts
    sh = float(height_at(sx, sy)) + 100.0
    spawn_map = [sx * k, sy * k, -sh * k]

    warnings.extend([
        "gw1: converted by tools/gw1/gwmb_to_world.py from GWMB map export %d (%s format)" % (file_hash, grid.format),
        "gw1: no foliage, terrain details or trees (GW1 has none outside its props); no sounds",
        "gw1: no havok collision in GW1 data: cell colliders are %s" % (
            "the pathing map's boundary walls and the opaque props' lowest-LOD render meshes" if not a.no_prop_colliders
            else "the pathing map's boundary walls"),
        "gw1: LOD distances are not in the export: %s GW1 units (GW2's defaults)" % a.lod_distances,
        "gw1: terrain albedo is GWMB's TerrainRevPixelShader blend x %.2f%s, %d texels per 32-cell chunk"
        % (a.terrain_gain, (" x the per-vertex shadow byte at weight %.2f" % shadow) if shadow else "", a.texels_per_chunk),
        "gw1: sky is an approximation (GW1 background texture wrapped round the horizon, fog colour below)" if sky else
        "gw1: no sky textures in the export: no skybox",
    ])

    counts = {"props": written + skipped, "propsWritten": written, "propsSkipped": skipped,
              "models": len(models), "modelsFailed": sum(1 for m in models if m["status"] == "failed"),
              "modelsEmpty": sum(1 for m in models if m["status"] == "empty"), "collisionInstances": 0,
              "cells": len(cell_list), "chunks": ncx * ncy, "chunksUnbaked": 0, "animated": sum(1 for c in cell_list for i in c["instances"] if i["clip"]),
              "animatedResolved": sum(1 for c in cell_list for i in c["instances"] if i["clip"]), "clipsFailedDecode": 0}
    tex_files = [f for f in os.listdir(os.path.join(out, "textures")) if os.path.isfile(os.path.join(out, "textures", f))]
    manifest = {
        "format": "castlemist-world", "version": 1, "castlemist": VERSION,
        "map": {"fileId": file_hash, "bounds": [X0 * k, YB * k, XR * k, YT * k]},
        "frame": {"space": "gw2-map", "handedness": "left", "east": "+X", "north": "+Y", "up": "-Z",
                  "toUnity": C_U.astype(int).tolist(), "toBlender": TO_BLENDER,
                  "gltfRoot": [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, -1.0, 0.0, 0.0, -1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0],
                  "units": {"perMetre": 1.0 / 0.0254, "status": "UNPROVEN",  # the GW1 unit; the GW2 inch is measured
                            "source": "tools/gw1/README.md 'Unit': map units are GW2 inches; one GW1 unit = %g of them (%.4f m)" % (k, k * 0.0254),
                            "unityScale": {"value": 0.0254, "status": "measured",
                                           "source": "one map unit is one inch; GW1 units x %g are map units" % k}}},
        "settings": settings_block(a, k),
        "terrain": {"present": True, "chunksX": ncx, "chunksY": ncy, "chunkSize": [chunk * k, chunk * k],
                    "segments": SEGMENTS, "region": [0, 0, ncx - 1, ncy - 1]},
        "models": models,
        "cells": cell_list,
        "water": ({"plane": True, "z": -water_h * k, "preset": None,
                   "shallow": [c / 255.0 for c in (water_rec.get("pattern_rgba") or [0, 0, 0, 0])],
                   "deep": [c / 255.0 for c in (water_rec.get("absorption_rgba") or [0, 0, 0, 0])],
                   "depthAttenuation": 0.0,
                   "note": "GW1 water: one plane at surface_base_height %g; shallow = pattern_rgba, deep = absorption_rgba "
                           "(their meaning UNPROVEN); cells get a Water quad where the terrain dips below it" % water_h}
                  if water_rec else None),
        "sky": sky,
        "textures": {"count": len(tex_files), "dir": "textures"},
        "environment": environment,
        "light": light,
        "spawn": {"map": spawn_map, "unity": [spawn_map[0], -spawn_map[2], spawn_map[1]]},
        "frameProbe": frame_probe,
        "counts": counts,
        "unityTerrain": unity_terrain,
        "warnings": warnings,
    }
    with open(os.path.join(out, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=1)
    if walls is not None:
        write_walls_obj(walls, os.path.join(out, "pathing_walls.obj"), k)
    log("wrote %s (%d models, %d cells, %d tiles, %d warnings)" % (os.path.join(out, "manifest.json"), len(models),
                                                                   len(cell_list), len(tiles), len(warnings)))
    if a.fbx:
        run_fbx(out, a.blender)


def emitter_texture(path):
    """The sprite texture hash of a GWMB emitter-only stub (no geometry), else None."""
    if path is None:
        return None
    try:
        with open(path, encoding="utf-8") as f:
            head = f.read(64)
            if '"emitter_only"' not in head:
                return None
            f.seek(0)
            j = json.load(f)
        t = (j.get("textures") or [None])[0]
        return int(t["file_hash"]) if j.get("emitter_only") and t else None
    except (OSError, ValueError, KeyError, TypeError):
        return None


def settings_block(a, k):
    ch = "castlemist's choice"
    g = "tools/gw1/README.md"
    return {
        "groundRepeatsPerChunk": setting(0, ch, g + ": GW1 terrain is a baked albedo, no repeats"),
        "srgbColourTextures": setting(True, ch, "GWMB writes 8-bit sRGB PNGs"),
        "pickerSolidByteOrder": setting("n/a", ch, "GW1 has no picker"),
        "waterPresetPairing": setting("n/a", ch, "GW1 water: one record"),
        "waterArea": setting("cell quad where the terrain dips below the water height", ch, g),
        "waterAlpha": setting(0.6, ch, g),
        "uvScrollUnitSeconds": setting(1, ch, "no GW1 UV scrolls exported"),
        "darkDecalRule": setting(False, ch, "GW1 materials carry no decal flag"),
        "blendModes": setting("Opaque / Cutout / Fade from the GW1 layer alpha", ch, g + " 'Materials'"),
        "collisionHullSelection": setting("pathing walls + opaque prop render meshes", ch, g + " 'Colliders'"),
        "unityScale": setting(0.0254, "measured", g + " 'Unit'"),
        "clipPhase": setting("every placement at t = 0, looping the model viewer's default loop (gw1loop)", ch,
                             "tools/gw1/README.md 'Animation'"),
        "texelsPerChunk": setting(a.texels_per_chunk, ch, g + " 'Terrain'"),
        "waterTexelsPerChunk": setting(0, ch, "one shared water texture"),
        "maxTextureSize": setting(a.max_bake, ch, "the largest baked mod map"),
        "cellMaxChunks": setting(CELL_CHUNKS * CELL_CHUNKS, ch, g),
        "cellMaxTriangles": setting(10 ** 9, ch, "GW1 cells are not split"),
        "cellMaxTextureMB": setting(1e6, ch, "GW1 cells are not split"),
        "ambient": setting("GWMB's browser formula (draw_dat_browser.cpp)", ch, g + " 'Light'"),
        "unityAxisConversion": setting("ModelImporter.bakeAxisConversion = true: east +X, north +Z, up +Y", "measured",
                                       "castlemist frame probe (unchanged for GW1)"),
        "uv1InUv4": setting(True, ch, "models: a mesh with a UV1 carries a copy in TEXCOORD_4, as castlemist's GW2 models"),
        "lodDistances": setting("%g / %g GW1 units" % tuple(a.lod_distances), ch, "GW1's own are not exported"),
        "lodMissingLevel": setting("a submodel without its own medium / low index set repeats the finer one", ch,
                                   "GWMB has_med_lod / has_low_lod"),
        "terrainHeightRowOrder": setting("row 0 south", ch, "castlemist's r16 convention"),
    }


# ------------------------------------------------------------------ cells
def write_cell(c, out, grid, hk, k, X0, YT, chunk, tile_images, a, water_h, water_png, walls, cell_res):
    glb = Glb()
    nodes = []
    cx0, cy0, cx1, cy1 = c["chunks"]
    o = np.array(c["origin"])
    # terrain mesh (mesh mode)
    ni = (cx1 - cx0 + 1) * SEGMENTS + 1
    nj = (cy1 - cy0 + 1) * SEGMENTS + 1
    cols = np.clip(grid.c0 + cx0 * SEGMENTS + np.arange(ni), 0, grid.cols - 1)
    rows = np.clip(grid.r1 - (cy0 * SEGMENTS + np.arange(nj)), 0, grid.rows - 1)
    I, J = np.meshgrid(np.arange(ni), np.arange(nj))
    X = (X0 + cx0 * chunk + I * grid.dx) * k
    Y = (YT - cy0 * chunk - J * grid.dz) * k
    Z = -hk[np.ix_(rows, cols)]
    P = np.stack([X - o[0], Y - o[1], Z], -1).reshape(-1, 3)
    UV = np.stack([I / (ni - 1), J / (nj - 1)], -1).reshape(-1, 2)
    gx = grid.c0 + cx0 * SEGMENTS + np.arange(ni - 1)
    gr = grid.r1 - (cy0 * SEGMENTS + np.arange(nj - 1)) - 1
    tris = []
    for j in range(nj - 1):
        if gr[j] < grid.r0:
            continue
        for i in range(ni - 1):
            if gx[i] >= grid.c1:
                continue
            v00 = j * ni + i
            v10, v01, v11 = v00 + 1, v00 + ni, v00 + ni + 1
            # map-space right-hand winding points up (-Z), as GW1's own terrain triangles
            tris += [(v00, v10, v01), (v10, v11, v01)]
    if tris:
        tri = np.array(tris)
        # normals from the grid
        Pa = P.reshape(nj, ni, 3)
        gxv = np.gradient(Pa[..., 2], axis=1) / np.maximum(np.gradient(Pa[..., 0], axis=1), 1e-9)
        gyv = np.gradient(Pa[..., 2], axis=0) / np.minimum(np.gradient(Pa[..., 1], axis=0), -1e-9)
        N = np.stack([gxv, gyv, -np.ones_like(gxv)], -1)
        N /= np.linalg.norm(N, axis=-1, keepdims=True)
        # cell albedo from the tiles
        tcx, tcy = (cx0 // TILE_CHUNKS) * TILE_CHUNKS, (cy0 // TILE_CHUNKS) * TILE_CHUNKS
        timg = tile_images.get((tcx, tcy))
        mat = None
        if timg is not None:
            tpc = timg.shape[0] // TILE_CHUNKS
            crop = timg[(cy0 - tcy) * tpc:(cy1 + 1 - tcy) * tpc, (cx0 - tcx) * tpc:(cx1 + 1 - tcx) * tpc]
            w_ = (cx1 - cx0 + 1) * a.cell_texels_per_chunk
            h_ = (cy1 - cy0 + 1) * a.cell_texels_per_chunk
            Image.fromarray(crop).resize((w_, h_), Image.LANCZOS).save(os.path.join(out, "cells", c["id"] + "_albedo.png"))
            c["albedo"] = "cells/%s_albedo.png" % c["id"]
            c["albedoSize"] = [w_, h_]
            mat = glb.material({"name": "Terrain", "pbrMetallicRoughness": {
                "baseColorTexture": {"index": glb.texture(c["id"] + "_albedo.png")}, "metallicFactor": 0.0, "roughnessFactor": 1.0}})
        mesh = glb.mesh("Terrain", {"POSITION": glb.accessor(P, minmax=True), "NORMAL": glb.accessor(N.reshape(-1, 3)),
                                    "TEXCOORD_0": glb.accessor(UV)}, glb.accessor(tri, indices=True), mat)
        nodes.append(glb.node({"name": "Terrain", "mesh": mesh}))
        c["budget"]["triangles"] += len(tris)
        # water
        if water_h is not None and water_png is not None:
            real = hk[np.ix_(rows, cols)]
            if float(real.min()) < water_h * k:
                r = c["rect"]
                wz = -water_h * k
                WP = np.array([[r[0], r[1], wz], [r[2], r[1], wz], [r[0], r[3], wz], [r[2], r[3], wz]]) - [o[0], o[1], 0]
                rep = 1.0 / (1024.0 * k)
                WUV = np.array([[0, 0], [r[2] - r[0], 0], [0, r[3] - r[1]], [r[2] - r[0], r[3] - r[1]]]) * rep
                wm = glb.material({"name": "Water", "alphaMode": "BLEND", "pbrMetallicRoughness": {
                    "baseColorTexture": {"index": glb.texture("water.png")}, "metallicFactor": 0.0, "roughnessFactor": 1.0}})
                mesh = glb.mesh("Water", {"POSITION": glb.accessor(WP, minmax=True),
                                          "NORMAL": glb.accessor(np.tile([0, 0, -1.0], (4, 1))),
                                          "TEXCOORD_0": glb.accessor(WUV)},
                                glb.accessor(np.array([[0, 2, 1], [1, 2, 3]]), indices=True), wm)
                nodes.append(glb.node({"name": "Water", "mesh": mesh}))
                c["water"] = {"texture": water_png, "z": wz,
                              "note": "GW1 water plane at surface_base_height; drawn over the whole cell"}
    # colliders
    parts = []
    col_mat = None
    r = c["rect"]
    if walls is not None:
        mid = walls.mean(axis=1)                 # GW1 (x, y, z) per quad
        sel = (mid[:, 0] * k >= r[0]) & (mid[:, 0] * k < r[2]) & (mid[:, 2] * k >= r[1]) & (mid[:, 2] * k < r[3])
        if sel.any():
            q = walls[sel]
            Pw = np.stack([q[..., 0], q[..., 2], -q[..., 1]], -1).reshape(-1, 3) * k - [o[0], o[1], 0]
            base = np.arange(q.shape[0])[:, None] * 4
            idx = np.concatenate([base + [0, 1, 2], base + [2, 1, 3], base + [0, 2, 1], base + [2, 3, 1]], 0)   # both sides
            parts.append(("Collider_%d" % len(parts), Pw, idx))
    if c["_col"]:
        Ps, Is, nb = [], [], 0
        for (cp, ci), M in c["_col"]:
            W = cp @ M[:3, :3].T + M[:3, 3] - [o[0], o[1], 0]
            Ps.append(W)
            Is.append(ci + nb)
            nb += W.shape[0]
        parts.append(("Collider_%d" % len(parts), np.concatenate(Ps), np.concatenate(Is)))
    for name, Pc, Ic in parts:
        if col_mat is None:
            col_mat = glb.material({"name": "Collision", "doubleSided": True,
                                    "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.2, 0.8, 1.0], "metallicFactor": 0.0, "roughnessFactor": 1.0}})
        mesh = glb.mesh(name, {"POSITION": glb.accessor(Pc, minmax=True)}, glb.accessor(Ic, indices=True), col_mat)
        nodes.append(glb.node({"name": name, "mesh": mesh}))
        c["colliderTriangles"] += int(Ic.size // 3)
    c["colliderParts"] = len(parts)
    if not nodes:   # an empty cell still needs a glb
        nodes.append(glb.node({"name": "Empty"}))
    glb.finish_root(nodes, extra_parent={"name": "Cell", "translation": [float(o[0]), float(o[1]), 0.0]})
    glb.save(os.path.join(out, c["glb"]))


# ------------------------------------------------------------------ pathing walls
def pathing_walls(pathing, height_at, cell, wall_h, warnings):
    """Quads [n, 4, 3] (GW1 x, y, z: bottom-a, bottom-b, top-a, top-b) along the boundary of the
    union of every pathing plane's trapezoids, from a marching-squares contour of their raster."""
    if not isinstance(pathing, dict) or not pathing.get("valid") or not pathing.get("planes"):
        warnings.append("pathing: not in the export: no boundary walls")
        return None
    traps = [t for plane in pathing["planes"] for t in plane]
    if not traps:
        return None
    T = np.array(traps, float)
    xs = np.concatenate([T[:, 2], T[:, 3], T[:, 4], T[:, 5]])
    ys = np.concatenate([T[:, 0], T[:, 1]])
    x0, x1 = xs.min() - 2 * cell, xs.max() + 2 * cell
    y0, y1 = ys.min() - 2 * cell, ys.max() + 2 * cell
    W, H = int(math.ceil((x1 - x0) / cell)) + 1, int(math.ceil((y1 - y0) / cell)) + 1
    from PIL import ImageDraw
    im = Image.new("L", (W, H), 0)
    d = ImageDraw.Draw(im)

    def px(x, y):
        return ((x - x0) / cell, (y1 - y) / cell)
    for yt, yb, xtl, xtr, xbl, xbr in traps:
        d.polygon([px(xtl, yt), px(xtr, yt), px(xbr, yb), px(xbl, yb)], fill=255, outline=255)
    m = np.asarray(im) > 0
    # marching squares on vertex samples m[j, i] (j down = south)
    a = m[:-1, :-1].astype(int)
    b = m[:-1, 1:].astype(int)
    c = m[1:, 1:].astype(int)
    e = m[1:, :-1].astype(int)
    code = a * 8 + b * 4 + c * 2 + e
    segs = []
    # edge midpoints: top (between a,b), right (b,c), bottom (e,c), left (a,e) in (i, j) units
    T_, R_, B_, L_ = (0.5, 0), (1, 0.5), (0.5, 1), (0, 0.5)
    table = {1: [(L_, B_)], 2: [(B_, R_)], 3: [(L_, R_)], 4: [(T_, R_)], 5: [(L_, T_), (B_, R_)], 6: [(T_, B_)],
             7: [(L_, T_)], 8: [(L_, T_)], 9: [(T_, B_)], 10: [(T_, R_), (L_, B_)], 11: [(T_, R_)], 12: [(L_, R_)],
             13: [(B_, R_)], 14: [(L_, B_)]}
    jj, ii = np.nonzero((code > 0) & (code < 15))
    for j, i in zip(jj, ii):
        for p, q in table[int(code[j, i])]:
            segs.append(((i + p[0], j + p[1]), (i + q[0], j + q[1])))
    if not segs:
        return None
    S = np.array(segs, float)   # [n, 2, 2] in (i, j)
    S = merge_collinear(S)
    gx = x0 + S[..., 0] * cell
    gy = y1 - S[..., 1] * cell
    gh = height_at(gx, gy)
    bot = gh - 200.0
    top = gh + wall_h
    Q = np.stack([np.stack([gx[:, 0], bot[:, 0], gy[:, 0]], -1), np.stack([gx[:, 1], bot[:, 1], gy[:, 1]], -1),
                  np.stack([gx[:, 0], top[:, 0], gy[:, 0]], -1), np.stack([gx[:, 1], top[:, 1], gy[:, 1]], -1)], 1)
    return Q


def merge_collinear(S):
    """Joins chains of same-direction segments (marching-squares output) into longer ones."""
    from collections import defaultdict
    key = lambda p: (round(p[0] * 2), round(p[1] * 2))
    starts = defaultdict(list)
    for k, s in enumerate(S):
        starts[key(s[0])].append(k)
    used = np.zeros(len(S), bool)
    out = []
    for k in range(len(S)):
        if used[k]:
            continue
        used[k] = True
        a, b = S[k][0].copy(), S[k][1].copy()
        d = b - a
        while True:
            nxt = [m for m in starts.get(key(b), []) if not used[m] and np.allclose(S[m][1] - S[m][0], d)]
            if not nxt or np.linalg.norm(b - a) > 64:
                break
            used[nxt[0]] = True
            b = S[nxt[0]][1].copy()
        out.append((a, b))
    return np.array(out)


def write_walls_obj(Q, path, k):
    with open(path, "w") as f:
        f.write("# GW1 pathing boundary walls, castlemist map space (x east, y north, z down) x %g\n" % k)
        for q in Q:
            for v in q:
                f.write("v %.3f %.3f %.3f\n" % (v[0] * k, v[2] * k, -v[1] * k))
        for n in range(len(Q)):
            b = n * 4 + 1
            f.write("f %d %d %d\nf %d %d %d\n" % (b, b + 1, b + 2, b + 2, b + 1, b + 3))


def spawn_point(pathing):
    """The centre of the largest ground-plane trapezoid (GW1 x, z), or None."""
    if not isinstance(pathing, dict) or not pathing.get("planes"):
        return None
    best = None
    for yt, yb, xtl, xtr, xbl, xbr in pathing["planes"][0]:
        area = abs(yt - yb) * (abs(xtr - xtl) + abs(xbr - xbl)) / 2
        if best is None or area > best[0]:
            best = (area, (xtl + xtr + xbl + xbr) / 4, (yt + yb) / 2)
    return best[1:] if best else None


# ------------------------------------------------------------------ sky, light, probe
def write_sky(env, src, out, warnings):
    st = env_pick(env, "sky_textures") if env else None
    bg = (st or {}).get("background") if isinstance(st, dict) else None
    if not bg:
        return None
    p = os.path.join(src, bg.get("png") or "%s.png" % bg.get("file_hash"))
    try:
        im = np.asarray(Image.open(p).convert("RGB"), np.float32)
    except OSError:
        warnings.append("sky: background %s missing: no skybox" % p)
        return None
    fog = env_pick(env, "fog") if env else None
    fogc = np.array((fog or {}).get("rgb") or [40, 40, 50], np.float32)
    W, H = 2048, 1024
    eq = np.zeros((H, W, 3), np.float32)
    band = H // 2 - int(H * 0.30)                                    # horizon at H/2, texture up to ~54 deg
    hb, wb = im.shape[:2]
    cols = (np.arange(W) * wb // W) % wb
    top = im[0, cols]
    zenith = im[0].mean(0)
    for y in range(H):
        if y < band:          # above the texture: its top row fading to its mean top colour at the zenith
            f = y / max(band, 1)
            eq[y] = zenith * (1 - f) + top * f
        elif y < H // 2:      # the background texture between ~54 degrees and the horizon
            ty = (y - band) * hb // (H // 2 - band)
            eq[y] = im[min(ty, hb - 1), cols]
        else:                 # below the horizon: the fog colour
            eq[y] = fogc
    Image.fromarray(np.clip(eq, 0, 255).astype(np.uint8)).save(os.path.join(out, "sky/day/baked/equirect.png"))
    with open(os.path.join(out, "sky/sky.json"), "w") as f:
        json.dump({"approximate": True, "source": "gw1", "modes": [{"name": "day", "baked": True,
                   "sources": {"background": bg.get("file_hash")}, "layers": ["base"]}]}, f, indent=1)
    return {"json": "sky/sky.json", "default": "day", "equirect": "sky/day/baked/equirect.png"}


def light_and_env(env, k, warnings):
    """light (sun, flat ambient) from GW1 lighting the way GWMB's browser derives it, and an environment
    block whose haze carries GW1's fog as castlemist's Linear fog reads it."""
    sun_dir = np.array([1.0, -0.98, 0.0])            # GWMB's default light direction, GW1 frame
    sun_dir /= np.linalg.norm(sun_dir)
    dmap = gw1v_to_map(sun_dir)
    unity_fwd = (C_U @ dmap).tolist()
    lit = env_pick(env, "lighting") if env else None
    if lit:
        amb = [c / 510.0 for c in lit["ambient_rgb"]]
        sun = [c / 510.0 for c in lit["sun_rgb"]]
        h, s, _ = rgb_to_hsl(*amb)
        amb = list(hsl_to_rgb(h, s, max(lit["ambient_intensity"] / 255.0 * 0.9, 0.7)))
        h, s, _ = rgb_to_hsl(*sun)
        sun = list(hsl_to_rgb(h, s, max(lit["sun_intensity"] / 255.0 * 0.9, 0.5)))
        present = True
    else:
        amb, sun, present = [0.5, 0.5, 0.5], [1.0, 1.0, 1.0], False
        warnings.append("light: no GW1 lighting record in the export: grey ambient, white sun")
    warnings.append("light: GW1 stores no sun direction in the export; GWMB's default (1, -0.98, 0) is used")
    light = {"present": present, "presetIndex": 0, "ambient": amb,
             "sun": {"toSun": (-dmap).tolist(), "unityForward": unity_fwd,
                     "blenderDirection": [dmap[0], dmap[1], -dmap[2]], "color": sun, "intensity": 1.0},
             "fill": {"color": amb, "intensity": 1.0}}
    environment = None
    fog = env_pick(env, "fog") if env else None
    if fog:
        c = [x / 255.0 for x in fog["rgb"]]
        environment = {
            "preset": 0, "lights": [{"color": sun, "intensity": 1.0, "unityForward": unity_fwd}],
            "shadowInfluence": 0.0, "backlight": None,
            "haze": {"near": c + [0.0], "far": c + [1.0],
                     "distRange": [fog["distance_start"] * k, fog["distance_end"] * k], "depthCue": 0.0,
                     # GW1 height fog (z_start / z_end, GW1 y up) kept as castlemist's map-z range, alpha 0: not drawn
                     "height": c + [0.0],
                     "heightRange": [-fog.get("z_start", 0) * k, -fog.get("z_end", 0) * k],
                     "heightRangeUnity": sorted([fog.get("z_start", 0) * k, fog.get("z_end", 0) * k]),
                     "sunDirRange": [0.0, 0.0]},
            "effect": None,
        }
        warnings.append("environment: GW1 fog %s from %g to %g units as the haze; its height range (z_start %g, z_end %g) is "
                        "not mapped" % (fog["rgb"], fog["distance_start"], fog["distance_end"], fog.get("z_start", 0), fog.get("z_end", 0)))
    return light, environment


def write_probe(out):
    """The frame probe (castlemist's): bars east 300, north 200, up 100 map units."""
    g = Glb()
    nodes = []
    for name, size, col in (("Probe_East", (300, 20, 20), (1, 0, 0)), ("Probe_North", (20, 200, 20), (0, 1, 0)),
                            ("Probe_Up", (20, 20, 100), (0, 0, 1))):
        lo = np.array([0.0 if size[0] > 20 else -10, 0.0 if size[1] > 20 else -10, 0.0])
        hi = lo + np.array(size, float)
        if name == "Probe_Up":   # up is -Z
            lo, hi = np.array([-10.0, -10.0, -100.0]), np.array([10.0, 10.0, 0.0])
        elif name == "Probe_East":
            lo, hi = np.array([0.0, -10.0, -10.0]), np.array([300.0, 10.0, 10.0])
        else:
            lo, hi = np.array([-10.0, 0.0, -10.0]), np.array([10.0, 200.0, 10.0])
        P, I = box(lo, hi)
        mat = g.material({"name": name + "_Mat", "extensions": {"KHR_materials_unlit": {}},
                          "pbrMetallicRoughness": {"baseColorFactor": list(col) + [1.0], "metallicFactor": 0.0, "roughnessFactor": 1.0}})
        mesh = g.mesh(name, {"POSITION": g.accessor(P, minmax=True)}, g.accessor(I, indices=True), mat)
        nodes.append(g.node({"name": name, "mesh": mesh}))
    g.j["extensionsUsed"] = ["KHR_materials_unlit"]
    g.finish_root(nodes)
    g.save(os.path.join(out, "probe.glb"))


def box(lo, hi):
    c = np.array([[x, y, z] for z in (lo[2], hi[2]) for y in (lo[1], hi[1]) for x in (lo[0], hi[0])], float)
    f = [(0, 2, 1), (1, 2, 3), (4, 5, 6), (5, 7, 6), (0, 1, 4), (1, 5, 4), (2, 6, 3), (3, 6, 7), (0, 4, 2), (2, 4, 6),
         (1, 3, 5), (3, 7, 5)]
    return c, np.array(f)


def run_fbx(out, blender):
    if blender is None:
        cands = sorted(glob.glob(r"C:\Program Files\Blender Foundation\Blender *\blender.exe"))
        blender = cands[-1] if cands else None
    if blender is None:
        log("--fbx: no Blender found")
        return
    script = os.path.join(HERE, "..", "blender", "castlemist_world.py")
    log("fbx: %s --to-fbx %s" % (blender, out))
    subprocess.run([blender, "-b", "--factory-startup", "-P", script, "--", "--to-fbx", out], check=False)


T0 = time.time()
if __name__ == "__main__":
    sys.exit(main(sys.argv))
