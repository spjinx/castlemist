"""GW1 prop models (GWMB model_0x<HASH>_gwmb.json) -> castlemist model folders: <hash>.glb +
materials.json, with GWMB's old / new model pixel shaders mapped onto what castlemist's
Castlemist/GW2 shader draws (a base colour on its UV set, one detail-multiply2x "mod" layer on its
own UV set, an optional normal map). See README.md "Materials" for the rules."""
import hashlib
import json
import math
import os

import numpy as np
from PIL import Image, ImageDraw

from gwmb_glb import Glb
import gwmb_anim
import gwmb_normals

OLD_TYPES = (4, 6)   # PixelShaderType::OldModel in the v8 export (4) and in older exports (6)
NEW_TYPES = (5, 7)   # NewModel
TEX_NORMALMAP = 2    # TextureType::NormalMap


# ------------------------------------------------------------------ textures
class TexturePool:
    """Source textures (the export's <hash>.png) as float RGBA arrays, and the copies / generated maps
    written into the world export (textures/<hash>.png, textures/gen/<sha1>_<Role>.png)."""

    def __init__(self, src_dir, out_root, warnings):
        self.src = src_dir
        self.root = out_root
        self.warn = warnings
        self.cache = {}
        self.copied = {}
        os.makedirs(os.path.join(out_root, "textures", "gen"), exist_ok=True)

    def array(self, h):
        if h not in self.cache:
            p = os.path.join(self.src, "%d.png" % h)
            try:
                a = np.asarray(Image.open(p).convert("RGBA"), dtype=np.float32) / 255.0
            except OSError:
                self.warn.append("texture %d: %s missing, drawn magenta" % (h, p))
                a = np.zeros((4, 4, 4), np.float32)
                a[..., 0] = a[..., 2] = a[..., 3] = 1
            self.cache[h] = a
        return self.cache[h]

    def copy(self, h):
        """textures/<h>.png in the export (copied once); returns (path relative to the export, bytes)."""
        rel = "textures/%d.png" % h
        if h not in self.copied:
            dst = os.path.join(self.root, rel)
            src = os.path.join(self.src, "%d.png" % h)
            if os.path.isfile(src):
                with open(src, "rb") as f:
                    data = f.read()
            else:
                a = (self.array(h) * 255 + 0.5).astype(np.uint8)
                Image.fromarray(a, "RGBA").save(dst)
                with open(dst, "rb") as f:
                    data = f.read()
            with open(dst, "wb") as f:
                f.write(data)
            self.copied[h] = len(data)
        return rel, self.copied[h]

    def generated(self, arr, role, alpha=True):
        """A generated map (float RGBA 0..1) as textures/gen/<sha1>_<role>.png; returns (rel path, bytes)."""
        a = (np.clip(arr, 0, 1) * 255.0 + 0.5).astype(np.uint8)
        im = Image.fromarray(a if alpha else a[..., :3], "RGBA" if alpha else "RGB")
        import io
        buf = io.BytesIO()
        im.save(buf, "PNG", optimize=False)
        data = buf.getvalue()
        sha = hashlib.sha1(data).hexdigest()
        rel = "textures/gen/%s_%s.png" % (sha, role)
        p = os.path.join(self.root, rel)
        if not os.path.exists(p):
            with open(p, "wb") as f:
                f.write(data)
        return rel, len(data)


def sample(img, u, v):
    """Bilinear, wrapping sample of img[h, w, 4] at UVs (D3D / glTF convention: v down)."""
    h, w = img.shape[:2]
    x = u * w - 0.5
    y = v * h - 0.5
    x0 = np.floor(x)
    y0 = np.floor(y)
    fx = (x - x0)[..., None]
    fy = (y - y0)[..., None]
    x0 = x0.astype(np.int64) % w
    y0 = y0.astype(np.int64) % h
    x1 = (x0 + 1) % w
    y1 = (y0 + 1) % h
    return ((img[y0, x0] * (1 - fx) + img[y0, x1] * fx) * (1 - fy) +
            (img[y1, x0] * (1 - fx) + img[y1, x1] * fx) * fy)


def texel_grid(res):
    """UVs of the texel centres of a res[0] x res[1] (w, h) map."""
    w, h = res
    u, v = np.meshgrid((np.arange(w) + 0.5) / w, (np.arange(h) + 0.5) / h)
    return u, v


# ------------------------------------------------------------------ GWMB's old model shader
def mult_of(flag, prev_flag):
    return 1.0 if ((flag == 7 and prev_flag == 8) or flag in (6, 0)) else 2.0


def is_multiply(flag, slot):
    return not (flag in (3, 5) or (flag == 4 and slot > 0))


