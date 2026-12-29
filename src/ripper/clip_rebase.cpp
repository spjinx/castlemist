#include "castlemist/ripper/clip_rebase.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/native/granny_anim.hpp"

namespace castlemist::ripper {
namespace {

using Mat = JointMatrix;
namespace granny = castlemist::granny;

Mat identity() {
    Mat m{};
    m[0] = m[5] = m[10] = m[15] = 1;
    return m;
}

bool is_identity(const Mat& m) {
    const Mat i = identity();
    for (int k = 0; k < 16; ++k)
        if (m[static_cast<size_t>(k)] != i[static_cast<size_t>(k)]) return false;
    return true;
}

Mat mul(const Mat& a, const Mat& b) {  // a applied first, then b
    Mat r{};
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            for (int k = 0; k < 4; ++k) r[static_cast<size_t>(row * 4 + col)] += a[static_cast<size_t>(row * 4 + k)] * b[static_cast<size_t>(k * 4 + col)];
    return r;
}

// Gauss-Jordan with partial pivoting. False (and `out` left the identity) when `a` is singular.
bool inverse(Mat a, Mat& out) {
    Mat inv = identity();
    out = identity();
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[static_cast<size_t>(r * 4 + c)]) > std::fabs(a[static_cast<size_t>(pivot * 4 + c)])) pivot = r;
        if (!(std::fabs(a[static_cast<size_t>(pivot * 4 + c)]) >= 1e-15)) return false;
        for (int k = 0; k < 4; ++k) {
            std::swap(a[static_cast<size_t>(c * 4 + k)], a[static_cast<size_t>(pivot * 4 + k)]);
            std::swap(inv[static_cast<size_t>(c * 4 + k)], inv[static_cast<size_t>(pivot * 4 + k)]);
        }
        const double d = a[static_cast<size_t>(c * 4 + c)];
        for (int k = 0; k < 4; ++k) {
            a[static_cast<size_t>(c * 4 + k)] /= d;
            inv[static_cast<size_t>(c * 4 + k)] /= d;
        }
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[static_cast<size_t>(r * 4 + c)];
            for (int k = 0; k < 4; ++k) {
                a[static_cast<size_t>(r * 4 + k)] -= f * a[static_cast<size_t>(c * 4 + k)];
                inv[static_cast<size_t>(r * 4 + k)] -= f * inv[static_cast<size_t>(c * 4 + k)];
            }
        }
    }
    out = inv;
    return true;
}

bool finite(const Mat& m) {
    for (double v : m)
        if (!std::isfinite(v)) return false;
    return true;
}

double det3(const Mat& m) {
    return m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
}

void cross(const double a[3], const double b[3], double out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

// A local transform as the glTF writer emits it: translation, rotation (x y z w), scale diagonal.
struct Trs {
    double pos[3] = {0, 0, 0};
    double quat[4] = {0, 0, 0, 1};
    double scale[3] = {1, 1, 1};
};

// Row i of the row-vector matrix is the column-vector rotation's column i times scale i
// (glTF's T*R*S transposed; skeleton_merge.cpp's set_local is the inverse of this).
Mat to_matrix(const Trs& x) {
    double q[4] = {x.quat[0], x.quat[1], x.quat[2], x.quat[3]};
    const double len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (len > 1e-12)
        for (double& v : q) v /= len;
    const double X = q[0], Y = q[1], Z = q[2], W = q[3];
    const double r[3][3] = {{1 - 2 * (Y * Y + Z * Z), 2 * (X * Y - Z * W), 2 * (X * Z + Y * W)},
                            {2 * (X * Y + Z * W), 1 - 2 * (X * X + Z * Z), 2 * (Y * Z - X * W)},
                            {2 * (X * Z - Y * W), 2 * (Y * Z + X * W), 1 - 2 * (X * X + Y * Y)}};
    Mat m = identity();
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) m[static_cast<size_t>(i * 4 + k)] = x.scale[i] * r[k][i];
    for (int k = 0; k < 3; ++k) m[static_cast<size_t>(12 + k)] = x.pos[k];
    return m;
}

