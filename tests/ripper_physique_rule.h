#pragma once
/// @file
/// @brief The game's bone scale rule as the bone viewer plays it (ui/shell_bone_play.cpp,
///        bone_scale_pose), written out again for the tests: column vectors, on any pose of the
///        skeleton. In a bone's own frame: size, then turn (x, y, z, degrees), then move. The
///        turn, the move and the `carried` part of the size go on to the child bones; the part
///        a record keeps to its bone (flag 1) is undone for them.
///
///        ripper::apply_physique bakes the same rule into a model. Nothing here is taken from it.

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/clip_rebase.h"

namespace castlemist::test_ripper::rule {

/// v' = m * v + t.
struct Xform {
    double m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    double t[3] = {0, 0, 0};
};

inline Xform operator*(const Xform& a, const Xform& b) {  // b first
    Xform o;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) o.m[r * 3 + c] = a.m[r * 3] * b.m[c] + a.m[r * 3 + 1] * b.m[3 + c] + a.m[r * 3 + 2] * b.m[6 + c];
        o.t[r] = a.t[r] + a.m[r * 3] * b.t[0] + a.m[r * 3 + 1] * b.t[1] + a.m[r * 3 + 2] * b.t[2];
    }
    return o;
}

inline std::array<double, 3> apply(const Xform& x, const std::array<double, 3>& v) {
    std::array<double, 3> o{};
    for (size_t r = 0; r < 3; ++r) o[r] = x.t[r] + x.m[r * 3] * v[0] + x.m[r * 3 + 1] * v[1] + x.m[r * 3 + 2] * v[2];
    return o;
}

inline Xform scaling(const std::array<double, 3>& s) {
    Xform o;
    o.m[0] = s[0], o.m[4] = s[1], o.m[8] = s[2];
    return o;
}

/// Turns about x, then y, then z.
inline Xform turn(double ax, double ay, double az) {
    const double k = 3.14159265358979323846 / 180.0;
    const double ca = std::cos(ax * k), sa = std::sin(ax * k), cb = std::cos(ay * k), sb = std::sin(ay * k),
                 cc = std::cos(az * k), sc = std::sin(az * k);
    Xform x, y, z;
    x.m[4] = ca, x.m[5] = -sa, x.m[7] = sa, x.m[8] = ca;
    y.m[0] = cb, y.m[2] = sb, y.m[6] = -sb, y.m[8] = cb;
    z.m[0] = cc, z.m[1] = -sc, z.m[3] = sc, z.m[4] = cc;
    return z * y * x;
}

/// False when the linear part has no inverse (`out` is then the identity).
inline bool inverse(const Xform& a, Xform& out) {
    const double* m = a.m;
    const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    out = Xform();
    if (!(std::fabs(det) > 1e-300)) return false;
    const double i[9] = {(m[4] * m[8] - m[5] * m[7]) / det, (m[2] * m[7] - m[1] * m[8]) / det, (m[1] * m[5] - m[2] * m[4]) / det,
                         (m[5] * m[6] - m[3] * m[8]) / det, (m[0] * m[8] - m[2] * m[6]) / det, (m[2] * m[3] - m[0] * m[5]) / det,
                         (m[3] * m[7] - m[4] * m[6]) / det, (m[1] * m[6] - m[0] * m[7]) / det, (m[0] * m[4] - m[1] * m[3]) / det};
    for (int k = 0; k < 9; ++k) out.m[k] = i[k];
    for (int r = 0; r < 3; ++r) out.t[r] = -(i[r * 3] * a.t[0] + i[r * 3 + 1] * a.t[1] + i[r * 3 + 2] * a.t[2]);
    return true;
}

/// A ModelJoint-style matrix (row-major, row vectors) as an Xform.
template <class Matrix>
Xform from_rows(const Matrix& m) {
    Xform o;
    for (size_t r = 0; r < 3; ++r) {
        for (size_t c = 0; c < 3; ++c) o.m[r * 3 + c] = m[c * 4 + r];
        o.t[r] = m[12 + r];
    }
    return o;
}

