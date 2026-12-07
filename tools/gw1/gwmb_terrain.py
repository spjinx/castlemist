"""GW1 terrain from a GuildWarsMapBrowser (GWMB) map export: the height / texture grids and the
baked albedo, ported from GWMB's Terrain.cpp (Terrain::GenerateTerrainMesh) and
TerrainRevPixelShader.hlsl. Used by gwmb_to_world.py; numpy + Pillow only.

The grid is GWMB's: rows bottom-up (row r at GW1 z = min_z + r * dz), grid_dim_z + 1 rows and
grid_dim_x + 1 columns. GWMB fills rows 1..grid_dim_z and columns 0..grid_dim_x - 1 from the
map file (file row k -> grid row grid_dim_z - k); row 0 and the last column are never filled.
"""
import math
import os

import numpy as np
from PIL import Image

# Terrain.cpp constants
TILE = 256.0
QUAD = 128.0
BORDER = 8.5
# corner mask (TL=1, TR=2, BL=4, BR=8) -> (primary, secondary); 0x8000 = rotated, & 3 = quadrant
VARIANT_LOOKUP = [
    (0x8000, 0x0000), (0x8003, -1), (0x0001, -1), (0x8000, -1),
    (0x8001, -1), (0x0002, -1), (0x8001, 0x0001), (0x0002, 0x0001),
    (0x0003, -1), (0x8003, 0x0003), (0x8002, -1), (0x8000, 0x0003),
    (0x0000, -1), (0x0000, 0x8003), (0x0000, 0x0001), (0x8002, 0x0002),
]
OFFSET_X = (0.0, 128.0, 0.0, 128.0)
OFFSET_Y = (0.0, 0.0, 128.0, 128.0)
NEUTRAL = (0, 3, False)   # make_neutral_uv: atlas slot 0, quadrant 3, not rotated


def prng_next(state):
    """Terrain.cpp prng_next (Park-Miller 48271 with ArenaNet's correction), returns (value, state)."""
    mult = (48271 * state) & 0xFFFFFFFF
    quot = state // 44488
    correction = (0x7FFFFFFF * quot) & 0xFFFFFFFF
    v2 = (mult - correction) & 0xFFFFFFFF
    if v2 > 0x7FFFFFFF:
        v2 = (v2 + 0x80000000) & 0xFFFFFFFF
    if v2 == 0:
        v2 = 123459876
    return v2, v2


