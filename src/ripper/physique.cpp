#include "castlemist/ripper/physique.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/skeleton_merge.h"

namespace castlemist::ripper {
namespace {

using Mat = std::array<double, 16>;  // row-major, row vectors: p' = p * M (as ModelJoint)

constexpr double kPi = 3.14159265358979323846;

Mat identity() {
    Mat m{};
    m[0] = m[5] = m[10] = m[15] = 1;
    return m;
}

Mat load(const float* m) {
    Mat r;
    for (int i = 0; i < 16; ++i) r[i] = m[i];
    return r;
}

Mat mul(const Mat& a, const Mat& b) {  // a applied first, then b
    Mat r{};
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            for (int k = 0; k < 4; ++k) r[row * 4 + col] += a[row * 4 + k] * b[k * 4 + col];
    return r;
}

Mat inverse(Mat a) {  // Gauss-Jordan with partial pivoting
    Mat inv = identity();
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r * 4 + c]) > std::fabs(a[pivot * 4 + c])) pivot = r;
        if (std::fabs(a[pivot * 4 + c]) < 1e-12) return identity();
        for (int k = 0; k < 4; ++k) {
            std::swap(a[c * 4 + k], a[pivot * 4 + k]);
            std::swap(inv[c * 4 + k], inv[pivot * 4 + k]);
        }
        const double d = a[c * 4 + c];
        for (int k = 0; k < 4; ++k) {
            a[c * 4 + k] /= d;
            inv[c * 4 + k] /= d;
        }
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r * 4 + c];
            for (int k = 0; k < 4; ++k) {
                a[r * 4 + k] -= f * a[c * 4 + k];
                inv[r * 4 + k] -= f * inv[c * 4 + k];
            }
        }
    }
    return inv;
}

Mat rotation(double ax, double ay, double az) {  // degrees, x then y then z
    auto rx = identity(), ry = identity(), rz = identity();
    const double a = ax * kPi / 180, b = ay * kPi / 180, c = az * kPi / 180;
    rx[5] = std::cos(a), rx[6] = std::sin(a), rx[9] = -std::sin(a), rx[10] = std::cos(a);
    ry[0] = std::cos(b), ry[2] = -std::sin(b), ry[8] = std::sin(b), ry[10] = std::cos(b);
    rz[0] = std::cos(c), rz[1] = std::sin(c), rz[4] = -std::sin(c), rz[5] = std::cos(c);
    return mul(mul(rx, ry), rz);
}

constexpr uint8_t kOwnOnly = 1;      // the record's size stays on its bone
constexpr uint8_t kBothSides = 2;    // the record is for the bone's twin too
constexpr double kLeastFactor = 0.01;  // a size of 0 has no inverse for the child bones

// One joint's deltas at the preset's weights, in its own frame.
struct Delta {
    double rot[3] = {0, 0, 0}, scale[3] = {0, 0, 0}, offset[3] = {0, 0, 0};
    double carried[3] = {0, 0, 0};  // the part of the scale that reaches the child bones
    bool any = false;

    bool carries() const { return carried[0] != 0 || carried[1] != 0 || carried[2] != 0; }
    // The size its children take, and the size that is its own (on top of that).
    double pass(int k) const { return carried[k] != 0 ? std::max(kLeastFactor, 1 + carried[k]) : 1.0; }
    double own(int k) const {
        return carried[k] != 0 ? std::max(kLeastFactor, 1 + scale[k]) / pass(k) : 1 + scale[k];
    }
};

// "bone:ClavicleL" <-> "bone:ClavicleR"; empty when the name has no side.
std::string twin(const std::string& name) {
    if (name.empty()) return {};
    const char c = name.back();
    if (c == 'L') return name.substr(0, name.size() - 1) + 'R';
    if (c == 'R') return name.substr(0, name.size() - 1) + 'L';
    return {};
}