// The TRS of a local matrix. A reflection (negative determinant) is kept as a negative scale on
// axis `flip` (the caller keeps the same axis from key to key, so the keys interpolate); a zero
// scale on an axis gets a rotation completed from the other axes. Shear has no TRS: the result
// is the nearest the writer can carry, and the caller's residual check reports the rest.
Trs from_matrix(const Mat& l, int flip = 0) {
    Trs x;
    double u[3][3];  // the rows, normalized (zero where degenerate)
    bool ok[3];
    for (int i = 0; i < 3; ++i) {
        const double* row = &l[static_cast<size_t>(i * 4)];
        x.scale[i] = std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
        ok[i] = x.scale[i] > 1e-12;
        for (int k = 0; k < 3; ++k) u[i][k] = ok[i] ? row[k] / x.scale[i] : 0.0;
        if (!ok[i]) x.scale[i] = 0;
    }
    const int valid = ok[0] + ok[1] + ok[2];
    if (valid == 3) {
        if (det3(l) < 0) {  // reflected: one negative scale, a proper rotation
            x.scale[flip] = -x.scale[flip];
            for (double& v : u[flip]) v = -v;
        }
    } else if (valid == 2) {  // complete the right-handed frame: u[k] = u[k+1] x u[k+2]
        const int k = !ok[0] ? 0 : !ok[1] ? 1 : 2;
        cross(u[(k + 1) % 3], u[(k + 2) % 3], u[k]);
        const double n = std::sqrt(u[k][0] * u[k][0] + u[k][1] * u[k][1] + u[k][2] * u[k][2]);
        if (n > 1e-12)
            for (double& v : u[k]) v /= n;
        else
            u[k][0] = u[k][1] = u[k][2] = 0, u[k][k] = 1;  // the two were parallel (only shear does that)
    } else if (valid == 1) {  // any frame around the one axis left
        const int a = ok[0] ? 0 : ok[1] ? 1 : 2, b = (a + 1) % 3, c = (a + 2) % 3;
        double t[3] = {0, 0, 0};
        t[std::fabs(u[a][0]) < 0.9 ? 0 : 1] = 1;
        cross(t, u[a], u[b]);  // perpendicular to u[a]
        const double n = std::sqrt(u[b][0] * u[b][0] + u[b][1] * u[b][1] + u[b][2] * u[b][2]);
        for (double& v : u[b]) v /= n;
        cross(u[a], u[b], u[c]);
    } else {
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k) u[i][k] = i == k ? 1.0 : 0.0;
    }
    double r[3][3];  // column-vector rotation: column i is row i
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) r[k][i] = u[i][k];
    double* q = x.quat;
    const double tr = r[0][0] + r[1][1] + r[2][2];
    if (tr > 0) {
        const double w = std::sqrt(1 + tr) * 2;
        q[3] = w / 4, q[0] = (r[2][1] - r[1][2]) / w, q[1] = (r[0][2] - r[2][0]) / w, q[2] = (r[1][0] - r[0][1]) / w;
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        const double w = std::sqrt(1 + r[0][0] - r[1][1] - r[2][2]) * 2;
        q[3] = (r[2][1] - r[1][2]) / w, q[0] = w / 4, q[1] = (r[0][1] + r[1][0]) / w, q[2] = (r[0][2] + r[2][0]) / w;
    } else if (r[1][1] > r[2][2]) {
        const double w = std::sqrt(1 + r[1][1] - r[0][0] - r[2][2]) * 2;
        q[3] = (r[0][2] - r[2][0]) / w, q[0] = (r[0][1] + r[1][0]) / w, q[1] = w / 4, q[2] = (r[1][2] + r[2][1]) / w;
    } else {
        const double w = std::sqrt(1 + r[2][2] - r[0][0] - r[1][1]) * 2;
        q[3] = (r[1][0] - r[0][1]) / w, q[0] = (r[0][2] + r[2][0]) / w, q[1] = (r[1][2] + r[2][1]) / w, q[2] = w / 4;
    }
    const double len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int k = 0; k < 4; ++k) q[k] /= len;
    for (int k = 0; k < 3; ++k) x.pos[k] = l[static_cast<size_t>(12 + k)];
    return x;
}