/// A joint's bind frame (bone -> model).
inline Xform bind_world(const ModelJoint& j) {
    Xform w;
    inverse(from_rows(j.invWorld), w);
    return w;
}

struct Delta {
    double rotate[3] = {0, 0, 0}, scale[3] = {0, 0, 0}, move[3] = {0, 0, 0};
    double carried[3] = {0, 0, 0};  ///< the part of the scale that reaches the child bones
    bool any = false;
    bool carries() const { return carried[0] != 0 || carried[1] != 0 || carried[2] != 0; }
};

inline std::string twin(const std::string& name) {
    if (name.empty()) return {};
    const char c = name.back();
    const char other = c == 'L' ? 'R' : c == 'R' ? 'L' : '\0';
    return other ? name.substr(0, name.size() - 1) + other : std::string();
}

/// What `preset` asks of each joint of `body`. A group of weight 0 is left out and a record's
/// share is the group's weight inside the record's bounds, as the Ripper reads a preset.
inline std::vector<Delta> deltas(const ModelPreview& body, const composite::BoneScalePreset& preset) {
    const size_t n = body.joints.size();
    std::unordered_map<uint64_t, size_t> by_token;
    for (size_t j = n; j-- > 0;) by_token[castlemist::model::tokenizeBoneName(body.joints[j].name)] = j;  // the first wins
    std::vector<Delta> out(n);
    const auto add = [&](size_t j, const composite::BoneScaleSub& s, double amount) {
        Delta& d = out[j];
        for (size_t k = 0; k < 3; ++k) {
            d.rotate[k] += amount * s.values[k];
            d.scale[k] += amount * s.values[3 + k];
            d.move[k] += amount * s.values[6 + k];
            if (!(s.flag & 1)) d.carried[k] += amount * s.values[3 + k];
        }
        d.any = true;
    };
    for (const composite::BoneScaleGroup& g : preset.groups) {
        if (g.weight == 0) continue;
        for (const composite::BoneScaleSub& s : g.subs) {
            const double amount = std::clamp(double(g.weight), double(s.min), double(s.max));
            const auto at = by_token.find(s.bone);
            if (at == by_token.end()) continue;
            add(at->second, s, amount);
            if (!(s.flag & 2)) continue;
            const std::string other = twin(body.joints[at->second].name);
            for (size_t k = 0; k < n && !other.empty(); ++k)
                if (body.joints[k].name == other) add(k, s, amount);
        }
    }
    return out;
}

/// Every joint's frame (bone -> model) under the rule, from each joint's `locals` (its place on
/// its parent: the bind's, or a clip's at one instant). Parents come before their children.
///
/// The viewer gives a bone its whole size and takes the kept part off again in each child's
/// track. Here the same is said without the division, so that a kept size of 0 (the game has
/// them) stays a number: `chain` is the frame the child bones hang on -- place, move, turn and
/// the carried size -- and the bone's own frame is that with the kept size before it.
/// The least factor 0.01 holds where a size carries (a size of 0 has no inverse for the child
/// bones); a size kept to its bone is taken as it is, as the Ripper always took it.
inline std::vector<Xform> worlds(const std::vector<ModelJoint>& joints, const std::vector<Delta>& d,
                                 const std::vector<Xform>& locals) {
    const size_t n = joints.size();
    std::vector<Xform> chain(n), world(n);
    for (size_t j = 0; j < n; ++j) {
        const int p = joints[j].parent;
        const bool child = p >= 0 && static_cast<size_t>(p) < j;
        Xform local = locals[j];
        std::array<double, 3> kept{1.0, 1.0, 1.0};
        if (d[j].any) {
            Xform move = turn(d[j].rotate[0], d[j].rotate[1], d[j].rotate[2]);
            std::array<double, 3> carried{1.0, 1.0, 1.0};
            for (size_t k = 0; k < 3; ++k) {
                move.t[k] = d[j].move[k];
                if (d[j].carried[k] != 0) {
                    carried[k] = std::max(0.01, 1 + d[j].carried[k]);
                    kept[k] = std::max(0.01, 1 + d[j].scale[k]) / carried[k];
                } else {
                    kept[k] = 1 + d[j].scale[k];
                }
            }
            local = local * move * scaling(carried);
        }
        chain[j] = child ? chain[static_cast<size_t>(p)] * local : local;
        world[j] = chain[j] * scaling(kept);
    }
    return world;
}

