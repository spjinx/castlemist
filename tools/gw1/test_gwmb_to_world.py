#!/usr/bin/env python
"""Tests for tools/gw1/gwmb_to_world.py.

    python tools/gw1/test_gwmb_to_world.py [<gwmbFolder> ...] [--out <dir>] [--quick]

Always runs the unit checks (prop rotation vs GWMB's own matrix on upright props, quaternion round
trip, the terrain PRNG). For each GWMB export folder given, converts it into <out>/<folder name>
(default: a temporary folder), checks the terrain layer port against a v8 export's own atlas UVs,
and runs tools/world/validate_manifest.py on the result; prints OK / FAIL lines, exits 1 on a failure.
--quick bakes the terrain at 128 texels per chunk.
"""
import json
import math
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gwmb_terrain as gt      # noqa: E402
import gwmb_to_world as w      # noqa: E402

FAILS = []


def check(name, ok, detail=""):
    print(("OK   " if ok else "FAIL ") + name + (": " + detail if detail else ""))
    if not ok:
        FAILS.append(name)


def unit_tests():
    # GWMB draws a prop with rows (model_right, model_up, model_look) in its frame; for an upright prop
    # prop_rotation must be that matrix taken to map space.
    C = np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0]], float)   # file/map -> GWMB frame
    worst = 0.0
    for deg in range(0, 360, 15):
        t = math.radians(deg)
        v2 = np.array([0.0, 1.0, 0.0])
        v3 = np.array([math.sin(t), 0.0, math.cos(t)])
        v1 = np.cross(v3, v2)       # XMVector3Cross(v3, v2) (DirectXMath's cross is the usual formula)
        p = {"model_right": dict(zip("xyz", (-v1[0], -v1[1], v1[2]))), "model_up": dict(zip("xyz", v2)),
             "model_look": dict(zip("xyz", (-v3[0], -v3[1], v3[2])))}
        Rg = np.stack([w.v3(p["model_right"]), w.v3(p["model_up"]), w.v3(p["model_look"])])
        want = C.T @ Rg @ C
        got = w.prop_rotation(p)
        worst = max(worst, float(np.abs(got - want).max()))
    check("prop rotation = GWMB's matrix on upright props", worst < 1e-9, "max err %.2g" % worst)
    rng = np.random.default_rng(1)
    worst = 0.0
    for _ in range(200):
        q = rng.normal(size=4)
        q /= np.linalg.norm(q)
        x, y, z, ww = q
        R = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * ww), 2 * (x * z + y * ww)],
                      [2 * (x * y + z * ww), 1 - 2 * (x * x + z * z), 2 * (y * z - x * ww)],
                      [2 * (x * z - y * ww), 2 * (y * z + x * ww), 1 - 2 * (x * x + y * y)]])
        q2 = w.quat_from_matrix(R)
        worst = max(worst, min(np.abs(q2 - q).max(), np.abs(q2 + q).max()))
    check("quaternion round trip", worst < 1e-9, "max err %.2g" % worst)
    v, s = gt.prng_next(0)
    check("terrain PRNG seed 0", v == 123459876)


def read_glb(path):
    import struct
    b = open(path, "rb").read()
    jl = struct.unpack_from("<I", b, 12)[0]
    j = json.loads(b[20:20 + jl])
    bin_ = b[20 + jl + 8:]
    ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
    dt = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}

    def acc(i):
        a = j["accessors"][i]
        v = j["bufferViews"][a["bufferView"]]
        n = ncomp[a["type"]]
        arr = np.frombuffer(bin_, dt[a["componentType"]], a["count"] * n, v.get("byteOffset", 0) + a.get("byteOffset", 0))
        return arr.reshape(a["count"], n) if n > 1 else arr
    return j, acc