// The joint's local at `t` exactly as skeleton_anim_export.cpp writes it: the bind TRS, the
// track's curves sampled over it, the scale's diagonal only.
Trs sample_local(const ModelJoint& j, const granny::Track* track, float t) {
    float pos[3] = {j.localPos[0], j.localPos[1], j.localPos[2]};
    float quat[4] = {j.localQuat[0], j.localQuat[1], j.localQuat[2], j.localQuat[3]};
    float ss[9];
    std::memcpy(ss, j.localScale, sizeof(ss));
    if (track) {
        granny::sample(track->pos, t, pos, 3);
        granny::sample(track->ori, t, quat, 4);
        granny::sample(track->sca, t, ss, 9);
    }
    Trs x;
    for (int k = 0; k < 3; ++k) x.pos[k] = pos[k];
    for (int k = 0; k < 4; ++k) x.quat[k] = quat[k];
    x.scale[0] = ss[0], x.scale[1] = ss[4], x.scale[2] = ss[8];
    return x;
}

// Which track animates each joint: by name, the last track of a name winning (as the writer's map).
std::vector<const granny::Track*> tracks_of(const std::vector<ModelJoint>& joints, const granny::Anim& clip) {
    std::unordered_map<std::string, const granny::Track*> by_name;
    for (const granny::Track& t : clip.tracks) by_name[t.name] = &t;
    std::vector<const granny::Track*> out(joints.size(), nullptr);
    for (size_t j = 0; j < joints.size(); ++j)
        if (auto it = by_name.find(joints[j].name); it != by_name.end()) out[j] = it->second;
    return out;
}

int parent_of(const std::vector<ModelJoint>& joints, size_t j) {
    const int p = joints[j].parent;
    return p >= 0 && static_cast<size_t>(p) < joints.size() && static_cast<size_t>(p) != j ? p : -1;
}

using Sizes = std::vector<std::array<double, 3>>;

bool is_one(const std::array<double, 3>& s) { return s[0] == 1 && s[1] == 1 && s[2] == 1; }

// Every joint's local at `t` (with `pre` first and `places` on its place, when given). With `passed` (the size each joint
// hands to the joints under it, clip_rebase.h) a joint's place on its parent is stretched by
// what the joints above it pass on, as that stretch looks in the parent's own unit-scale frame.
std::vector<Mat> locals_at(const std::vector<ModelJoint>& joints, const std::vector<const granny::Track*>& tracks,
                           const std::vector<Mat>& pre, const Sizes& passed, const Sizes& places, float t) {
    const size_t n = joints.size();
    std::vector<Mat> local(n);
    for (size_t j = 0; j < n; ++j) {
        local[j] = to_matrix(sample_local(joints[j], tracks.empty() ? nullptr : tracks[j], t));
        if (!places.empty())
            for (size_t k = 0; k < 3; ++k) local[j][12 + k] *= places[j][k];
        if (!pre.empty() && !is_identity(pre[j])) local[j] = mul(pre[j], local[j]);
    }
    if (passed.empty()) return local;
    // stretch[j]: the sized frame of j seen from its unit-scale frame. Sized: passed * local *
    // parent's sized frame; unit-scale: local * parent's. So stretch = passed * K * stretch[parent]
    // * K^-1, K the local's linear part. A K with no inverse (a clip's zero scale) keeps `passed`.
    std::vector<Mat> stretch(n, identity());
    std::vector<char> state(n, 0);  // as worlds_of
    auto solve = [&](auto&& self, size_t j) -> void {
        if (state[j]) return;
        state[j] = 1;
        const int p = parent_of(joints, j);
        bool above = false;
        if (p >= 0 && state[static_cast<size_t>(p)] != 1) {
            self(self, static_cast<size_t>(p));
            const Mat& up = stretch[static_cast<size_t>(p)];
            if (!is_identity(up)) {
                above = true;
                const double at[3] = {local[j][12], local[j][13], local[j][14]};
                for (size_t c = 0; c < 3; ++c) local[j][12 + c] = at[0] * up[c] + at[1] * up[4 + c] + at[2] * up[8 + c];
            }
        }
        if (above || !is_one(passed[j])) {
            Mat own = identity();
            own[0] = passed[j][0], own[5] = passed[j][1], own[10] = passed[j][2];
            if (above) {
                Mat k = local[j], k_inv;
                k[12] = k[13] = k[14] = 0;
                if (inverse(k, k_inv)) own = mul(mul(mul(own, k), stretch[static_cast<size_t>(p)]), k_inv);
            }
            stretch[j] = own;
        }
        state[j] = 2;
    };
    for (size_t j = 0; j < n; ++j) solve(solve, j);
    return local;
}