// apply_physique, and for body_shape `chain_world`: each joint's bind frame under the game's
// rule (bone -> model, with the carried sizes of the joints above it and its own carried size).
size_t bake(ModelPreview& model, const composite::BoneScalePreset& preset, ClipRebaseReport* clips,
            std::vector<Mat>* chain_world) {
    const size_t n = model.joints.size();
    if (n == 0) return 0;
    std::vector<Delta> deltas(n);
    auto joint_of = [&](uint64_t token) -> int {
        for (size_t j = 0; j < n; ++j)
            if (castlemist::model::tokenizeBoneName(model.joints[j].name) == token) return static_cast<int>(j);
        return -1;
    };
    auto add = [&](int j, const composite::BoneScaleSub& s, double f) {
        if (j < 0) return;
        Delta& d = deltas[static_cast<size_t>(j)];
        for (int k = 0; k < 3; ++k) {
            d.rot[k] += f * s.values[static_cast<size_t>(k)];
            d.scale[k] += f * s.values[static_cast<size_t>(3 + k)];
            d.offset[k] += f * s.values[static_cast<size_t>(6 + k)];
            if (!(s.flag & kOwnOnly)) d.carried[k] += f * s.values[static_cast<size_t>(3 + k)];
        }
        d.any = true;
    };
    for (const composite::BoneScaleGroup& g : preset.groups) {
        if (g.weight == 0) continue;
        for (const composite::BoneScaleSub& s : g.subs) {
            const double f = std::clamp(static_cast<double>(g.weight), static_cast<double>(s.min), static_cast<double>(s.max));
            const int j = joint_of(s.bone);
            add(j, s, f);
            if ((s.flag & kBothSides) && j >= 0) {
                const std::string other = twin(model.joints[static_cast<size_t>(j)].name);
                for (size_t k = 0; k < n && !other.empty(); ++k)
                    if (model.joints[k].name == other) add(static_cast<int>(k), s, f);
            }
        }
    }

    // World (bone -> model) and inverse per joint.
    std::vector<Mat> inv_world(n), world(n);
    for (size_t j = 0; j < n; ++j) {
        inv_world[j] = load(model.joints[j].invWorld);
        world[j] = inverse(inv_world[j]);
    }
    // The game's rule, in a joint's own frame: size, then turn, then move. Turn and move carry
    // down the hierarchy, and so does the size, except the part a record keeps to its bone
    // (flag 1). `rigid` is the chain without any size: the exported bones keep unit scale, so it
    // gives them their turn. `chain` is the chain with the carried size: it gives the bones their
    // place and the vertices their shape. With no carried size the two are one.
    bool carry = false;
    for (const Delta& d : deltas) carry = carry || (d.any && d.carries());
    std::vector<std::optional<Mat>> rigid(n), sized(carry ? n : 0);
    std::vector<Mat> skin(n);
    auto chain_of = [&](auto&& self, std::vector<std::optional<Mat>>& memo, bool with_size, size_t j) -> const Mat& {
        if (memo[j]) return *memo[j];
        const Delta& d = deltas[j];
        Mat own = identity();
        if (d.any) {
            Mat local = rotation(d.rot[0], d.rot[1], d.rot[2]);
            local[12] = d.offset[0], local[13] = d.offset[1], local[14] = d.offset[2];
            if (with_size && d.carries()) {
                Mat pass = identity();
                pass[0] = d.pass(0), pass[5] = d.pass(1), pass[10] = d.pass(2);
                local = mul(pass, local);
            }
            own = mul(mul(inv_world[j], local), world[j]);
        }
        const int p = model.joints[j].parent;
        memo[j] = (p >= 0 && static_cast<size_t>(p) < n && static_cast<size_t>(p) != j)
                      ? mul(own, self(self, memo, with_size, static_cast<size_t>(p)))
                      : own;
        return *memo[j];
    };
    std::vector<std::optional<Mat>>& chain = carry ? sized : rigid;
    size_t moved = 0;
    for (size_t j = 0; j < n; ++j) {
        const Delta& d = deltas[j];
        Mat s = identity();
        s[0] = d.own(0), s[5] = d.own(1), s[10] = d.own(2);
        chain_of(chain_of, rigid, false, j);
        skin[j] = mul(mul(mul(inv_world[j], s), world[j]), chain_of(chain_of, chain, carry, j));
        if (d.any) ++moved;
    }
    if (chain_world) {
        chain_world->resize(n);
        for (size_t j = 0; j < n; ++j) (*chain_world)[j] = moved ? mul(world[j], *chain[j]) : world[j];
    }
    if (!moved) return 0;
    if (carry)  // face keys move by inches of a head of size 1 (ripper/face_morphs.h)
        for (size_t j = 0; j < n; ++j) {
            if (model.joints[j].name != "bone:Head") continue;
            const Mat& m = *chain[j];
            const double det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) +
                               m[2] * (m[4] * m[9] - m[5] * m[8]);
            model.headSize *= static_cast<float>(std::cbrt(std::fabs(det)));
            break;
        }
    // Normals and tangents: the inverse transpose of each delta's 3x3.
    std::vector<Mat> skin_n(n);
    for (size_t j = 0; j < n; ++j) {
        const Mat inv = inverse(skin[j]);
        Mat t{};
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) t[r * 4 + c] = inv[c * 4 + r];
        skin_n[j] = t;
    }

    auto xform = [](const Mat& m, const float* v, double w, double* out, bool point) {
        for (int c = 0; c < 3; ++c)
            out[c] += w * (v[0] * m[0 * 4 + c] + v[1] * m[1 * 4 + c] + v[2] * m[2 * 4 + c] + (point ? m[12 + c] : 0.0));
    };
    for (ModelMeshCPU& mesh : model.meshes) {
        if (!mesh.hasSkin) continue;
        for (GVertex& v : mesh.vertices) {
            double p[3] = {0, 0, 0}, nn[3] = {0, 0, 0}, t[3] = {0, 0, 0}, b[3] = {0, 0, 0};
            const float pos[3] = {v.px, v.py, v.pz}, nor[3] = {v.nx, v.ny, v.nz}, tan[3] = {v.tx, v.ty, v.tz},
                        bit[3] = {v.bx, v.by, v.bz};
            double total = 0;
            for (int k = 0; k < 4; ++k) {
                const double w = v.bwt[k];
                if (w <= 0 || v.bidx[k] >= n) continue;
                total += w;
                xform(skin[v.bidx[k]], pos, w, p, true);
                xform(skin_n[v.bidx[k]], nor, w, nn, false);
                xform(skin[v.bidx[k]], tan, w, t, false);
                xform(skin[v.bidx[k]], bit, w, b, false);
            }
            if (total <= 0) continue;
            auto norm = [](double* a) {
                const double l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                if (l > 1e-12) a[0] /= l, a[1] /= l, a[2] /= l;
            };
            norm(nn), norm(t), norm(b);
            v.px = static_cast<float>(p[0] / total), v.py = static_cast<float>(p[1] / total), v.pz = static_cast<float>(p[2] / total);
            v.nx = static_cast<float>(nn[0]), v.ny = static_cast<float>(nn[1]), v.nz = static_cast<float>(nn[2]);
            v.tx = static_cast<float>(t[0]), v.ty = static_cast<float>(t[1]), v.tz = static_cast<float>(t[2]);
            v.bx = static_cast<float>(b[0]), v.by = static_cast<float>(b[1]), v.bz = static_cast<float>(b[2]);
        }
    }
    // The clips were authored for the bind as it is now; each moved joint's delta, in its own
    // frame, goes before its animated local (T05-F01), and the carried sizes stretch the places
    // of the joints under them.
    const std::vector<ModelJoint> authored = model.animClips.empty() ? std::vector<ModelJoint>{} : model.joints;
    std::vector<JointMatrix> pre;
    std::vector<std::array<double, 3>> passed;
    if (!authored.empty())
        for (size_t j = 0; j < n; ++j) {
            const Delta& d = deltas[j];
            Mat local = identity();
            if (d.any) {
                local = rotation(d.rot[0], d.rot[1], d.rot[2]);
                local[12] = d.offset[0], local[13] = d.offset[1], local[14] = d.offset[2];
            }
            pre.push_back(local);
            if (carry) passed.push_back({d.any ? d.pass(0) : 1.0, d.any ? d.pass(1) : 1.0, d.any ? d.pass(2) : 1.0});
        }
    // The bind pose: the turn of the rigid part (bones keep unit scale), the place the carried
    // sizes give.
    for (size_t j = 0; j < n; ++j) {
        Mat w = mul(world[j], *rigid[j]);
        if (carry) {
            const Mat placed = mul(world[j], *chain[j]);
            for (int k = 0; k < 3; ++k) w[12 + k] = placed[12 + k];
        }
        const Mat iw = inverse(w);
        for (int k = 0; k < 16; ++k) model.joints[j].invWorld[k] = static_cast<float>(iw[k]);
        for (int k = 0; k < 3; ++k) model.joints[j].pos[k] = static_cast<float>(w[12 + k]);
    }
    for (size_t j = 0; j < n; ++j) {
        const std::array<float, 7> l = local_from_bind(model, j);
        for (int k = 0; k < 3; ++k) model.joints[j].localPos[k] = l[static_cast<size_t>(k)];
        for (int k = 0; k < 4; ++k) model.joints[j].localQuat[k] = l[static_cast<size_t>(3 + k)];
    }
    if (!authored.empty()) {
        ClipRebaseReport r = rebase_clips(model, authored, pre, kCharacterClipFps, passed);
        if (clips) *clips = std::move(r);
    }
    return moved;
}

} // namespace

