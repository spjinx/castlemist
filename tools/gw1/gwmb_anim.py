"""GW1 prop animation (GWMB model JSON "animation" + submodels[].vertex_bones) -> a glTF skin and one
looping clip.

GWMB exports its own skinning matrices (AnimationEvaluator::ComputeSkinningFromHierarchy, row-vector
v' = v M, GWMB frame) sampled at 30 per second over the model viewer's default loop, and per vertex
the one matrix it skins with (weight 1). Here each output matrix S becomes one joint: its rest pose
T(B) (B = the bone's base position, map space), inverse bind T(-B), and per frame the world
transform J = S_map T(B), so J x IBM = S_map exactly. The joints hang flat under one "Armature"
root node (no hierarchy is needed to replay world matrices)."""
import numpy as np

CLIP_NAME = "gw1loop"
C_T = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float)   # GWMB frame -> map space (x, z, -y)


def _quat(m):
    t = m[0, 0] + m[1, 1] + m[2, 2]
    if t > 0:
        s = np.sqrt(t + 1.0) * 2
        q = [(m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s, 0.25 * s]
    elif m[0, 0] > m[1, 1] and m[0, 0] > m[2, 2]:
        s = np.sqrt(1.0 + m[0, 0] - m[1, 1] - m[2, 2]) * 2
        q = [0.25 * s, (m[0, 1] + m[1, 0]) / s, (m[0, 2] + m[2, 0]) / s, (m[2, 1] - m[1, 2]) / s]
    elif m[1, 1] > m[2, 2]:
        s = np.sqrt(1.0 + m[1, 1] - m[0, 0] - m[2, 2]) * 2
        q = [(m[0, 1] + m[1, 0]) / s, 0.25 * s, (m[1, 2] + m[2, 1]) / s, (m[0, 2] - m[2, 0]) / s]
    else:
        s = np.sqrt(1.0 + m[2, 2] - m[0, 0] - m[1, 1]) * 2
        q = [(m[0, 2] + m[2, 0]) / s, (m[1, 2] + m[2, 1]) / s, 0.25 * s, (m[1, 0] - m[0, 1]) / s]
    q = np.array(q)
    return q / np.linalg.norm(q)


class Rig:
    """The joints, frames and clip of one animated GW1 model, in map space x unit."""

    def __init__(self, anim, unit, freeze_roots=False, hold_body=True):
        """hold_body (default): the body bones (body_bones) are held at their bind pose and the skinning
        re-evaluated (gwmb_skinning); freeze_roots: also every root bone (--hold-roots); neither: GWMB's
        exported matrices as they are."""
        self.unit = unit
        self.freeze_roots = freeze_roots
        nout = int(anim["output_bone_count"])
        frames = anim["skinning_frames"]
        if len(frames) < 2:
            raise ValueError("fewer than 2 frames")
        M = np.array(frames, float)
        if M.shape[1] != nout * 16:
            raise ValueError("skinning frame has %d floats, %d output bones" % (M.shape[1], nout))
        M = M.reshape(len(frames), nout, 4, 4)
        self.held = body_bones(anim) if hold_body else []
        if freeze_roots or self.held:
            M = gwmb_skinning(anim, freeze_roots, self.held)
        S = np.transpose(M, (0, 1, 3, 2))            # column-vector: v' = S v
        L = np.einsum("ij,fbjk,lk->fbil", C_T, S[:, :, :3, :3], C_T)
        t = np.einsum("ij,fbj->fbi", C_T, S[:, :, :3, 3]) * unit
        # bind points: the bone base positions, by output index
        base = np.zeros((nout, 3))
        for b in anim["bones"]:
            o = b.get("output", -1)
            if isinstance(o, int) and 0 <= o < nout:
                base[o] = (C_T @ np.array(b["base_position"], float)) * unit
        self.base = base
        # J = S_map T(B): linear L, translation L B + t
        self.trans = np.einsum("fbij,bj->fbi", L, base) + t
        dev = np.abs(np.einsum("fbij,fbkj->fbik", L, L) - np.eye(3)).max()
        if dev > 1e-3:
            raise ValueError("skinning matrices are not rotations (max deviation %.3g)" % dev)
        if float(np.abs(M - M[:1]).max()) < 0.05:
            raise ValueError("the clip has no keyframe motion%s" % (
                " once its root bones are held (only root motion)" if freeze_roots else " (GWMB parses one key per track)"))
        self.rot = np.array([[_quat(L[f, b]) for b in range(nout)] for f in range(L.shape[0])])
        for b in range(nout):                         # keep consecutive quaternions in one hemisphere
            for f in range(1, L.shape[0]):
                if np.dot(self.rot[f, b], self.rot[f - 1, b]) < 0:
                    self.rot[f, b] = -self.rot[f, b]
        fps = float(anim.get("frame_rate", 30.0))
        self.times = np.arange(L.shape[0]) / fps
        self.nout = nout
        self.joint_nodes = None
        self.skin = None
        lp = anim.get("default_loop") or {}
        ups = float(anim.get("time_units_per_second", 100000.0))
        self.describe = ("roots held, " if freeze_roots else "") + ("body bones %s held, " % self.held if self.held else "") + "%s, %.2f s (GW1 time %g..%g at %g units/s), %d bones" % (
            lp.get("reason", "loop"), self.times[-1], lp.get("start", 0), lp.get("end", 0), ups, nout)
        # How far the clip moves anything (for the 'does it move' check)
        self.motion = float(np.abs(self.trans - self.trans[:1]).max())

    def add_to(self, glb):
        """Joint nodes + the skin; returns the root node index (add it under GW2_MapToGltf)."""
        joints = []
        for b in range(self.nout):
            joints.append(glb.node({"name": "bone_%d" % b, "translation": [float(x) for x in self.base[b]]}))
        root = glb.node({"name": "Armature", "children": joints})
        ibm = np.zeros((self.nout + 1, 16), np.float32)
        ibm[0] = np.eye(4).T.reshape(-1)
        for b in range(self.nout):
            m = np.eye(4)
            m[:3, 3] = -self.base[b]
            ibm[b + 1] = m.T.reshape(-1)
        acc = glb.accessor(ibm.reshape(-1, 16).astype(np.float32).reshape(-1, 16), mat4=True)
        glb.j.setdefault("skins", []).append({"name": "gw1", "joints": [root] + joints, "inverseBindMatrices": acc,
                                              "skeleton": root})
        self.joint_nodes = joints
        self.skin = len(glb.j["skins"]) - 1
        # the clip
        tacc = glb.accessor(self.times.astype(np.float32), minmax=True)
        samplers, channels = [], []
        for b, node in enumerate(joints):
            for path, vals in (("translation", self.trans[:, b]), ("rotation", self.rot[:, b])):
                samplers.append({"input": tacc, "output": glb.accessor(vals.astype(np.float32)), "interpolation": "LINEAR"})
                channels.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path}})
        glb.j.setdefault("animations", []).append({"name": CLIP_NAME, "samplers": samplers, "channels": channels,
                                                   "extras": {"gw1RootsFrozen": bool(self.freeze_roots),
                                                              "gw1HeldBones": [int(x) for x in self.held]}})
        return root

    def vertex_attrs(self, glb, vertex_bones, n):
        vb = np.asarray(vertex_bones, np.int64)
        if vb.size != n:
            raise ValueError("vertex_bones has %d entries for %d vertices" % (vb.size, n))
        if vb.size and (vb.min() < 0 or vb.max() >= self.nout):
            raise ValueError("vertex bone %d out of range (%d output bones)" % (vb.max(), self.nout))
        j = np.zeros((n, 4), np.uint16)
        j[:, 0] = vb + 1                      # joint 0 is the Armature root
        w = np.zeros((n, 4), np.float32)
        w[:, 0] = 1.0
        return {"JOINTS_0": glb.accessor_u16(j), "WEIGHTS_0": glb.accessor(w)}