// World matrices from locals, each joint's local times its parent's world.
std::vector<Mat> worlds_of(const std::vector<ModelJoint>& joints, const std::vector<Mat>& local) {
    const size_t n = joints.size();
    std::vector<Mat> world(n);
    std::vector<char> state(n, 0);  // 0 todo, 1 in progress (a cycle: treated as a root), 2 done
    auto solve = [&](auto&& self, size_t j) -> const Mat& {
        if (state[j] == 2) return world[j];
        state[j] = 1;
        const int p = parent_of(joints, j);
        world[j] = p >= 0 && state[static_cast<size_t>(p)] != 1 ? mul(local[j], self(self, static_cast<size_t>(p))) : local[j];
        state[j] = 2;
        return world[j];
    };
    for (size_t j = 0; j < n; ++j) solve(solve, j);
    return world;
}

std::vector<Mat> worlds_at(const std::vector<ModelJoint>& joints, const std::vector<const granny::Track*>& tracks,
                           const std::vector<Mat>& pre, const Sizes& passed, const Sizes& places, float t) {
    return worlds_of(joints, locals_at(joints, tracks, pre, passed, places, t));
}

// The angle between the two matrices' rotations (rows normalized); pi when exactly one of them
// is reflected. 0 when either has a degenerate axis: the linear residual covers that case.
double rotation_error(const Mat& a, const Mat& b) {
    double ra[3][3], rb[3][3];
    for (int i = 0; i < 3; ++i) {
        double la = 0, lb = 0;
        for (int k = 0; k < 3; ++k) {
            la += a[static_cast<size_t>(i * 4 + k)] * a[static_cast<size_t>(i * 4 + k)];
            lb += b[static_cast<size_t>(i * 4 + k)] * b[static_cast<size_t>(i * 4 + k)];
        }
        if (!(la > 1e-18) || !(lb > 1e-18)) return std::isfinite(la) && std::isfinite(lb) ? 0.0 : NAN;
        la = std::sqrt(la), lb = std::sqrt(lb);
        for (int k = 0; k < 3; ++k) ra[i][k] = a[static_cast<size_t>(i * 4 + k)] / la, rb[i][k] = b[static_cast<size_t>(i * 4 + k)] / lb;
    }
    if ((det3(a) < 0) != (det3(b) < 0)) return 3.14159265358979323846;
    double m[3][3];  // ra * rb^T
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) m[i][k] = ra[i][0] * rb[k][0] + ra[i][1] * rb[k][1] + ra[i][2] * rb[k][2];
    const double s = std::sqrt((m[2][1] - m[1][2]) * (m[2][1] - m[1][2]) + (m[0][2] - m[2][0]) * (m[0][2] - m[2][0]) +
                               (m[1][0] - m[0][1]) * (m[1][0] - m[0][1])) / 2;
    const double c = (m[0][0] + m[1][1] + m[2][2] - 1) / 2;
    return std::atan2(s, c);
}

// How far `a`'s linear part is from `b`'s: the largest difference of a transformed basis vector
// (a row), relative to `b`'s (at least 1). Scale, sign and shear all show here.
double linear_error(const Mat& a, const Mat& b) {
    double worst = 0;
    for (int i = 0; i < 3; ++i) {
        double d = 0, lb = 0;
        for (int k = 0; k < 3; ++k) {
            const double x = a[static_cast<size_t>(i * 4 + k)] - b[static_cast<size_t>(i * 4 + k)];
            d += x * x;
            lb += b[static_cast<size_t>(i * 4 + k)] * b[static_cast<size_t>(i * 4 + k)];
        }
        const double e = std::sqrt(d) / std::max(1.0, std::sqrt(lb));
        if (!(e <= worst)) worst = e;  // NaN wins
    }
    return worst;
}