/// Each joint's bind place on its parent.
inline std::vector<Xform> bind_locals(const std::vector<ModelJoint>& joints) {
    std::vector<Xform> out(joints.size());
    for (size_t j = 0; j < joints.size(); ++j) {
        const int p = joints[j].parent;
        out[j] = bind_world(joints[j]);
        if (p >= 0 && static_cast<size_t>(p) < j) out[j] = from_rows(joints[static_cast<size_t>(p)].invWorld) * out[j];
    }
    return out;
}

/// Each joint's place on its parent in a pose given as world matrices (ripper::clip_world_pose).
/// `ok` is cleared where a parent's frame has no inverse (a clip's zero scale).
inline std::vector<Xform> pose_locals(const std::vector<ModelJoint>& joints, const std::vector<ripper::JointMatrix>& pose,
                                      std::vector<char>* ok = nullptr) {
    std::vector<Xform> out(joints.size());
    if (ok) ok->assign(joints.size(), 1);
    for (size_t j = 0; j < joints.size(); ++j) {
        const int p = joints[j].parent;
        out[j] = from_rows(pose[j]);
        if (p < 0 || static_cast<size_t>(p) >= j) continue;
        Xform up;
        if (!inverse(from_rows(pose[static_cast<size_t>(p)]), up) && ok) (*ok)[j] = 0;
        out[j] = up * out[j];
        if (ok && !(*ok)[static_cast<size_t>(p)]) (*ok)[j] = 0;
    }
    return out;
}

/// Every vertex of every skinned mesh of `model` (in mesh order), skinned from the model's bind
/// onto `frames` (bone -> model, one per joint).
inline std::vector<std::array<double, 3>> skinned(const ModelPreview& model, const std::vector<Xform>& frames) {
    std::vector<Xform> skin(model.joints.size());
    for (size_t j = 0; j < model.joints.size(); ++j) skin[j] = frames[j] * from_rows(model.joints[j].invWorld);
    std::vector<std::array<double, 3>> out;
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (!mesh.hasSkin) continue;
        for (const GVertex& v : mesh.vertices) {
            std::array<double, 3> p{0, 0, 0};
            double total = 0;
            for (int k = 0; k < 4; ++k) {
                const double w = v.bwt[k];
                if (w <= 0 || v.bidx[k] >= skin.size()) continue;
                const std::array<double, 3> q = apply(skin[v.bidx[k]], {v.px, v.py, v.pz});
                for (size_t c = 0; c < 3; ++c) p[c] += w * q[c];
                total += w;
            }
            if (total > 0)
                for (double& c : p) c /= total;
            else
                p = {v.px, v.py, v.pz};
            out.push_back(p);
        }
    }
    return out;
}

/// The vertices of every skinned mesh as they are stored.
inline std::vector<std::array<double, 3>> stored(const ModelPreview& model) {
    std::vector<std::array<double, 3>> out;
    for (const ModelMeshCPU& mesh : model.meshes)
        if (mesh.hasSkin)
            for (const GVertex& v : mesh.vertices) out.push_back({v.px, v.py, v.pz});
    return out;
}

inline double distance(const std::array<double, 3>& a, const std::array<double, 3>& b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

} // namespace castlemist::test_ripper::rule