def run_old_chain(layers, samples, init):
    """OldModelPixelShader's layer loop on per-texel samples. layers: dicts (flag, textype, slot,
    use); samples[i]: float RGBA [..., 4] or None (layer left out: treated as not drawn, but its
    flag still counts as the previous one, as the shader's prev_* would after it). init: the
    stand-in for the vertex lighting colour (rgb). Returns (rgb, accumulated alpha)."""
    shape = next(s.shape[:-1] for s in samples if s is not None)
    c = np.empty(shape + (4,), np.float32)
    c[..., :3] = init
    c[..., 3] = 1.0
    a = np.zeros(shape, np.float32)
    prev_type, prev_flag = -1, -1
    for L, s in zip(layers, samples):
        flag = L["flag"]
        if s is None:
            prev_type, prev_flag = L["textype"], flag
            continue
        alpha = s[..., 3].copy()
        if flag in (3, 6, 7):
            alpha = 1 - alpha
        elif flag == 0:
            alpha = np.ones_like(alpha)
        skip = np.zeros(shape, bool)
        if flag == 8:
            skip |= alpha == 0
        if flag == 7:
            skip |= a == 0
        keep = ~skip
        a = np.where(keep, a + alpha * (1 - a), a)
        mult = mult_of(flag, prev_flag)
        if flag in (3, 5):
            if prev_type == 1:
                n = np.clip(s[..., 3:4] * c + s, 0, 1)
            else:
                n = np.clip(c[..., 3:4] * s + c, 0, 1)
        elif flag == 4 and L["slot"] > 0:
            n = np.clip(c + (s - c) * s[..., 3:4], 0, 1)
        else:
            n = np.clip(c * s * mult, 0, 1)
        c = np.where(keep[..., None], n, c)
        prev_type, prev_flag = L["textype"], flag
    return c[..., :3], a, c[..., 3]


# ------------------------------------------------------------------ bake raster
def raster_ids(uv, tris, res):
    """Triangle id + 1 per texel (0 = empty) of triangles `tris` drawn in UV space `uv` (0..1) at res."""
    w, h = res
    im = Image.new("I", (w, h), 0)
    d = ImageDraw.Draw(im)
    p = uv * np.array([w, h])
    for k, t in enumerate(tris):
        d.polygon([tuple(p[t[0]]), tuple(p[t[1]]), tuple(p[t[2]])], fill=k + 1)
    return np.asarray(im, dtype=np.int64)


def dilate_ids(ids, steps=4):
    for _ in range(steps):
        empty = ids == 0
        if not empty.any():
            break
        n = ids.copy()
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            sh = np.roll(np.roll(ids, dy, 0), dx, 1)
            n = np.where((n == 0) & (sh > 0), sh, n)
        ids = n
    return ids


def barycentric(uv, tris, ids, res):
    """Per texel (of the ids map) the triangle's barycentric weights at the texel centre (extrapolated
    for dilated texels). Returns (tri index array, w0, w1, w2) over the texels with an id."""
    w, h = res
    ys, xs = np.nonzero(ids)
    t = ids[ys, xs] - 1
    P = np.stack([(xs + 0.5) / w, (ys + 0.5) / h], 1)
    a = uv[tris[t, 0]]
    b = uv[tris[t, 1]]
    c = uv[tris[t, 2]]
    v0 = b - a
    v1 = c - a
    v2 = P - a
    d00 = (v0 * v0).sum(1)
    d01 = (v0 * v1).sum(1)
    d11 = (v1 * v1).sum(1)
    d20 = (v2 * v0).sum(1)
    d21 = (v2 * v1).sum(1)
    den = d00 * d11 - d01 * d01
    den = np.where(np.abs(den) < 1e-20, 1e-20, den)
    wb = (d11 * d20 - d01 * d21) / den
    wc = (d00 * d21 - d01 * d20) / den
    wa = 1 - wb - wc
    return ys, xs, t, wa, wb, wc


def uv_set_quality(uv, tris):
    """(overlap ratio, coverage) of a UV set, rasterised at 256: sum of triangle areas / covered area."""
    lo = uv.min(0)
    span = np.maximum(uv.max(0) - lo, 1e-9)
    n = (uv - lo) / span
    ids = raster_ids(n, tris, (256, 256))
    covered = (ids > 0).mean()
    a = n[tris]
    area = 0.5 * np.abs((a[:, 1, 0] - a[:, 0, 0]) * (a[:, 2, 1] - a[:, 0, 1]) -
                        (a[:, 2, 0] - a[:, 0, 0]) * (a[:, 1, 1] - a[:, 0, 1])).sum()
    return area / max(covered, 1e-9), covered, lo, span


def pow2(n, lo=32, hi=2048):
    n = int(max(lo, min(hi, n)))
    return 1 << int(round(math.log2(n)))


# ------------------------------------------------------------------ model conversion
def _vec(d, keys="xyz"):
    return [d[k] for k in keys]


def read_submodel(sm):
    vs = sm["vertices"]
    n = len(vs)
    pos = np.array([_vec(v["pos"]) for v in vs], np.float64).reshape(n, 3)
    nrm = np.array([_vec(v["normal"]) for v in vs], np.float64).reshape(n, 3)
    has_n = all(v.get("has_normal", True) for v in vs)
    nuv = max([len(v["texture_uv_coords"]) for v in vs] + [0])
    uvs = np.zeros((nuv, n, 2), np.float64)
    for i, v in enumerate(vs):
        for k, c in enumerate(v["texture_uv_coords"]):
            uvs[k, i] = (c["x"], c["y"])
    return pos, nrm, has_n, uvs