double position_error(const Mat& a, const Mat& b) {
    return std::sqrt((a[12] - b[12]) * (a[12] - b[12]) + (a[13] - b[13]) * (a[13] - b[13]) + (a[14] - b[14]) * (a[14] - b[14]));
}

// A linear curve keyed at `times` (strictly increasing) with `dim` floats per key: sampled at
// a key it returns that key's values (granny::sample, degree 1).
granny::Curve linear_curve(const std::vector<float>& times, std::vector<float> controls, int dim) {
    granny::Curve c;
    c.fmt = granny::F_K32fC32f;
    c.degree = 1;
    c.dim = dim;
    // A channel that holds still (most sizes do) is one key: a clip has hundreds of joints.
    const size_t d = static_cast<size_t>(dim);
    bool still = controls.size() >= d;
    for (size_t i = d; i < controls.size() && still; ++i) still = std::fabs(controls[i] - controls[i % d]) <= 1e-6f;
    if (still) {
        controls.resize(d);
        controls.shrink_to_fit();
        c.knots = {times.empty() ? 0.0f : times.front()};
        c.controls = std::move(controls);
        return c;
    }
    c.knots = times;
    c.controls = std::move(controls);
    return c;
}

} // namespace

std::vector<JointMatrix> clip_world_pose(const ModelPreview& model, size_t clip, float t) {
    if (clip >= model.animClips.size()) return worlds_at(model.joints, std::vector<const granny::Track*>(model.joints.size()), {}, {}, {}, t);
    return worlds_at(model.joints, tracks_of(model.joints, model.animClips[clip]), {}, {}, {}, t);
}