class TerrainGrid:
    """Heights, texture indices and shadow bytes on GWMB's bottom-up grid (see module doc)."""

    def __init__(self, mj, warnings):
        t = mj["terrain"]
        self.dim_x = int(t["width"])
        self.dim_z = int(t["height"])
        self.min_x, self.max_x = float(mj["min_x"]), float(mj["max_x"])
        self.min_z, self.max_z = float(mj["min_z"]), float(mj["max_z"])
        self.dx = (self.max_x - self.min_x) / self.dim_x
        self.dz = (self.max_z - self.min_z) / self.dim_z
        R, C = self.dim_z + 1, self.dim_x + 1
        self.rows, self.cols = R, C
        verts = t["vertices"]
        self.format = "v8" if verts and "uv_coord0" in verts[0] else "old"
        pos = np.array([(v["pos"]["x"], v["pos"]["y"], v["pos"]["z"]) for v in verts], dtype=np.float64)
        ci = np.rint((pos[:, 0] - self.min_x) / self.dx).astype(np.int64)
        ri = np.rint((pos[:, 2] - self.min_z) / self.dz).astype(np.int64)
        ok = (ci >= 0) & (ci < C) & (ri >= 0) & (ri < R)
        H = np.full((R, C), np.nan)
        H[ri[ok], ci[ok]] = pos[ok, 1]
        self.H = H
        grids = mj.get("terrain_grids")
        self.TI = None
        self.SB = None
        if isinstance(grids, dict) and grids.get("texture_index"):
            gr, gc = int(grids["rows"]), int(grids["cols"])
            if (gr, gc) != (R, C):
                warnings.append("terrain_grids is %dx%d, the terrain grid %dx%d: grids ignored" % (gr, gc, R, C))
            else:
                self.TI = np.array(grids["texture_index"], dtype=np.int64).reshape(R, C)
                if grids.get("shadow_map_byte"):
                    self.SB = np.array(grids["shadow_map_byte"], dtype=np.float64).reshape(R, C)
        if self.TI is None and verts and "texture_index" in verts[0]:
            TI = np.full((R, C), -1, dtype=np.int64)
            ti = np.array([v["texture_index"] for v in verts], dtype=np.int64)
            TI[ri[ok], ci[ok]] = ti[ok]
            self.TI = TI
            warnings.append("terrain: old GWMB export (per-vertex texture_index, no terrain_grids): texture grid "
                            "rebuilt from the vertices; the grid's top row is missing in that format and is copied "
                            "from the row below")
        # The real data: rows 1..dim_z, columns 0..dim_x - 1 (GWMB never fills row 0 or column dim_x).
        self.r0, self.r1 = 1, R - 1
        self.c0, self.c1 = 0, C - 2
        filled = ~np.isnan(H)
        rows_filled = np.where(filled[:, :C - 1].any(axis=1))[0]
        if rows_filled.size and rows_filled.max() < self.r1:
            self.r1 = int(rows_filled.max())
        self._fill_edges()

    def _fill_edges(self):
        """Clamp-copies the real block outwards over row 0, the last column and any gap (NaN)."""
        H = self.H
        r0, r1, c0, c1 = self.r0, self.r1, self.c0, self.c1
        for arr in [a for a in (self.H, self.TI, self.SB) if a is not None]:
            if arr is H:
                blk = arr[r0:r1 + 1, c0:c1 + 1]
                if np.isnan(blk).any():  # interior gaps: nearest along rows, then columns
                    for r in range(blk.shape[0]):
                        row = blk[r]
                        m = np.isnan(row)
                        if m.all():
                            continue
                        idx = np.where(~m, np.arange(row.size), 0)
                        np.maximum.accumulate(idx, out=idx)
                        row[m] = row[idx[m]]
                        row[np.isnan(row)] = row[~np.isnan(row)][0]
            arr[:r0, :] = arr[r0:r0 + 1, :]
            arr[r1 + 1:, :] = arr[r1:r1 + 1, :]
            arr[:, c1 + 1:] = arr[:, c1:c1 + 1]
            arr[:, :c0] = arr[:, c0:c0 + 1]
        self.H = np.nan_to_num(self.H)

    # ------------------------------------------------------------------ layers
    def quad_layers(self):
        """Per quad (grid_z, grid_x) of the bottom-up grid: up to three layers (atlas slot, quadrant,
        rotated), exactly as Terrain::GenerateTerrainMesh builds tex_coord0..2. Returns arrays
        slot[3, R-1, C-1] (int, 0 = neutral), quad[3, ...], rot[3, ...] (bool)."""
        R, C = self.rows, self.cols
        TI = self.TI
        slot = np.zeros((3, R - 1, C - 1), dtype=np.int64)
        quad = np.full((3, R - 1, C - 1), 3, dtype=np.int64)
        rot = np.zeros((3, R - 1, C - 1), dtype=bool)
        dim_x, dim_z = self.dim_x, self.dim_z
        chunks_x = (dim_x - 1 + 31) // 32
        chunks_z = (dim_z - 1 + 31) // 32
        for cz in range(chunks_z):
            for cx in range(chunks_x):
                state = cz ^ (cx << 16)
                for lz in range(32):
                    for lx in range(32):
                        rnd, state = prng_next(state)
                        gx = cx * 32 + lx
                        gz = (dim_z - 1) - (cz * 32 + lz)
                        if gx >= dim_x - 1 or gz < 0:
                            continue
                        pq = rnd & 3
                        tl, tr = int(TI[gz + 1, gx]), int(TI[gz + 1, gx + 1])
                        bl, br = int(TI[gz, gx]), int(TI[gz, gx + 1])
                        if tl == tr == bl == br:
                            layers = [(tl + 1, pq, False)]
                        else:
                            masks = {}
                            for tex, bit in ((tl, 1), (tr, 2), (bl, 4), (br, 8)):
                                masks[tex] = masks.get(tex, 0) | bit
                            tl_sorted = sorted(masks.items())
                            layers = []
                            for i, (tex, mask) in enumerate(tl_sorted):
                                prim = VARIANT_LOOKUP[mask][0]
                                if i == 0:
                                    layers.append((tex + 1, pq, False))
                                else:
                                    layers.append((tex + 1, prim & 3, bool(prim & 0x8000)))
                            if len(tl_sorted) == 2:
                                sec = VARIANT_LOOKUP[tl_sorted[1][1]][1]
                                if sec != -1:
                                    layers.append((tl_sorted[1][0] + 1, sec & 3, bool(sec & 0x8000)))
                        for k in range(3):
                            s, q, r = layers[k] if k < len(layers) else NEUTRAL
                            slot[k, gz, gx] = max(s, 0)
                            quad[k, gz, gx] = q
                            rot[k, gz, gx] = r
        return slot, quad, rot