def gw1_to_map(v, k=1.0):
    """GWMB's GW1 frame (x, y up, z north; left-handed) -> castlemist map space (x east, y north, z down)."""
    return np.stack([v[:, 0], v[:, 2], -v[:, 1]], 1) * k


class ModelResult:
    def __init__(self):
        self.status = "ok"
        self.error = None
        self.triangles = 0
        self.lod_tris = [0, 0, 0]
        self.levels = 1
        self.texture_bytes = 0
        self.materials = []
        self.collider = None   # (positions map-space model-local [n, 3], indices [m, 3]) of opaque parts
        self.clips = []        # animated: [gwmb_anim.CLIP_NAME]
        self.anim_note = None
        self.warnings = []


def convert_model(path, model_hash, out_root, pool, unit, opts):
    """One GWMB model JSON -> models/<hash>/<hash>.glb + materials.json. Returns a ModelResult."""
    r = ModelResult()
    folder = os.path.join(out_root, "models", str(model_hash))
    os.makedirs(folder, exist_ok=True)
    try:
        with open(path, encoding="utf-8") as f:
            mj = json.load(f)
    except (OSError, ValueError) as e:
        r.status, r.error = "failed", "%s: %s" % (os.path.basename(path), e)
        return r
    if mj.get("emitter_only"):
        mj = hanging_card(mj, r.warnings)
        if mj is None:
            r.status = "empty"
            return r
    textures = mj.get("textures") or []
    subs = mj.get("submodels") or []
    order = mj.get("submodels_draw_order") or [0] * len(subs)
    glb = Glb()
    nodes = []
    any_lod = any(s.get("has_med_lod") or s.get("has_low_lod") for s in subs)
    rig = None
    anim = mj.get("animation")
    if mj.get("animation_error"):
        r.warnings.append("GWMB: " + str(mj["animation_error"]) + ": static")
    if isinstance(anim, dict) and getattr(opts, "animations", True):
        try:
            hr = getattr(opts, "hold_roots", None) or []
            rig = gwmb_anim.Rig(anim, unit, freeze_roots=("all" in hr or model_hash in hr),
                                hold_body=getattr(opts, "hold_body", True))
            for si, sm in enumerate(subs):
                if sm.get("vertices") and len(sm.get("vertex_bones") or []) != len(sm["vertices"]):
                    raise ValueError("submodel %d has no vertex_bones" % si)
        except (ValueError, KeyError, TypeError, IndexError) as e:
            r.warnings.append("animation not converted (%s): static" % e)
            rig = None
    col_pos, col_idx, col_n = [], [], 0
    used_tex = set()
    for si, sm in enumerate(subs):
        idx = np.array(sm.get("indices") or [], np.int64)
        if idx.size < 3 or not sm.get("vertices"):
            continue
        idx = idx[: idx.size // 3 * 3].reshape(-1, 3)
        pos, nrm, has_n, uvs = read_submodel(sm)
        nv = pos.shape[0]
        if idx.max() >= nv:
            r.warnings.append("submodel %d: index out of range, skipped" % si)
            continue
        name = "sm%d" % si
        mat, uv_sources, tex_used = build_material(si, sm, textures, uvs, idx, pool, opts, r.warnings, name)
        used_tex |= tex_used
        # vertex streams
        P = gw1_to_map(pos, unit)
        attrs = {"POSITION": glb.accessor(P, minmax=True)}
        if has_n:
            N = gw1_to_map(nrm)
            ln = np.linalg.norm(N, axis=1, keepdims=True)
            if (ln > 1e-6).all():
                attrs["NORMAL"] = glb.accessor(N / ln)
        uv_acc = []
        for k, src in enumerate(uv_sources):
            a = uvs[src] if isinstance(src, int) else src
            uv_acc.append(glb.accessor(a))
            attrs["TEXCOORD_%d" % k] = uv_acc[-1]
        if len(uv_acc) >= 2:   # settings.uv1InUv4: a copy of UV1 in TEXCOORD_4 (castlemist's convention)
            for k in range(len(uv_acc), 4):
                attrs["TEXCOORD_%d" % k] = uv_acc[0]
            attrs["TEXCOORD_4"] = uv_acc[1]
        g = mat["gltf"]
        for key in ("normalTexture", "emissiveTexture"):
            if key in g:
                g[key]["index"] = glb.texture(g[key].pop("_uri"))
        bct = g["pbrMetallicRoughness"].get("baseColorTexture")
        if bct is not None:
            bct["index"] = glb.texture(bct.pop("_uri"))
        gm = glb.material(g)
        skin_node = {}
        if rig is not None:
            try:
                attrs.update(rig.vertex_attrs(glb, sm["vertex_bones"], nv))
                skin_node = {"skin": 0}
            except ValueError as e:
                r.warnings.append("animation not converted (%s): static" % e)
                rig = None   # the glb is rebuilt static below
                r.status = "retry-static"
        mesh = glb.mesh(name, attrs, glb.accessor(idx, indices=True), gm)
        nodes.append(glb.node(dict({"name": name, "mesh": mesh}, **skin_node)))
        r.materials.append(mat["entry"])
        tris0 = idx.shape[0]
        lods = [idx]
        if any_lod:
            med = np.array(sm.get("indices_med") or [], np.int64)
            low = np.array(sm.get("indices_low") or [], np.int64)
            l1 = med[: med.size // 3 * 3].reshape(-1, 3) if sm.get("has_med_lod") and med.size >= 3 else idx
            l2 = low[: low.size // 3 * 3].reshape(-1, 3) if sm.get("has_low_lod") and low.size >= 3 else l1
            for k, li in ((1, l1), (2, l2)):
                if li.max() >= nv:
                    li = lods[-1]
                lods.append(li)
                m2 = glb.mesh("%s_LOD%d" % (name, k), attrs, glb.accessor(li, indices=True), gm)
                nodes.append(glb.node(dict({"name": "%s_LOD%d" % (name, k), "mesh": m2}, **skin_node)))
        r.lod_tris[0] += tris0
        if any_lod:
            r.lod_tris[1] += min(lods[1].shape[0], tris0)
            r.lod_tris[2] += min(lods[2].shape[0], lods[1].shape[0], tris0)
        if mat["entry"]["mode"] == 0 and rig is None:
            ci = lods[-1]
            col_pos.append(P)
            col_idx.append(ci + col_n)
            col_n += P.shape[0]
    if r.status == "retry-static":
        opts2 = type("O", (), dict(vars(opts), animations=False))()
        r2 = convert_model(path, model_hash, out_root, pool, unit, opts2)
        r2.warnings = r.warnings + r2.warnings
        return r2
    if not nodes:
        r.status = "empty"
        return r
    if rig is not None:
        if glb.j.get("skins"):
            raise RuntimeError("skin already present")
        nodes.append(rig.add_to(glb))
        r.clips = [gwmb_anim.CLIP_NAME]
        r.anim_note = rig.describe
        r.collider = None
    glb.finish_root(nodes)
    glb.save(os.path.join(folder, "%d.glb" % model_hash))
    r.triangles = r.lod_tris[0]
    r.levels = 3 if any_lod else 1
    for e, o in zip(r.materials, order + [0] * len(r.materials)):
        e["renderQueueOffset"] = 0   # GW1 sort order (submodels_draw_order) kept in gw1.drawOrder only
        e["gw1"]["drawOrder"] = o
    with open(os.path.join(folder, "materials.json"), "w", encoding="utf-8") as f:
        json.dump({"castlemist": "gw1-converter", "model": model_hash, "poiyomi": "10",
                   "materials": r.materials}, f, indent=1)
    r.texture_bytes = sum(int(t[1]) for t in used_tex)
    if col_pos:
        r.collider = (np.concatenate(col_pos), np.concatenate(col_idx))
    return r


CARD_BAT_TEXTURES = {352893}   # 352893: bat sprite; the others (352864): spider


def hanging_card(mj, warns):
    """GW1 emitter-only models (no geometry in the dat; the game builds a hanging, swaying sprite):
    two crossed vertical quads, double-sided cut-out, the placement point at the top of the thread.
    The texture's thread runs from its left edge (u 0) to the creature on its right half (u 1), so
    u runs down the card; the card is 2:1 (texture aspect), sized so the creature half is ~0.5 m (bat)
    or ~0.4 m (spider) at 0.02 m per GW1 unit. Returns a GWMB-shaped model dict, or None."""
    tex = (mj.get("textures") or [None])[0]
    if not tex:
        return None
    h = int(tex["file_hash"])
    L = 50.0 if h in CARD_BAT_TEXTURES else 40.0     # GW1 units along the thread
    W = L / 2
    verts, idx = [], []
    for plane in (0, 1):
        base = len(verts)
        for y in (0.0, -L):
            for s_ in (-W / 2, W / 2):
                pos = {"x": s_, "y": y, "z": 0.0} if plane == 0 else {"x": 0.0, "y": y, "z": s_}
                nrm = {"x": 0.0, "y": 0.0, "z": -1.0} if plane == 0 else {"x": -1.0, "y": 0.0, "z": 0.0}
                verts.append({"pos": pos, "normal": nrm, "has_normal": True,
                              "texture_uv_coords": [{"x": -y / L, "y": (s_ + W / 2) / W}]})
        idx += [base, base + 2, base + 1, base + 1, base + 2, base + 3]
    warns.append("emitter-only model (no geometry in the dat): drawn as a hanging card %g x %g GW1 units "
                 "(%.1f m long at 0.02 m/unit) from its sprite %d; the size is a guess and GW1's sway animation is missing"
                 % (L, W, L * 0.02, h))
    return {"textures": [{"file_hash": h, "width": 256, "height": 128, "texture_type": 5}],
            "submodels": [{"vertices": verts, "indices": idx, "indices_med": [], "indices_low": [],
                           "has_med_lod": False, "has_low_lod": False, "texture_indices": [0],
                           "texture_uv_map_index": [0], "texture_blend_flags": [8], "pixel_shader_type": 4,
                           "should_cull": False, "force_cutout": True}],
            "submodels_draw_order": [0], "card_texture": h}


def _rel(p):
    return "../../" + p


def build_material(si, sm, textures, uvs, tris, pool, opts, warns, name):
    """Returns ({"entry": materials.json entry, "gltf": glTF material}, uv sources, used texture set).
    uv sources: per TEXCOORD_k, an int (the GW1 UV set) or an [n, 2] array (a generated set)."""
    pst = sm.get("pixel_shader_type")
    flags = list(sm.get("texture_blend_flags") or [])
    tidx = list(sm.get("texture_indices") or [])
    uvmap = list(sm.get("texture_uv_map_index") or [])
    nuv = uvs.shape[0]
    layers = []
    for j, ti in enumerate(tidx):
        if not (0 <= ti < len(textures)) or j >= len(uvmap) or not (0 <= uvmap[j] < max(nuv, 1)):
            warns.append("%s: layer %d (texture %s, uv %s) out of range, left out" % (name, j, ti, uvmap[j] if j < len(uvmap) else None))
            continue
        t = textures[ti]
        layers.append({"hash": int(t["file_hash"]), "textype": int(t.get("texture_type", 0)) & 0xFF,
                       "flag": int(flags[j]) if j < len(flags) else 0, "uv": int(uvmap[j]), "slot": j})   # slot: the mesh-local texture index the shader sees
    entry = {
        "name": name, "fileName": name, "usedByMeshes": True, "renderPreset": "Opaque", "preset": "Opaque",
        "mode": 0, "exact": True, "blend": None, "alphaCutoff": opts.alpha_cutoff, "renderQueueOffset": 0,
        "cull": "Back", "unlit": False,
        "maps": {"baseColor": None, "normal": None, "packed": None, "emissionMap": None, "emissionMask": None,
                 "emissionBaked": None, "distortion": None, "decal": None, "decalMask": None, "alphaMask": None,
                 "extras": [], "cubemaps": [], "layerConstants": []},
        "emission": None, "rim": None, "projector": None, "specularTint": None, "reflectionTint": None,
        "gw2": {}, "gw2Vectors": {}, "texTransforms": [], "warnings": [],
        "gw1": {"pixelShaderType": pst, "layers": [{k: L[k] for k in ("hash", "flag", "uv", "textype")} for L in layers],
                "conversion": None},
    }
    gl = {"name": name, "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 1.0}}
    used = set()
    uv_sources = []

    def uv_slot(src):
        for k, s in enumerate(uv_sources):
            if isinstance(s, int) and isinstance(src, int) and s == src:
                return k
        uv_sources.append(src)
        return len(uv_sources) - 1

    if not layers:
        entry["warnings"].append("no usable texture layer: plain white")
        entry["gw1"]["conversion"] = "none"
        uv_sources.append(uvs[0] if nuv else np.zeros((uvs.shape[1], 2)))
        return {"entry": entry, "gltf": gl}, uv_sources, used

    if pst in NEW_TYPES:
        base_rgba, base_ref, alpha, conv = _new_model(layers, pool, entry)
        normal = next((L for L in layers if L["textype"] == TEX_NORMALMAP), None)
        base_layer = next((L for L in layers if L["textype"] != TEX_NORMALMAP), None)
        base_uv = base_layer["uv"] if base_layer else 0
        if normal is not None and opts.normal_maps:
            rel, nb = pool.copy(normal["hash"])
            used.add((rel, nb))
            entry["maps"]["normal"] = {"file": _rel(rel), "uv": None, "fileId": normal["hash"], "source": "gw1-normalmap"}
            entry["_normal_uv"] = normal["uv"]
        elif normal is not None:
            entry["warnings"].append("GW1 normal map %d left out (--normal-maps off)" % normal["hash"])
        mod = None
    elif opts.additive and all(L["flag"] in (1, 2) for L in layers):
        return _additive(entry, gl, layers, pool, used, uv_slot, uv_sources, opts)
    else:
        if pst not in OLD_TYPES:
            entry["warnings"].append("pixel_shader_type %s unknown: drawn as an old model (as GWMB's Blender add-on)" % pst)
        base_rgba, base_ref, alpha, mod, base_uv, conv = _old_model(layers, uvs, tris, pool, entry, opts)
    entry["gw1"]["conversion"] = conv
    # base colour
    if base_ref is not None:
        rel, nb = pool.copy(base_ref)
        file_id = base_ref
    else:
        rel, nb = pool.generated(base_rgba, "BaseColor")
        file_id = None
    used.add((rel, nb))
    k = uv_slot(base_uv)
    entry["maps"]["baseColor"] = {"file": _rel(rel), "uv": k, "fileId": file_id, "source": "gw1"}
    gl["pbrMetallicRoughness"]["baseColorTexture"] = {"index": None, "texCoord": k, "_uri": _rel(rel)}
    # alpha
    mode = 0
    if alpha is not None:
        amin = float(alpha.min())
        if amin < 0.999:
            mid = float(((alpha > 0.1) & (alpha < 0.9)).mean())
            mode = 1 if (mid < opts.fade_mid_fraction or opts.force_cutout or sm.get("force_cutout")) else 2
    entry["mode"] = mode
    entry["preset"] = entry["renderPreset"] = ("Opaque", "Cutout", "Fade")[mode]
    if mode:
        entry["cull"] = "Off"   # GWMB draws alpha layers two-sided in Blender; the file's no-cull bit is not exported
        gl["alphaMode"] = "MASK" if mode == 1 else "BLEND"
        if mode == 1:
            gl["alphaCutoff"] = opts.alpha_cutoff
        gl["doubleSided"] = True
    cull = sm.get("should_cull")
    if isinstance(cull, bool):   # a future GWMB field: the file's own cull bit
        entry["cull"] = "Back" if cull else "Off"
        gl["doubleSided"] = not cull
    # mod
    if mod is not None:
        src, ref, arr, use = mod
        if ref is not None:
            rel, nb = pool.copy(ref)
        else:
            rel, nb = pool.generated(arr, "x-mod", alpha=False)
        used.add((rel, nb))
        k = uv_slot(src)
        entry["maps"]["extras"].append({"file": _rel(rel), "uv": k, "fileId": ref, "source": "gw1-layers",
                                        "role": "mod", "use": "detail-multiply2x"})
    pk = entry.pop("_packed", None)
    if pk is not None:
        rel, nb = pool.generated(pk, "Packed")
        used.add((rel, nb))
        entry["maps"]["packed"] = {"file": _rel(rel), "uv": uv_slot(base_uv), "fileId": None, "source": "packed",
                                   "sources": {"metal": "none", "smooth": "gw1-shine-weight", "reflection": "gw1-shine-weight",
                                               "specular": "gw1-shine-weight"}}
    # generated normal map (GW1 old models have none): from the base colour, on its UV set
    gn = float(getattr(opts, "generate_normals", 0) or 0)
    if gn > 0 and entry["maps"]["normal"] is None and mode in (0, 1) and not sm.get("force_cutout"):
        src = pool.array(base_ref) if base_ref is not None else base_rgba
        h_, w_ = src.shape[:2]
        if max(h_, w_) > 1024:
            f = 1024.0 / max(h_, w_)
            im = Image.fromarray((np.clip(src, 0, 1) * 255 + 0.5).astype(np.uint8))
            src = np.asarray(im.resize((max(1, int(w_ * f)), max(1, int(h_ * f))), Image.LANCZOS), np.float32) / 255.0
        nm = gwmb_normals.normal_map(src, gn, max(src.shape[:2]) / 8.0, wrap=True)
        rel, nb = pool.generated(np.concatenate([nm, np.ones(nm.shape[:2] + (1,), np.float32)], -1), "Normal", alpha=False)
        used.add((rel, nb))
        entry["maps"]["normal"] = {"file": _rel(rel), "uv": None, "fileId": None,
                                   "source": "generated from the base colour (luminance high-pass, Sobel x %g, OpenGL Y+)" % gn}
        entry["_normal_uv"] = base_uv
    em = entry.pop("_emission", None)
    if em is not None:
        rel, nb = pool.generated(em, "Emission", alpha=False)
        used.add((rel, nb))
        entry["maps"]["emissionMap"] = {"file": _rel(rel), "uv": uv_slot(base_uv), "fileId": None, "source": "gw1-additive-layers"}
        entry["emission"] = {"color": [1.0, 1.0, 1.0], "strength": 1.0}
        gl["emissiveFactor"] = [1.0, 1.0, 1.0]
        gl["emissiveTexture"] = {"index": None, "texCoord": entry["maps"]["emissionMap"]["uv"], "_uri": _rel(rel)}
    if entry["maps"]["normal"] is not None:
        entry["maps"]["normal"]["uv"] = uv_slot(entry.pop("_normal_uv"))
        gl["normalTexture"] = {"index": None, "texCoord": entry["maps"]["normal"]["uv"], "_uri": entry["maps"]["normal"]["file"]}
    return {"entry": entry, "gltf": gl}, uv_sources, used


def _additive(entry, gl, layers, pool, used, uv_slot, uv_sources, opts):
    """Every layer flag 1 / 2 (single-layer glows, flames, light shafts, halos on black or alpha-faded
    cards): drawn additively (Poiyomi / castlemist mode 4, One One, unlit), the colour premultiplied by
    the texture alpha. GWMB draws them alpha-blended at 2x; GW1's own frame-buffer blend for them is
    not in the export (UNPROVEN, README 'Materials')."""
    L0 = layers[0]
    img = pool.array(L0["hash"])
    out = img.copy()
    if L0["flag"] == 2 or float(img[..., 3].min()) < 0.999:
        out[..., :3] = img[..., :3] * img[..., 3:4]
    for L in layers[1:]:
        if L["uv"] == L0["uv"]:
            s_ = pool.array(L["hash"])
            if s_.shape != out.shape:
                u, v = texel_grid((out.shape[1], out.shape[0]))
                s_ = sample(s_, u, v)
            out[..., :3] = np.clip(out[..., :3] * s_[..., :3] * 2.0, 0, 1)
        else:
            entry["warnings"].append("additive effect layer %d on another UV set left out" % L["hash"])
    out[..., 3] = 1.0
    rel, nb = pool.generated(out, "BaseColor", alpha=False)
    used.add((rel, nb))
    k = uv_slot(L0["uv"])
    entry["maps"]["baseColor"] = {"file": _rel(rel), "uv": k, "fileId": None, "source": "gw1-additive"}
    entry.update({"mode": 4, "preset": "Additive", "renderPreset": "Additive", "unlit": True, "cull": "Off"})
    entry["gw1"]["conversion"] = "additive effect: colour x alpha, One One, unlit"
    gl["pbrMetallicRoughness"]["baseColorTexture"] = {"index": None, "texCoord": k, "_uri": _rel(rel)}
    gl["alphaMode"] = "BLEND"
    gl["doubleSided"] = True
    gl["extensions"] = {"KHR_materials_unlit": {}}
    return {"entry": entry, "gltf": gl}, uv_sources, used


def _new_model(layers, pool, entry):
    """NewModelPixelShader: the first non-normal-map layer only (alpha 1 for flag 0)."""
    base = next((L for L in layers if L["textype"] != TEX_NORMALMAP), None)
    if base is None:
        entry["warnings"].append("new model with only normal maps: white")
        return np.ones((4, 4, 4), np.float32), None, None, "new-model: none"
    extra = [L for L in layers if L is not base and L["textype"] != TEX_NORMALMAP]
    if extra:
        entry["warnings"].append("new model: %d more colour layer(s) left out, as GWMB's NewModelPixelShader does" % len(extra))
    img = pool.array(base["hash"])
    alpha = None if base["flag"] == 0 else img[..., 3]
    return None, base["hash"], alpha, "new-model: first colour layer"


def _old_model(layers, uvs, tris, pool, entry, opts):
    """OldModelPixelShader split into base (the layers on layer 0's UV set, combined per texel) and
    one mod (the multiply layers on the other UV sets: their product / 2, combined per texel when
    they share one UV set, else baked into the UV space of the least-overlapping of their sets)."""
    base_uv = layers[0]["uv"]
    B = [L for L in layers if L["uv"] == base_uv]
    M = [L for L in layers if L["uv"] != base_uv]
    notes = []
    # The vertex-lighting stand-in: the first layer comes out as its own texture.
    init = 1.0 / mult_of(layers[0]["flag"], -1) if is_multiply(layers[0]["flag"], layers[0]["slot"]) else 0.0
    # ---- base, per texel on the largest base texture
    imgs = [pool.array(L["hash"]) for L in B]
    if len(B) == 1 and init * mult_of(B[0]["flag"], -1) == 1.0 and is_multiply(B[0]["flag"], B[0]["slot"]):
        base_ref = B[0]["hash"]
        img = imgs[0]
        _, a, _ = run_old_chain([B[0]], [img], init)
        alpha = a
        base_rgba = None
    else:
        h = max(i.shape[0] for i in imgs)
        w = max(i.shape[1] for i in imgs)
        u, v = texel_grid((w, h))
        samples = []
        for L in layers:
            if L["uv"] == base_uv:
                im = pool.array(L["hash"])
                samples.append(im if im.shape[:2] == (h, w) else sample(im, u, v).astype(np.float32))
            else:
                samples.append(None)
        rgb, a, _ = run_old_chain(layers, samples, init)
        adds = [i for i, L in enumerate(layers) if L["uv"] == base_uv and L["flag"] in (3, 5) and i > 0]
        if adds and opts.additive_layers in ("reflection", "emission"):
            dark = [None if i in adds else smp for i, smp in enumerate(samples)]
            rgb0, _, _ = run_old_chain(layers, dark, init)
            first = adds[0]
            if opts.additive_layers == "emission":
                # the added light as an emission map, the base colour the chain without it
                emis = np.clip(rgb - rgb0, 0, 1)
                if float(emis.max()) > 1.0 / 255:
                    entry["_emission"] = np.concatenate([emis, np.ones_like(a)[..., None]], -1)
                    rgb = rgb0
                    notes.append("emission: additive layers %s split out of the base" % [layers[i]["hash"] for i in adds])
            else:
                # GW1's flag-3/5 layers add a shared shine texture weighted by the colour's alpha (a gloss
                # mask; weight 1 after a DXT1 layer): drawn as Unity specular / reflection with that mask
                pre = [smp if i < first else None for i, smp in enumerate(samples)]
                _, _, ca = run_old_chain(layers[:first], pre[:first], init)
                prev_dxt1 = layers[first - 1]["textype"] == 1
                m = np.ones_like(ca) if prev_dxt1 else ca
                m = np.clip(m * opts.gloss, 0, 1)
                entry["_packed"] = np.stack([np.zeros_like(m), m, m, m], -1)
                rgb = rgb0
                notes.append("reflection: additive shine layers %s as the packed smoothness / specular mask x %.2f"
                             % ([layers[i]["hash"] for i in adds], opts.gloss))
        base_rgba = np.concatenate([rgb, a[..., None]], -1)
        base_ref = None
        alpha = a
        notes.append("base: %d layers on UV %d combined per texel" % (len(B), base_uv))
    # ---- mod
    mod = None
    if M:
        prev = {id(L): (layers[i - 1]["flag"] if i else -1) for i, L in enumerate(layers)}
        bad = [L for L in M if not is_multiply(L["flag"], L["slot"])]
        if bad:
            entry["warnings"].append("layers %s on other UV sets are not multiplies (flags %s): drawn as multiplies (approximation)"
                                     % ([L["hash"] for L in bad], [L["flag"] for L in bad]))
        if alpha is not None and float(alpha.min()) < 0.999:
            adds = [L for L in M if L["flag"] in (1, 2, 4, 5, 8) or (L["flag"] in (3, 6, 7) and float(pool.array(L["hash"])[..., 3].min()) < 1)]
            if adds:
                entry["warnings"].append("alpha of layers %s on other UV sets left out" % [L["hash"] for L in adds])

        def factor(L, s):
            f = s[..., :3] * mult_of(L["flag"], prev[id(L)])
            if L["flag"] == 8:
                f = np.where((s[..., 3:4] == 0), 1.0, f)
            return f

        sets = sorted(set(L["uv"] for L in M))
        if len(sets) == 1:
            if len(M) == 1 and mult_of(M[0]["flag"], prev[id(M[0])]) == 2.0 and M[0]["flag"] != 8:
                mod = (sets[0], M[0]["hash"], None, "direct")
                notes.append("mod: layer %d on UV %d as is (x2 multiply)" % (M[0]["hash"], sets[0]))
            else:
                ims = [pool.array(L["hash"]) for L in M]
                h = max(i.shape[0] for i in ims)
                w = max(i.shape[1] for i in ims)
                u, v = texel_grid((w, h))
                prod = np.ones((h, w, 3), np.float32)
                for L, im in zip(M, ims):
                    s = im if im.shape[:2] == (h, w) else sample(im, u, v)
                    prod = prod * factor(L, s)
                mod = (sets[0], None, np.clip(prod / 2.0, 0, 1), "combined")
                notes.append("mod: %d layers on UV %d combined per texel" % (len(M), sets[0]))
        else:
            best = None
            for s_ in sets:
                ov, cov, lo, span = uv_set_quality(uvs[s_], tris)
                key = (round(ov, 2) > 1.05, ov, -cov)
                if best is None or key < best[0]:
                    best = (key, s_, ov, lo, span)
            _, bs, ov, lo, span = best
            nuv = ((uvs[bs] - lo) / span)
            # texel density: each layer's texture size times its UV extent over the bake set's
            area_b = _tri_area(nuv, tris)
            need = 64
            for L in M:
                im = pool.array(L["hash"])
                ratio = math.sqrt(max(_tri_area(uvs[L["uv"]], tris), 1e-12) / max(area_b, 1e-12))
                need = max(need, ratio * max(im.shape[:2]))
            res = pow2(need, 64, opts.max_bake)
            ids = dilate_ids(raster_ids(nuv, tris, (res, res)), 6)
            ys, xs, t, wa, wb, wc = barycentric(nuv, tris, ids, (res, res))
            prod = np.ones((ys.size, 3), np.float32)
            for L in M:
                uvL = uvs[L["uv"]]
                U = uvL[tris[t, 0]] * wa[:, None] + uvL[tris[t, 1]] * wb[:, None] + uvL[tris[t, 2]] * wc[:, None]
                s = sample(pool.array(L["hash"]), U[:, 0], U[:, 1])
                prod = prod * factor(L, s)
            out = np.ones((res, res, 3), np.float32) * 0.5
            out[ys, xs] = np.clip(prod / 2.0, 0, 1)
            mod = (nuv, None, out, "baked")
            msg = ("mod: %d layers on UV sets %s baked at %d x %d into UV %d's space (overlap %.2f)"
                   % (len(M), sets, res, res, bs, ov))
            notes.append(msg)
            if ov > 1.05:
                entry["warnings"].append(msg + ": that UV set overlaps itself, so overlapping parts share one bake")
            if need > opts.max_bake:
                entry["warnings"].append("mod bake wanted %d texels, capped at %d: the tiling detail layers are softer than in GW1" % (int(need), opts.max_bake))
        src, ref, arr, kind = mod
        mod = (src, ref, arr, kind)
    return base_rgba, base_ref, alpha, mod, base_uv, "; ".join(notes) or "base layer as is"


def _tri_area(uv, tris):
    a = uv[tris]
    return 0.5 * np.abs((a[:, 1, 0] - a[:, 0, 0]) * (a[:, 2, 1] - a[:, 0, 1]) -
                        (a[:, 2, 0] - a[:, 0, 0]) * (a[:, 1, 1] - a[:, 0, 1])).sum()