def check_animation(src, dst, unit):
    """Every animated model: GWMB's sampled skinning matrices applied in GW1 space, then the static vertex
    mapping, against the glb's skin (joint TRS x inverse bind) at every sample; max vertex error, map units."""
    man = json.load(open(os.path.join(dst, "manifest.json"), encoding="utf-8"))
    C = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float)
    for mod in man["models"]:
        if not mod.get("clips"):
            continue
        h = mod["fileId"]
        mj = json.load(open(os.path.join(src, "model_0x%X_gwmb.json" % h), encoding="utf-8"))
        an = mj["animation"]
        F = np.array(an["skinning_frames"], float).reshape(len(an["skinning_frames"]), -1, 4, 4)
        j, acc = read_glb(os.path.join(dst, mod["glb"]))
        import gwmb_anim
        if np.abs(gwmb_anim.gwmb_skinning(an, False) - F).max() > 0.1:
            check("GWMB's skinning re-evaluated from the raw keys, model %d" % h, False)
        ex = j["animations"][0].get("extras") or {}
        frozen = ex.get("gw1RootsFrozen", False) or bool(ex.get("gw1HeldBones"))
        if frozen:   # compare against GWMB's evaluation with the same bones held
            F = gwmb_anim.gwmb_skinning(an, ex.get("gw1RootsFrozen", False), ex.get("gw1HeldBones") or [])
        skin = j["skins"][0]
        ibm = acc(skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
        anim = j["animations"][0]
        tr, ro = {}, {}
        for ch in anim["channels"]:
            out = acc(anim["samplers"][ch["sampler"]]["output"])
            (tr if ch["target"]["path"] == "translation" else ro)[ch["target"]["node"]] = out
        worst = 0.0
        node_mesh = {n["name"]: n for n in j["nodes"] if "mesh" in n}
        for si, sm in enumerate(mj["submodels"]):
            n = node_mesh.get("sm%d" % si)
            if n is None or not sm.get("vertices"):
                continue
            prim = j["meshes"][n["mesh"]]["primitives"][0]
            P = acc(prim["attributes"]["POSITION"]).astype(float)
            J0 = acc(prim["attributes"]["JOINTS_0"])[:, 0].astype(int)
            V = np.array([[v["pos"]["x"], v["pos"]["y"], v["pos"]["z"]] for v in sm["vertices"]], float)
            vb = np.array(sm["vertex_bones"], int)
            for f in range(0, F.shape[0], max(1, F.shape[0] // 7)):
                # GWMB: v' = v M (row vector), then the static mapping (x, z, -y) x unit
                want = (np.c_[V, np.ones(len(V))][:, None, :] @ F[f, vb])[:, 0, :3] @ C.T * unit
                got = np.zeros_like(P)
                for jj in np.unique(J0):
                    node = skin["joints"][jj]
                    m = np.eye(4)
                    if node in tr:
                        x, y, z, w = ro[node][f]
                        m[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
                        m[:3, 3] = tr[node][f]
                    sel = J0 == jj
                    got[sel] = (np.c_[P[sel], np.ones(sel.sum())] @ (m @ ibm[jj]).T)[:, :3]
                worst = max(worst, float(np.abs(got - want).max()))
        check("skinned glb = GWMB's skinning%s, model %d (%d frames)" % (" (bones held %s)" % (ex.get("gw1HeldBones"),) if frozen else "", h, F.shape[0]), worst < 0.05,
              "max vertex error %.2g map units" % worst)


def run_folder(src, out, quick):
    name = os.path.basename(os.path.normpath(src))
    dst = os.path.join(out, name)
    cmd = [sys.executable, os.path.join(HERE, "gwmb_to_world.py"), src, dst]
    if quick:
        cmd += ["--texels-per-chunk", "128", "--cell-texels-per-chunk", "32"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    check("convert " + name, r.returncode == 0, (r.stdout + r.stderr).strip().splitlines()[-1] if (r.stdout + r.stderr).strip() else "")
    if r.returncode != 0:
        print(r.stdout[-2000:], r.stderr[-2000:])
        return
    # terrain port vs the v8 export's own atlas UVs (non-neutral layers must match exactly)
    mp = [f for f in os.listdir(src) if f.startswith("map_") and f.endswith(".json")]
    with open(os.path.join(src, mp[0]), encoding="utf-8") as f:
        mj = json.load(f)
    if mj["terrain"]["vertices"] and "uv_coord0" in mj["terrain"]["vertices"][0]:
        g = gt.TerrainGrid(mj, [])
        slot, quad, rot = g.quad_layers()
        bad = 0
        verts = mj["terrain"]["vertices"]
        for qi in range(0, len(verts) // 4, 7):
            vs = verts[4 * qi:4 * qi + 4]
            gx = int(round((vs[0]["pos"]["x"] - g.min_x) / g.dx))
            gz = int(round((vs[2]["pos"]["z"] - g.min_z) / g.dz))
            if gz < g.r0:
                continue
            for c, vv in enumerate(vs):
                for k in range(3):
                    if slot[k, gz, gx] == 0:
                        continue
                    u, t = gt.corner_uv(int(slot[k, gz, gx]), int(quad[k, gz, gx]), bool(rot[k, gz, gx]), c)
                    e = vv["uv_coord%d" % k]
                    if abs(e["x"] - u) > 1e-5 or abs(e["y"] - t) > 1e-5:
                        bad += 1
        check("terrain layers = GWMB's atlas UVs (%s)" % name, bad == 0, "%d mismatching corners" % bad)
    man = json.load(open(os.path.join(dst, "manifest.json"), encoding="utf-8"))
    check_animation(src, dst, man["frame"]["units"].get("gw1Unit", 0.02 / 0.0254))
    v = subprocess.run([sys.executable, "-I", os.path.join(HERE, "..", "world", "validate_manifest.py"), dst, "--plan",
                        "--mode", "terrain"], capture_output=True, text=True)
    lines = v.stdout.strip().splitlines()
    check("validate_manifest " + name, v.returncode == 0, "; ".join(lines[:3]))


def main(argv):
    args = argv[1:]
    out = None
    quick = "--quick" in args
    args = [a for a in args if a != "--quick"]
    if "--out" in args:
        i = args.index("--out")
        out = args[i + 1]
        del args[i:i + 2]
    unit_tests()
    if args:
        out = out or tempfile.mkdtemp(prefix="gw1_world_test_")
        for src in args:
            run_folder(src, out, quick)
    print("FAILED: " + ", ".join(FAILS) if FAILS else "ALL OK")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