ClipRebaseReport rebase_clips(ModelPreview& model, const std::vector<ModelJoint>& authored, const std::vector<Mat>& pre,
                              int fps, const std::vector<std::array<double, 3>>& passed,
                              const std::vector<std::array<double, 3>>& places) {
    ClipRebaseReport rep;
    if (model.animClips.empty() || authored.empty()) return rep;
    const std::vector<Mat> no_pre;
    const std::vector<Mat>& pre_ok = pre.size() == authored.size() ? pre : no_pre;
    const Sizes no_sizes;
    const Sizes& passed_ok =
        passed.size() == authored.size() && !std::all_of(passed.begin(), passed.end(), is_one) ? passed : no_sizes;
    const Sizes& places_ok =
        places.size() == authored.size() && !std::all_of(places.begin(), places.end(), is_one) ? places : no_sizes;
    // Per authored joint: a joint above it passes a size on (its place is stretched), and that
    // stretch can be uneven (then it turns with every animated joint on the way down).
    std::vector<char> sized_above(authored.size(), 0), uneven(authored.size(), 0);
    std::vector<double> even(authored.size(), 1.0);  // while not uneven: the size a joint hands down
    if (!passed_ok.empty()) {
        std::vector<char> done(authored.size(), 0);
        auto solve = [&](auto&& self, size_t a) -> void {
            if (done[a]) return;
            done[a] = 1;
            const std::array<double, 3>& s = passed_ok[a];
            uneven[a] = s[0] != s[1] || s[1] != s[2];
            even[a] = s[0];
            const int p = parent_of(authored, a);
            if (p < 0) return;
            self(self, static_cast<size_t>(p));
            sized_above[a] = sized_above[static_cast<size_t>(p)] || !is_one(passed_ok[static_cast<size_t>(p)]);
            uneven[a] = uneven[a] || uneven[static_cast<size_t>(p)];
            even[a] *= even[static_cast<size_t>(p)];
        };
        for (size_t a = 0; a < authored.size(); ++a) solve(solve, a);
    }
    const size_t n = model.joints.size(), na = authored.size();

    // Each joint's authored counterpart by name (the first of a name).
    std::unordered_map<std::string, size_t> authored_index;
    for (size_t i = 0; i < na; ++i) authored_index.emplace(authored[i].name, i);
    std::vector<long> src(n, -1);
    for (size_t j = 0; j < n; ++j)
        if (auto it = authored_index.find(model.joints[j].name); it != authored_index.end()) src[j] = static_cast<long>(it->second);

    // The authored joints between a joint and its new parent, each side up to (not including)
    // their common ancestor: `up` from the joint, `down` from the new parent, both child first.
    // The joint's new local is up[0] * up[1] * ... times the inverse of down[0] * down[1] * ...
    // (row vectors): everything above the common ancestor cancels, and only the new parent's
    // own side is ever inverted (nothing, when it is an ancestor: a fold, the eyes).
    auto chain = [&](long a) {
        std::vector<long> c;
        for (size_t guard = 0; a >= 0 && guard <= na; ++guard) {
            c.push_back(a);
            a = parent_of(authored, static_cast<size_t>(a));
        }
        return c;
    };
    std::vector<std::vector<long>> up(n), down(n);
    std::vector<char> changed(n, 0);
    std::vector<std::array<double, 3>> grow(n, {0, 0, 0});  // not 0: all that changes on a joint is its place, by these factors
    bool any_changed = false;
    for (size_t j = 0; j < n; ++j) {
        if (src[j] < 0) continue;
        const long a = src[j];
        const int p = parent_of(model.joints, j);
        const long b = p >= 0 ? src[static_cast<size_t>(p)] : -1;
        if (p >= 0 && b < 0) continue;  // a parent the clips never knew: left as it is
        const bool same_parent = parent_of(authored, static_cast<size_t>(a)) == b;
        const bool has_pre = (!pre_ok.empty() && !is_identity(pre_ok[static_cast<size_t>(a)])) || sized_above[static_cast<size_t>(a)] ||
                             (!places_ok.empty() && !is_one(places_ok[static_cast<size_t>(a)]));
        if (same_parent && !has_pre) continue;  // its local is the clip's local: the track stays as it is
        changed[j] = 1;
        any_changed = true;
        if (same_parent && b >= 0 && (pre_ok.empty() || is_identity(pre_ok[static_cast<size_t>(a)])) &&
            !uneven[static_cast<size_t>(b)])
            for (size_t k = 0; k < 3; ++k)
                grow[j][k] = even[static_cast<size_t>(b)] * (places_ok.empty() ? 1.0 : places_ok[static_cast<size_t>(a)][k]);
        const std::vector<long> ca = chain(a), cb = chain(b);
        for (long x : ca) {
            if (std::find(cb.begin(), cb.end(), x) != cb.end()) break;
            up[j].push_back(x);
        }
        for (long x : cb) {
            if (std::find(ca.begin(), ca.end(), x) != ca.end()) break;
            down[j].push_back(x);
        }
    }
    // Tracks of authored joints the skeleton no longer has (folded, pruned): left in place, the
    // writer ignores them; counted for the report (a prune alone changes no relation, but counts).
    for (const granny::Anim& clip : model.animClips) {
        if (!clip.valid || clip.duration <= 0.0f) continue;
        for (const granny::Track& t : clip.tracks)
            if (authored_index.count(t.name) &&
                std::none_of(model.joints.begin(), model.joints.end(), [&](const ModelJoint& j) { return j.name == t.name; }))
                ++rep.orphaned;
    }
    if (!any_changed) return rep;

    // The local a changed joint should have, from the authored locals at one instant.
    // `singular` is set when the new parent's side cannot be inverted (the result is then finite
    // but wrong: the inverse is taken as the identity).
    auto rebased_local = [&](size_t j, const std::vector<Mat>& al, bool& singular) {
        Mat seg_up = identity(), seg_down = identity();
        for (long x : up[j]) seg_up = mul(seg_up, al[static_cast<size_t>(x)]);
        for (long x : down[j]) seg_down = mul(seg_down, al[static_cast<size_t>(x)]);
        singular = false;
        if (down[j].empty()) return seg_up;
        Mat inv;
        singular = !inverse(seg_down, inv);
        return mul(seg_up, inv);
    };

    // A changed joint none of whose path is animated keeps its new static bind local -- but only
    // where that is the local the clip wants (VRChat's re-derived bind has unit scale, say);
    // elsewhere it gets a constant track like any re-keyed joint.
    std::vector<char> needs_static(n, 0);
    {
        const std::vector<Mat> al = locals_at(authored, {}, pre_ok, passed_ok, places_ok, 0.0f);
        for (size_t j = 0; j < n; ++j) {
            if (!changed[j]) continue;
            bool singular = false;
            const Mat want = rebased_local(j, al, singular);
            const Mat have = to_matrix(sample_local(model.joints[j], nullptr, 0.0f));
            needs_static[j] = singular || !finite(want) || !(position_error(have, want) <= 0.1 * kClipRebasePositionTolerance) ||
                              !(linear_error(have, want) <= 0.1 * kClipRebaseLinearTolerance);
        }
    }

    double worst = 1;  // the worst joint, by how far past its tolerance each measure is
    for (granny::Anim& clip : model.animClips) {
        if (!clip.valid || clip.duration <= 0.0f) continue;
        const std::vector<const granny::Track*> atracks = tracks_of(authored, clip);
        // Where the stretch a joint hands down turns in this clip: an uneven stretch from above
        // and an animated joint to turn it, there or further up.
        std::vector<char> turning(na, 0);
        if (!passed_ok.empty()) {
            std::vector<char> done(na, 0);
            auto solve = [&](auto&& self, size_t a) -> void {
                if (done[a]) return;
                done[a] = 1;
                const int p = parent_of(authored, a);
                if (p < 0) return;
                self(self, static_cast<size_t>(p));
                turning[a] = turning[static_cast<size_t>(p)] || (uneven[static_cast<size_t>(p)] && atracks[a] != nullptr);
            };
            for (size_t a = 0; a < na; ++a) solve(solve, a);
        }
        // Joints whose new local moves: a changed relation with an animated joint on its path, or
        // a place on a parent whose stretch turns.
        std::vector<size_t> bake;
        std::vector<char> stretched(n, 0);
        for (size_t j = 0; j < n; ++j) {
            if (!changed[j]) continue;
            if (grow[j][0] != 0 && !needs_static[j]) {  // the bind has the new place already
                const granny::Track* t = atracks[static_cast<size_t>(src[j])];
                stretched[j] = t && !t->pos.controls.empty();
                continue;
            }
            bool animated = false;
            for (const std::vector<long>* side : {&up[j], &down[j]})
                for (long x : *side) {
                    const int px = parent_of(authored, static_cast<size_t>(x));
                    animated = animated || atracks[static_cast<size_t>(x)] != nullptr || (px >= 0 && turning[static_cast<size_t>(px)]);
                }
            if (animated) bake.push_back(j);
        }
        // The writer emits a clip only when a track names a joint (clip_emits_animation): one that
        // animates none of the kept skeleton, and needs no new track, has no samples to hold to
        // the contract. One it emits also gets a constant track on every changed joint whose
        // static bind local is not the one the clip wants.
        bool emits = !bake.empty();
        const bool any_stretched = std::find(stretched.begin(), stretched.end(), 1) != stretched.end();
        for (const granny::Track& t : clip.tracks)
            emits = emits || std::any_of(model.joints.begin(), model.joints.end(), [&](const ModelJoint& j) { return j.name == t.name; });
        if (emits)
            for (size_t j = 0; j < n; ++j)
                if (needs_static[j] && std::find(bake.begin(), bake.end(), j) == bake.end()) bake.push_back(j);
        std::sort(bake.begin(), bake.end());
        if (!emits) continue;
        // The clip as authored: its tracks are replaced below, and the contract is checked against it.
        const granny::Anim original = clip;
        const std::vector<const granny::Track*> otracks = tracks_of(authored, original);
        const std::vector<float> times = exportgltf::animation_sample_times(clip.duration, fps);
        if (any_stretched) {
            for (size_t j = 0; j < n; ++j) {
                if (!stretched[j]) continue;
                for (granny::Track& t : clip.tracks) {
                    if (t.name != model.joints[j].name) continue;
                    for (size_t c = 0; c < t.pos.controls.size(); ++c)
                        t.pos.controls[c] = static_cast<float>(t.pos.controls[c] * grow[j][c % 3]);
                    ++rep.stretched;
                }
            }
            if (bake.empty()) ++rep.clips;
        }

        if (!bake.empty()) {
            std::vector<float> knots;  // strictly increasing (as the writer's times are)
            for (float t : times)
                if (knots.empty() || t > knots.back()) knots.push_back(t);
            std::vector<std::vector<float>> tv(bake.size()), rv(bake.size()), sv(bake.size());
            for (float t : knots) {
                const std::vector<Mat> al = locals_at(authored, otracks, pre_ok, passed_ok, places_ok, t);
                for (size_t b = 0; b < bake.size(); ++b) {
                    bool singular = false;
                    const Mat local = rebased_local(bake[b], al, singular);
                    if (singular) ++rep.singular;
                    Trs x = from_matrix(local, 0);  // a reflection always on X: the keys interpolate
                    std::vector<float>& r = rv[b];
                    if (r.size() >= 4) {  // one hemisphere from key to key: the linear blend between keys stays short
                        const double d = x.quat[0] * r[r.size() - 4] + x.quat[1] * r[r.size() - 3] + x.quat[2] * r[r.size() - 2] +
                                         x.quat[3] * r[r.size() - 1];
                        if (d < 0)
                            for (double& q : x.quat) q = -q;
                    }
                    for (int k = 0; k < 3; ++k) tv[b].push_back(static_cast<float>(x.pos[k]));
                    for (int k = 0; k < 4; ++k) r.push_back(static_cast<float>(x.quat[k]));
                    for (int k = 0; k < 9; ++k) sv[b].push_back(k % 4 == 0 ? static_cast<float>(x.scale[k / 4]) : 0.0f);
                }
            }
            // Each re-keyed joint's track replaces its old one in place (every track of that name), or is
            // added when the joint had none; every other track stays as it was.
            std::vector<granny::Track> rebased(bake.size());
            for (size_t b = 0; b < bake.size(); ++b) {
                granny::Track& t = rebased[b];
                t.name = model.joints[bake[b]].name;
                for (const std::vector<float>* v : {&tv[b], &rv[b], &sv[b]})
                    for (float f : *v) rep.non_finite = rep.non_finite || !std::isfinite(f);
                t.pos = linear_curve(knots, std::move(tv[b]), 3);
                t.ori = linear_curve(knots, std::move(rv[b]), 4);
                t.sca = linear_curve(knots, std::move(sv[b]), 9);
            }
            std::vector<granny::Track> tracks = std::move(clip.tracks);
            std::vector<char> placed(bake.size(), 0);
            for (granny::Track& t : tracks)
                for (size_t b = 0; b < bake.size(); ++b)
                    if (t.name == rebased[b].name) {
                        t = rebased[b];
                        placed[b] = 1;
                    }
            for (size_t b = 0; b < bake.size(); ++b)
                if (!placed[b]) tracks.push_back(std::move(rebased[b]));
            clip.tracks = std::move(tracks);
            ++rep.clips;
            rep.baked += bake.size();
        }

        // The contract, for every clip the writer emits once any relation changed (one that needed
        // no new track too): every kept joint, at every sample the writer takes, has the whole world transform
        // the clip gives it on the authored skeleton -- origin, rotation, scale, sign and shear.
        const std::vector<const granny::Track*> ftracks = tracks_of(model.joints, clip);
        for (float t : times) {
            const std::vector<Mat> aw = worlds_at(authored, otracks, pre_ok, passed_ok, places_ok, t);
            const std::vector<Mat> fw = worlds_at(model.joints, ftracks, {}, {}, {}, t);
            for (size_t j = 0; j < n; ++j) {
                if (src[j] < 0) continue;
                const Mat& a = aw[static_cast<size_t>(src[j])];
                double dp = position_error(fw[j], a), dr = rotation_error(fw[j], a), dl = linear_error(fw[j], a);
                if (!std::isfinite(dp) || !std::isfinite(dr) || !std::isfinite(dl) || !finite(fw[j]) || !finite(a)) {
                    rep.non_finite = true;
                    dp = dr = dl = INFINITY;
                }
                rep.max_position_error = std::max(rep.max_position_error, dp);
                rep.max_rotation_error = std::max(rep.max_rotation_error, dr);
                rep.max_linear_error = std::max(rep.max_linear_error, dl);
                const double badness = std::max({dp / kClipRebasePositionTolerance, dr / kClipRebaseRotationTolerance,
                                                  dl / kClipRebaseLinearTolerance});
                if (badness > worst) {
                    worst = badness;
                    rep.worst = clip.name + " " + model.joints[j].name;
                }
            }
        }
    }
    return rep;
}

} // namespace castlemist::ripper