size_t apply_physique(ModelPreview& model, const composite::BoneScalePreset& preset, ClipRebaseReport* clips) {
    return bake(model, preset, clips, nullptr);
}

std::vector<JointShape> body_shape(const ModelPreview& skeleton, const composite::BoneScalePreset* preset,
                                   const std::map<std::string, float>& face_sliders) {
    const size_t n = skeleton.joints.size();
    // Four points on each joint, a length apart along the axes, take what the joint takes.
    constexpr float kArm = 16.0f;
    ModelPreview probe;
    probe.joints = skeleton.joints;
    probe.meshes.emplace_back();
    ModelMeshCPU& points = probe.meshes.back();
    points.hasSkin = true;
    for (size_t j = 0; j < n; ++j)
        for (int k = 0; k < 4; ++k) {
            GVertex v{};
            const Mat w = inverse(load(skeleton.joints[j].invWorld));
            v.px = static_cast<float>(w[12]) + (k == 1 ? kArm : 0.0f);
            v.py = static_cast<float>(w[13]) + (k == 2 ? kArm : 0.0f);
            v.pz = static_cast<float>(w[14]) + (k == 3 ? kArm : 0.0f);
            v.bidx[0] = static_cast<uint32_t>(j);
            v.bwt[0] = 1.0f;
            points.vertices.push_back(v);
        }
    const std::vector<GVertex> before = points.vertices;
    std::vector<Mat> chain;  // each joint's bind frame under the game's rule: sizes carry on it
    bool moved = preset && bake(probe, *preset, nullptr, &chain) > 0;
    if (!face_sliders.empty()) add_face_morphs(probe, face_sliders);
    std::vector<std::array<double, 3>> after;
    for (const GVertex& v : points.vertices) after.push_back({v.px, v.py, v.pz});
    for (const MorphTargetCPU& m : points.morphs) {
        if (m.weight == 0) continue;
        for (size_t i = 0; i < after.size(); ++i)
            for (size_t k = 0; k < 3; ++k) {
                after[i][k] += static_cast<double>(m.weight) * m.delta[i * 3 + k];
                moved |= m.delta[i * 3 + k] != 0;
            }
    }
    std::vector<JointShape> out;
    if (!moved) return out;
    std::vector<Mat> was(n), now(n);
    for (size_t j = 0; j < n; ++j) {
        was[j] = inverse(load(skeleton.joints[j].invWorld));
        now[j] = chain.size() == n ? chain[j] : was[j];
    }
    for (size_t j = 0; j < n; ++j) {
        Mat change = identity();  // model space: a point the joint moves, before -> after
        const std::array<double, 3>& at = after[j * 4];
        for (size_t a = 0; a < 3; ++a)
            for (size_t c = 0; c < 3; ++c) change[a * 4 + c] = (after[j * 4 + a + 1][c] - at[c]) / kArm;
        const GVertex& o = before[j * 4];
        for (size_t c = 0; c < 3; ++c)
            change[12 + c] = at[c] - (o.px * change[c] + o.py * change[4 + c] + o.pz * change[8 + c]);
        const int p = skeleton.joints[j].parent;
        const bool child = p >= 0 && static_cast<size_t>(p) < n && static_cast<size_t>(p) != j;
        const Mat place_was = child ? mul(was[j], inverse(was[static_cast<size_t>(p)])) : was[j];
        const Mat place_now = child ? mul(now[j], inverse(now[static_cast<size_t>(p)])) : now[j];
        const Mat local = mul(place_now, inverse(place_was));
        const Mat skin = mul(mul(was[j], change), inverse(now[j]));
        JointShape s;
        s.joint = skeleton.joints[j].name;
        for (size_t k = 0; k < 16; ++k) {
            s.local[k] = static_cast<float>(local[k]);
            s.skin[k] = static_cast<float>(skin[k]);
        }
        out.push_back(std::move(s));
    }
    return out;
}

} // namespace castlemist::ripper