# ------------------------------------------------------------------ GWMB's evaluator, re-done
def _qmul(a, b):
    """VLEDecoder::QuaternionMultiply (x, y, z, w)."""
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return np.array([aw * bx + ax * bw + ay * bz - az * by,
                     aw * by - ax * bz + ay * bw + az * bx,
                     aw * bz + ax * by - ay * bx + az * bw,
                     aw * bw - ax * bx - ay * by - az * bz])


def _qrot(q, p):
    """VLEDecoder::QuaternionRotatePoint: q p q^-1."""
    r = _qmul(_qmul(q, np.array([p[0], p[1], p[2], 0.0])), np.array([-q[0], -q[1], -q[2], q[3]]))
    return r[:3]


def _qmat(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def _key(keys, t, rot):
    """AnimationEvaluator::FindKeyframe + InterpolateVec3 / InterpolateQuat (nlerp, shorter path)."""
    if not keys:
        return np.array([0.0, 0.0, 0.0, 1.0]) if rot else np.zeros(3)
    if len(keys) == 1 or t <= keys[0][0]:
        return np.array(keys[0][1:], float)
    if t >= keys[-1][0]:
        return np.array(keys[-1][1:], float)
    lo, hi = 0, len(keys) - 1
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if keys[mid][0] <= t:
            lo = mid
        else:
            hi = mid
    t1, t2 = keys[lo][0], keys[lo + 1][0]
    f = (t - t1) / (t2 - t1) if t2 > t1 else 0.0
    a, b = np.array(keys[lo][1:], float), np.array(keys[lo + 1][1:], float)
    if not rot:
        return a + f * (b - a)
    if np.dot(a, b) < 0:
        b = -b
    r = (1 - f) * a + f * b
    return r / np.linalg.norm(r)


def roots_of(anim):
    """Bones GWMB evaluates as roots: parent -1, or a forward / out-of-range parent."""
    out = []
    for i, b in enumerate(anim["bones"]):
        p = b.get("parent", -1)
        if p is None or p < 0 or p >= i:
            out.append(i)
    return out


def body_bones(anim):
    """Bones that carry a prop's static body: base position at the origin, no keyframe motion of their own
    (at most one key, identity rotation, zero offset), yet parented under an animated bone by GWMB's
    hierarchy inference (the lighthouse tower under its spinning beam, the windmill's base under its
    sails). Held at their bind pose instead of inheriting that motion."""
    out = []
    for i, b in enumerate(anim["bones"]):
        p = b.get("parent", -1)
        if p is None or p < 0 or p >= i:
            continue
        if np.abs(np.array(b["base_position"], float)).max() > 1e-3:
            continue
        pk, rk = b["position_keys"], b["rotation_keys_xyzw"]
        if len(pk) > 1 or len(rk) > 1:
            continue
        if pk and np.abs(np.array(pk[0][1:], float)).max() > 1e-4:
            continue
        if rk and abs(abs(rk[0][4]) - 1.0) > 1e-4:
            continue
        out.append(i)
    return out


def gwmb_skinning(anim, freeze_roots, hold=()):
    """AnimationEvaluator::ComputeSkinningFromHierarchy (animation bind positions) re-done on the exported
    raw keys, at the export's sample times, GWMB frame, row-vector matrices [frames, outputs, 4, 4].
    freeze_roots: every root bone held at its bind transform (base position, no rotation), the children
    animating relative to it."""
    bones = anim["bones"]
    n = len(bones)
    nout = int(anim["output_bone_count"])
    F = len(anim["skinning_frames"])
    t0, t1 = anim["frame_times"]
    base = [np.array(b["base_position"], float) for b in bones]
    par = [b.get("parent", -1) for b in bones]
    roots = set(roots_of(anim))
    hold = set(hold)
    off = []
    for i in range(n):
        p = par[i]
        off.append(base[i] - base[p] if (p is not None and 0 <= p < n) else base[i])
    out = np.tile(np.eye(4), (F, nout, 1, 1))
    for f in range(F):
        t = t0 + (t1 - t0) * f / (F - 1)
        wp, wr = [None] * n, [None] * n
        for i in range(n):
            lp = _key(bones[i]["position_keys"], t, False)
            lr = _key(bones[i]["rotation_keys_xyzw"], t, True)
            if i in hold:
                wp[i], wr[i] = base[i].copy(), np.array([0.0, 0.0, 0.0, 1.0])
            elif i in roots:
                if freeze_roots:
                    wp[i], wr[i] = base[i].copy(), np.array([0.0, 0.0, 0.0, 1.0])
                else:
                    wp[i], wr[i] = base[i] + lp, lr
            else:
                p = par[i]
                wp[i] = wp[p] + _qrot(wr[p], off[i] + lp)
                wr[i] = _qmul(wr[p], lr)
            o = bones[i].get("output", i)
            if isinstance(o, int) and 0 <= o < nout:
                R = _qmat(wr[i])
                m = np.eye(4)
                m[:3, :3] = R.T                      # row-vector: v' = v M
                m[3, :3] = wp[i] - R @ base[i]
                out[f, o] = m
    return out
