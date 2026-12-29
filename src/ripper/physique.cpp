#include "castlemist/ripper/physique.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/ripper/bone_rule.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/skeleton_merge.h"

namespace castlemist::ripper {
namespace {

using Mat = std::array<double, 16>;  // row-major, row vectors: p' = p * M (as ModelJoint)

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

// The turn as a row-vector matrix.
Mat rotation(const std::array<double, 3>& degrees) {
    const std::array<double, 9> m = turn_matrix(degrees);
    Mat r = identity();
    for (size_t row = 0; row < 3; ++row)
        for (size_t col = 0; col < 3; ++col) r[row * 4 + col] = m[col * 3 + row];
    return r;
}

Mat scaling(const std::array<double, 3>& s) {
    Mat m = identity();
    m[0] = s[0], m[5] = s[1], m[10] = s[2];
    return m;
}

constexpr std::array<double, 3> kOne{1, 1, 1};

// The size a bone hands to its child bones, and the one that is its own.
const std::array<double, 3>& passed_size(const BoneChange& c) { return c.kept ? kOne : c.size; }
const std::array<double, 3>& own_size(const BoneChange& c) { return c.kept ? c.size : kOne; }

// apply_physique, and for body_shape `chain_world`: each joint's bind frame under the game's
// rule (bone -> model, with the carried sizes of the joints above it and its own carried size),
// and `changes`: what the preset does to each joint.
size_t bake(ModelPreview& model, const composite::BoneScalePreset& preset, ClipRebaseReport* clips,
            std::vector<Mat>* chain_world, std::vector<BoneChange>* changes) {
    const size_t n = model.joints.size();
    if (n == 0) return 0;
    const std::vector<BoneChange> deltas = bone_changes(model.joints, preset_records(preset));
    if (changes) *changes = deltas;

    // World (bone -> model) and inverse per joint.
    std::vector<Mat> inv_world(n), world(n);
    for (size_t j = 0; j < n; ++j) {
        inv_world[j] = load(model.joints[j].invWorld);
        world[j] = inverse(inv_world[j]);
    }
    // The game's rule (ripper/bone_rule.h): size, then turn, in the joint's own frame, and its
    // place on its parent times the place's factors. All of it carries down the hierarchy,
    // except a size kept to its bone (flag 1). `rigid` is the chain without any size: the
    // exported bones keep unit scale, so it gives them their turn. `chain` is the chain with the carried size: it gives the bones their
    // place and the vertices their shape. With no carried size the two are one.
    bool carry = false;
    for (const BoneChange& d : deltas) carry = carry || passed_size(d) != kOne;
    std::vector<std::optional<Mat>> rigid(n), sized(carry ? n : 0);
    std::vector<Mat> skin(n);
    auto moved_by = [&](size_t j) {
        const int p = model.joints[j].parent;
        const bool child = p >= 0 && static_cast<size_t>(p) < n && static_cast<size_t>(p) != j;
        Mat place = child ? mul(world[j], inv_world[static_cast<size_t>(p)]) : world[j];
        double by[3];
        for (size_t k = 0; k < 3; ++k) by[k] = place[12 + k] * (deltas[j].place[k] - 1), place[12 + k] = 0;
        const Mat back = inverse(place);
        std::array<double, 3> out;
        for (size_t k = 0; k < 3; ++k) out[k] = by[0] * back[k] + by[1] * back[4 + k] + by[2] * back[8 + k];
        return out;
    };
    auto chain_of = [&](auto&& self, std::vector<std::optional<Mat>>& memo, bool with_size, size_t j) -> const Mat& {
        if (memo[j]) return *memo[j];
        const BoneChange& d = deltas[j];
        Mat own = identity();
        if (d.any) {
            Mat local = rotation(d.turn);
            if (d.place != kOne) {   // how much further out it goes, in its own frame
                const std::array<double, 3> by = moved_by(j);
                local[12] = by[0], local[13] = by[1], local[14] = by[2];
            }
            if (with_size && passed_size(d) != kOne) local = mul(scaling(passed_size(d)), local);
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
        const BoneChange& d = deltas[j];
        const Mat s = scaling(own_size(d));
        chain_of(chain_of, rigid, false, j);
        skin[j] = mul(mul(mul(inv_world[j], s), world[j]), chain_of(chain_of, chain, carry, j));
        if (d.any) ++moved;
    }
    if (chain_world) {
        chain_world->resize(n);
        for (size_t j = 0; j < n; ++j) (*chain_world)[j] = moved ? mul(world[j], *chain[j]) : world[j];
    }
    if (!moved) return 0;
    if (carry)  // blink and mouth keys move by inches of a head of size 1 (ripper/face_morphs.h)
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
        for (size_t vi = 0; vi < mesh.vertices.size(); ++vi) {
            GVertex& v = mesh.vertices[vi];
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
            for (MorphTargetCPU& m : mesh.morphs) {   // the shapes turn and grow with the body
                if (m.delta.size() != mesh.vertices.size() * 3) continue;
                float* d = &m.delta[vi * 3];
                double moved_by[3] = {0, 0, 0};
                for (int k = 0; k < 4; ++k)
                    if (v.bwt[k] > 0 && v.bidx[k] < n) xform(skin[v.bidx[k]], d, v.bwt[k], moved_by, false);
                for (int c = 0; c < 3; ++c) d[c] = static_cast<float>(moved_by[c] / total);
            }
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
    // The clips were authored for the bind as it is now; each moved joint's turn, in its own
    // frame, goes before its animated local (T05-F01), its animated place takes the factors, and
    // the carried sizes stretch the places of the joints under them.
    const std::vector<ModelJoint> authored = model.animClips.empty() ? std::vector<ModelJoint>{} : model.joints;
    std::vector<JointMatrix> pre;
    std::vector<std::array<double, 3>> passed, places;
    if (!authored.empty())
        for (const BoneChange& d : deltas) {
            pre.push_back(rotation(d.turn));
            passed.push_back(passed_size(d));
            places.push_back(d.place);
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
        ClipRebaseReport r = rebase_clips(model, authored, pre, kCharacterClipFps, passed, places);
        if (clips) *clips = std::move(r);
    }
    return moved;
}

} // namespace

size_t apply_physique(ModelPreview& model, const composite::BoneScalePreset& preset, ClipRebaseReport* clips) {
    return bake(model, preset, clips, nullptr, nullptr);
}

std::vector<JointShape> body_shape(const ModelPreview& skeleton, const composite::BoneScalePreset* preset,
                                   const FaceRig* face, const std::map<std::string, float>& face_sliders) {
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
    std::vector<Mat> was(n), chain;  // `chain`: each joint's bind frame under the game's rule: sizes carry on it
    for (size_t j = 0; j < n; ++j) was[j] = inverse(load(skeleton.joints[j].invWorld));
    std::vector<BoneChange> changes;
    bool moved = preset && bake(probe, *preset, nullptr, &chain, &changes) > 0;
    changes.resize(n);
    if (chain.size() != n) chain = was;
    std::vector<std::array<double, 3>> after;
    for (const GVertex& v : points.vertices) after.push_back({v.px, v.py, v.pz});
    // The face sliders change the bones' own places and sizes, on top of the body type's.
    const std::vector<Mat> now = face ? face_worlds(skeleton.joints, chain, *face, face_sliders) : chain;
    const std::vector<std::array<double, 3>> face_places =
        face ? face_place_factors(skeleton.joints, *face, face_sliders) : std::vector<std::array<double, 3>>(n, kOne);
    moved |= now != chain;
    std::vector<JointShape> out;
    if (!moved) return out;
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
        Mat place_was = child ? mul(was[j], inverse(was[static_cast<size_t>(p)])) : was[j];
        Mat place_now = child ? mul(now[j], inverse(now[static_cast<size_t>(p)])) : now[j];
        for (size_t k = 12; k < 15; ++k) place_was[k] = place_now[k] = 0;   // the factors say that part
        const Mat local = mul(place_now, inverse(place_was));
        const Mat skin = mul(mul(was[j], change), inverse(chain[j]));
        JointShape s;
        s.joint = skeleton.joints[j].name;
        for (size_t k = 0; k < 16; ++k) {
            s.local[k] = static_cast<float>(local[k]);
            s.skin[k] = static_cast<float>(skin[k]);
        }
        for (size_t k = 0; k < 3; ++k) s.place[k] = static_cast<float>(changes[j].place[k] * face_places[j][k]);
        out.push_back(std::move(s));
    }
    return out;
}

} // namespace castlemist::ripper