def corner_uv(slot, quad, rot, corner):
    """Terrain.cpp calculate_corner_uv (atlas UV of one quad corner, corner 0 TL, 1 TR, 2 BL, 3 BR)."""
    eff = 3 - corner if rot else corner
    cx, cy = eff % 2, eff // 2
    lx = BORDER if cx == 0 else QUAD - BORDER
    ly = BORDER if cy == 0 else QUAD - BORDER
    px = (slot % 8) * TILE + OFFSET_X[quad] + lx
    py = (slot // 8) * TILE + OFFSET_Y[quad] + ly
    return px / 2048.0, py / 2048.0


def load_tiles(textures, folder, warnings):
    """The terrain textures as 256 x 256 RGBA float arrays (the atlas tiles; slot k = textures[k - 1]),
    with a box-filtered mip chain each. Slot 0 is the transparent neutral tile."""
    tiles = [None]
    for t in textures:
        p = os.path.join(folder, "%d.png" % t["file_hash"])
        try:
            im = Image.open(p).convert("RGBA")
        except OSError:
            warnings.append("terrain texture %d: %s missing, drawn magenta" % (t["file_hash"], p))
            im = Image.new("RGBA", (256, 256), (255, 0, 255, 255))
        if im.size != (256, 256):
            im = im.resize((256, 256), Image.BICUBIC)
        tiles.append(im)
    mips = []
    for k, im in enumerate(tiles):
        chain = []
        if im is None:
            for lv in range(9):
                n = 256 >> lv
                chain.append(np.zeros((n, n, 4), np.float32))
        else:
            a = np.asarray(im, dtype=np.float32) / 255.0
            chain.append(a)
            while chain[-1].shape[0] > 1:
                b = chain[-1]
                chain.append(0.25 * (b[0::2, 0::2] + b[1::2, 0::2] + b[0::2, 1::2] + b[1::2, 1::2]))
        mips.append(chain)
    return mips


def _bilinear_tile(stack, slot, px, py):
    """Bilinear sample with wrap of a stack[slots, n, n, 4] at continuous texel coords (px, py)."""
    n = stack.shape[1]
    x = px - 0.5
    y = py - 0.5
    x0 = np.floor(x)
    y0 = np.floor(y)
    fx = (x - x0)[..., None]
    fy = (y - y0)[..., None]
    x0 = x0.astype(np.int64) % n
    y0 = y0.astype(np.int64) % n
    x1 = (x0 + 1) % n
    y1 = (y0 + 1) % n
    a = stack[slot, y0, x0]
    b = stack[slot, y0, x1]
    c = stack[slot, y1, x0]
    d = stack[slot, y1, x1]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def bake_albedo(grid, layers, mips, x0, y_top, size_units, res, gain=1.4, shadow=None, supersample=2):
    """The terrain colour of the square [x0, x0 + size] x [y_top - size, y_top] (GW1 x / z units) at
    res x res texels, row 0 north: TerrainRevPixelShader's three atlas layers blended by alpha
    (result = t0; lerp(result, t1, t1.a); lerp(result, t2, t2.a)) times `gain` (the shader's 1.4),
    optionally times the per-vertex shadow byte / 255 (`shadow`: None, or a blend weight 0..1).
    Returns uint8 RGB [res, res, 3]."""
    slot, quad, rot = layers
    cell_px = (QUAD - 2 * BORDER)          # texels of a quadrant drawn across one cell
    texels_per_cell = res * grid.dx / size_units
    spacing = cell_px / max(texels_per_cell * supersample, 1e-6)
    lv = int(max(0, math.floor(math.log2(max(spacing, 1.0)))))
    lv = min(lv, 6)
    stack = np.stack([m[lv] for m in mips])  # [slots, n, n, 4]
    scale = stack.shape[1] / TILE
    out = np.zeros((res, res, 3), np.float32)
    step = size_units / res
    strip = max(1, 262144 // (res * supersample * supersample))
    R1, C1 = grid.rows - 1, grid.cols - 1
    for r0 in range(0, res, strip):
        r1 = min(res, r0 + strip)
        acc = np.zeros((r1 - r0, res, 3), np.float32)
        for sy in range(supersample):
            for sx in range(supersample):
                ys = y_top - (np.arange(r0, r1) + (sy + 0.5) / supersample) * step
                xs = x0 + (np.arange(res) + (sx + 0.5) / supersample) * step
                X, Y = np.meshgrid(xs, ys)
                gxf = (X - grid.min_x) / grid.dx
                gzf = (Y - grid.min_z) / grid.dz
                gx = np.clip(np.floor(gxf).astype(np.int64), grid.c0, min(grid.c1, C1) - 1)
                gz = np.clip(np.floor(gzf).astype(np.int64), max(grid.r0, 0), R1 - 1)
                s = np.clip(gxf - gx, 0, 1)
                t = np.clip(gzf - gz, 0, 1)
                res_c = None
                for k in range(3):
                    sl = slot[k, gz, gx]
                    q = quad[k, gz, gx]
                    rt = rot[k, gz, gx]
                    u = np.where(rt, 1 - s, s)
                    v = np.where(rt, t, 1 - t)
                    qx = np.array(OFFSET_X)[q]
                    qy = np.array(OFFSET_Y)[q]
                    px = (qx + BORDER + (QUAD - 2 * BORDER) * u) * scale
                    py = (qy + BORDER + (QUAD - 2 * BORDER) * v) * scale
                    c = _bilinear_tile(stack, sl, px, py)
                    if res_c is None:
                        res_c = c[..., :3]
                    else:
                        a = c[..., 3:4]
                        res_c = res_c * (1 - a) + c[..., :3] * a
                col = res_c * gain
                if shadow is not None and grid.SB is not None:
                    sb = grid.SB
                    w = (sb[gz, gx] * (1 - s) * (1 - t) + sb[gz, gx + 1] * s * (1 - t) +
                         sb[gz + 1, gx] * (1 - s) * t + sb[gz + 1, gx + 1] * s * t) / 255.0
                    col = col * (1 - shadow + shadow * w[..., None])
                acc += np.clip(col, 0, 1)
        out[r0:r1] = acc / (supersample * supersample)
    return (np.clip(out, 0, 1) * 255.0 + 0.5).astype(np.uint8)


def check_against_v8(grid, layers, mj, limit=200000):
    """Max |atlas UV| difference between this port and the v8 export's uv_coord0..2 over the real quads' non-neutral
    layers (None if not v8)."""
    verts = mj["terrain"]["vertices"]
    if not verts or "uv_coord0" not in verts[0]:
        return None
    slot, quad, rot = layers
    worst = 0.0
    n = min(len(verts) // 4, limit)
    for qi in range(n):
        vs = verts[4 * qi:4 * qi + 4]
        xL = vs[0]["pos"]["x"]
        zB = vs[2]["pos"]["z"]
        gx = int(round((xL - grid.min_x) / grid.dx))
        gz = int(round((zB - grid.min_z) / grid.dz))
        if gz < grid.r0:     # GWMB's quads on its unfilled row 0
            continue
        for corner, v in enumerate(vs):
            for k in range(3):
                if slot[k, gz, gx] == 0:   # neutral padding: GWMB writes one constant UV, invisible either way
                    continue
                u, w = corner_uv(int(slot[k, gz, gx]), int(quad[k, gz, gx]), bool(rot[k, gz, gx]), corner)
                e = v["uv_coord%d" % k]
                worst = max(worst, abs(e["x"] - u), abs(e["y"] - w))
    return worst
