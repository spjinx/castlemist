#include "castlemist/ripper/face_morphs.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>

#include "castlemist/format/content_schema.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::ripper {
namespace {

using Mat = std::array<double, 16>;  // row-major, row vectors: p' = p * M

Mat identity() {
    Mat m{};
    m[0] = m[5] = m[10] = m[15] = 1;
    return m;
}

Mat mul(const Mat& a, const Mat& b) {  // a first, then b
    Mat r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k) r[i * 4 + j] += a[i * 4 + k] * b[k * 4 + j];
    return r;
}

Mat translate(double x, double y, double z) {
    Mat m = identity();
    m[12] = x; m[13] = y; m[14] = z;
    return m;
}

Mat scale(double x, double y, double z) {
    Mat m{};
    m[0] = x; m[5] = y; m[10] = z; m[15] = 1;
    return m;
}

Mat rotate_x(double degrees) {  // positive moves a point in front (-Y) upward (-Z)
    const double a = degrees * 3.14159265358979323846 / 180.0, c = std::cos(a), s = std::sin(a);
    Mat m = identity();
    // row vector: y' = y*c - z*s, z' = y*s + z*c
    m[5] = c; m[6] = s;
    m[9] = -s; m[10] = c;
    return m;
}

// One bone's part in a face key (blinks and visemes). Model axes: X = the
// character's left, -Y = forward (the face), -Z = up. `out` moves away from the
// face's centre line (mirrored for left / right bones).
struct Edit {
    const char* joint;
    std::array<double, 3> scale{1, 1, 1};
    double rot_x = 0;                     // degrees, about the bone's pivot
    std::array<double, 3> move{0, 0, 0};  // model units (GW2 inches)
    double out = 0;
};

// A move grows with the head (`size`), so a key does as much on a big face as on a small one.
Mat edit_matrix(const Edit& e, const ModelJoint& j, double centre_x, double size) {
    const double cx = j.pos[0], cy = j.pos[1], cz = j.pos[2];
    const double side = j.pos[0] >= centre_x ? 1.0 : -1.0;
    Mat m = translate(-cx, -cy, -cz);
    m = mul(m, scale(e.scale[0], e.scale[1], e.scale[2]));
    m = mul(m, rotate_x(e.rot_x));
    m = mul(m, translate(cx + size * (e.move[0] + side * e.out), cy + size * e.move[1], cz + size * e.move[2]));
    return m;
}

// A shape key: every joint's effective deformation (its own edit, then its
// parents'), and whether it moves at all.
struct Key {
    std::string name;
    float weight;
    std::vector<Mat> eff;
    std::vector<bool> moved;
};

struct Joints {
    const ModelPreview& model;
    std::unordered_map<std::string, int> by_name;
    double centre_x = 0;
};

std::optional<Joints> rig_of(const ModelPreview& model) {
    Joints r{model, {}, 0};
    for (size_t i = 0; i < model.joints.size(); ++i) r.by_name.emplace(model.joints[i].name, static_cast<int>(i));
    const auto head = r.by_name.find("bone:Head");
    if (head == r.by_name.end()) return std::nullopt;
    r.centre_x = model.joints[static_cast<size_t>(head->second)].pos[0];
    return r;
}

Key make_key(const Joints& rig, std::string name, float weight, const std::vector<Edit>& edits) {
    const ModelPreview& model = rig.model;
    Key k{std::move(name), weight, std::vector<Mat>(model.joints.size(), identity()),
          std::vector<bool>(model.joints.size(), false)};
    std::vector<Mat> own(model.joints.size(), identity());
    std::vector<bool> has(model.joints.size(), false);
    for (const Edit& e : edits)
        if (const auto it = rig.by_name.find(e.joint); it != rig.by_name.end()) {
            const size_t j = static_cast<size_t>(it->second);
            own[j] = mul(own[j], edit_matrix(e, model.joints[j], rig.centre_x, model.headSize));
            has[j] = true;
        }
    std::vector<int> done(model.joints.size(), 0);
    std::function<void(size_t)> resolve = [&](size_t ji) {
        if (done[ji]) return;
        done[ji] = 1;
        const int p = model.joints[ji].parent;
        Mat parent = identity();
        bool parent_moved = false;
        if (p >= 0 && static_cast<size_t>(p) < model.joints.size() && static_cast<size_t>(p) != ji) {
            resolve(static_cast<size_t>(p));
            parent = k.eff[static_cast<size_t>(p)];
            parent_moved = k.moved[static_cast<size_t>(p)];
        }
        k.eff[ji] = mul(own[ji], parent);
        k.moved[ji] = has[ji] || parent_moved;
    };
    for (size_t ji = 0; ji < model.joints.size(); ++ji) resolve(ji);
    return k;
}

// Bakes a key through the skin weights into a morph target of the mesh, after the ones it has.
// False when it moves nothing there.
bool bake_key(ModelMeshCPU& mesh, size_t joints, const Key& k) {
    if (!mesh.hasSkin) return false;
    MorphTargetCPU t{k.name, std::vector<float>(mesh.vertices.size() * 3, 0.0f), k.weight};
    bool any = false;
    for (size_t vi = 0; vi < mesh.vertices.size(); ++vi) {
        const GVertex& v = mesh.vertices[vi];
        double sum = 0, out[3] = {0, 0, 0};
        bool moves = false;
        for (int b = 0; b < 4; ++b) {
            if (v.bwt[b] <= 0 || v.bidx[b] >= joints) continue;
            if (k.moved[v.bidx[b]]) moves = true;
            const Mat& m = k.eff[v.bidx[b]];
            const double w = v.bwt[b];
            out[0] += w * (v.px * m[0] + v.py * m[4] + v.pz * m[8] + m[12]);
            out[1] += w * (v.px * m[1] + v.py * m[5] + v.pz * m[9] + m[13]);
            out[2] += w * (v.px * m[2] + v.py * m[6] + v.pz * m[10] + m[14]);
            sum += w;
        }
        if (!moves || sum <= 0) continue;
        const double d[3] = {out[0] / sum - v.px, out[1] / sum - v.py, out[2] / sum - v.pz};
        if (std::fabs(d[0]) + std::fabs(d[1]) + std::fabs(d[2]) < 1e-6) continue;
        for (int c = 0; c < 3; ++c) t.delta[vi * 3 + c] = static_cast<float>(d[c]);
        any = true;
    }
    if (any) mesh.morphs.push_back(std::move(t));
    return any;
}

// The same for every key and mesh. Returns meshes touched.
size_t bake_keys(ModelPreview& model, const std::vector<Key>& keys) {
    size_t touched = 0;
    for (ModelMeshCPU& mesh : model.meshes) {
        bool added = false;
        for (const Key& k : keys) added |= bake_key(mesh, model.joints.size(), k);
        touched += added;
    }
    return touched;
}

// VRChat's own shape keys: blinks for eye tracking and the 15 visemes it
// drives from the voice (Avatar Descriptor > LipSync > Viseme Blend Shape).
// Approximations from the face rig: the jaw opens by turning bone:Jaw about
// its pivot (negative = the chin goes down), the corners move in or out, the
// lips push forward.
struct NamedKey {
    const char* name;
    std::vector<Edit> edits;
};

std::vector<Edit> mouth(double jaw_deg, double corners_out, double lips_fwd, double press = 0) {
    constexpr double fwd = -1, up = -1;
    std::vector<Edit> e = {{"bone:Jaw", {1, 1, 1}, -jaw_deg},
                           {"bone:MouthL", {1, 1, 1}, 0, {0, 0, 0}, corners_out},
                           {"bone:MouthR", {1, 1, 1}, 0, {0, 0, 0}, corners_out}};
    if (lips_fwd != 0 || press != 0) {
        e.push_back({"bone:MouthTop", {1, 1, 1}, 0, {0, lips_fwd * fwd, press * -up}});
        e.push_back({"bone:MouthBot", {1, 1, 1}, 0, {0, lips_fwd * fwd, press * up}});
        e.push_back({"bone:LipMidTopL", {1, 1, 1}, 0, {0, lips_fwd * 0.8 * fwd, press * -up}});
        e.push_back({"bone:LipMidTopR", {1, 1, 1}, 0, {0, lips_fwd * 0.8 * fwd, press * -up}});
        e.push_back({"bone:LipMidBotL", {1, 1, 1}, 0, {0, lips_fwd * 0.8 * fwd, press * up}});
        e.push_back({"bone:LipMidBotR", {1, 1, 1}, 0, {0, lips_fwd * 0.8 * fwd, press * up}});
    }
    return e;
}

const std::vector<NamedKey>& vrchat_keys() {
    static const std::vector<NamedKey> k = {
        {"Blink", {{"bone:EyelidUpperL", {1, 1, 1}, -30}, {"bone:EyelidUpperR", {1, 1, 1}, -30},
                   {"bone:EyelidBotmL", {1, 1, 1}, 8}, {"bone:EyelidBotmR", {1, 1, 1}, 8}}},
        {"Blink_L", {{"bone:EyelidUpperL", {1, 1, 1}, -30}, {"bone:EyelidBotmL", {1, 1, 1}, 8}}},
        {"Blink_R", {{"bone:EyelidUpperR", {1, 1, 1}, -30}, {"bone:EyelidBotmR", {1, 1, 1}, 8}}},
        {"vrc.v_aa", mouth(14, 0.05, 0)},
        {"vrc.v_ch", mouth(6, -0.10, 0.08)},
        {"vrc.v_dd", mouth(8, 0, 0)},
        {"vrc.v_e", mouth(7, 0.15, 0)},
        {"vrc.v_ff", mouth(3, 0.04, 0, 0.04)},
        {"vrc.v_ih", mouth(5, 0.10, 0)},
        {"vrc.v_kk", mouth(7, 0.05, 0)},
        {"vrc.v_nn", mouth(5, 0, 0)},
        {"vrc.v_oh", mouth(11, -0.18, 0.10)},
        {"vrc.v_ou", mouth(6, -0.25, 0.15)},
        {"vrc.v_pp", mouth(0, 0, 0.02, 0.06)},
        {"vrc.v_rr", mouth(5, -0.08, 0.04)},
        {"vrc.v_ss", mouth(3, 0.12, 0)},
        {"vrc.v_th", mouth(5, 0, 0.05)},
    };
    return k;
}

} // namespace

namespace {

constexpr double kLeastScale = 0.1;   // the smallest factor the game lets a region give a bone

// The inverse of a matrix with no projection part; the identity when it has none.
Mat inverse(const Mat& m) {
    const auto minor = [&](int r0, int r1, int c0, int c1) { return m[r0 * 4 + c0] * m[r1 * 4 + c1] - m[r0 * 4 + c1] * m[r1 * 4 + c0]; };
    const double det = m[0] * minor(1, 2, 1, 2) - m[1] * minor(1, 2, 0, 2) + m[2] * minor(1, 2, 0, 1);
    if (std::fabs(det) < 1e-12) return identity();
    Mat r = identity();
    r[0] = minor(1, 2, 1, 2) / det, r[1] = -minor(0, 2, 1, 2) / det, r[2] = minor(0, 1, 1, 2) / det;
    r[4] = -minor(1, 2, 0, 2) / det, r[5] = minor(0, 2, 0, 2) / det, r[6] = -minor(0, 1, 0, 2) / det;
    r[8] = minor(1, 2, 0, 1) / det, r[9] = -minor(0, 2, 0, 1) / det, r[10] = minor(0, 1, 0, 1) / det;
    for (int c = 0; c < 3; ++c) r[12 + c] = -(m[12] * r[c] + m[13] * r[4 + c] + m[14] * r[8 + c]);
    return r;
}

// What the regions at these amounts do to each joint: the size and the place's factors, in the
// joint's own local change. Two regions on one bone multiply.
struct Factors {
    std::array<double, 3> scale{1, 1, 1}, place{1, 1, 1};
};

using Amounts = std::vector<std::pair<uint64_t, float>>;   // region -> the slider's value

std::unordered_map<size_t, Factors> factors_of(const std::vector<ModelJoint>& joints, const FaceRig& rig, const Amounts& amounts) {
    const size_t n = joints.size();
    std::unordered_map<uint64_t, size_t> by_token;
    for (size_t j = 0; j < n; ++j) by_token.emplace(castlemist::model::tokenizeBoneName(joints[j].name), j);
    std::unordered_map<size_t, Factors> change;
    for (const auto& [region, value] : amounts)
        for (const composite::BoneScaleGroup& g : rig.regions) {
            if (g.token != region) continue;
            for (const composite::BoneScaleSub& s : g.subs) {
                const auto j = by_token.find(s.bone);
                if (j == by_token.end()) continue;
                Factors& f = change[j->second];
                const double t = value * (value < 0 ? std::fabs(s.min) : s.max);
                for (size_t k = 0; k < 3; ++k) {
                    f.scale[k] = std::max(kLeastScale, f.scale[k] * (1 + t * s.values[3 + k]));
                    f.place[k] = std::max(kLeastScale, f.place[k] * (1 + t * s.values[6 + k]));
                }
            }
        }
    return change;
}

std::vector<Mat> moved_worlds(const std::vector<ModelJoint>& joints, const std::vector<Mat>& world, const FaceRig& rig,
                              const Amounts& amounts) {
    const size_t n = joints.size();
    const std::unordered_map<size_t, Factors> change = factors_of(joints, rig, amounts);
    if (change.empty()) return world;
    std::vector<Mat> out(n);
    std::vector<bool> done(n, false);
    std::function<void(size_t)> resolve = [&](size_t j) {
        if (done[j]) return;
        done[j] = true;
        const int p = joints[j].parent;
        const bool child = p >= 0 && static_cast<size_t>(p) < n && static_cast<size_t>(p) != j;
        if (child) resolve(static_cast<size_t>(p));
        const auto it = change.find(j);
        Mat local = child ? mul(world[j], inverse(world[static_cast<size_t>(p)])) : world[j];
        if (it != change.end())
            for (size_t r = 0; r < 3; ++r) {
                for (size_t c = 0; c < 3; ++c) local[r * 4 + c] *= it->second.scale[r];
                local[12 + r] *= it->second.place[r];
            }
        out[j] = child ? mul(local, out[static_cast<size_t>(p)]) : local;
    };
    for (size_t j = 0; j < n; ++j) resolve(j);
    return out;
}

float position_of(const std::map<std::string, float>& values, const std::string& slider) {
    const auto v = values.find(slider);
    return v == values.end() ? 0.5f : std::clamp(v->second, 0.0f, 1.0f);
}

// One end of a slider as a shape key. `value` is the slider's value there, `sign` +1 or -1.
struct End {
    const face::Slider* slider;
    int sign;
    float value;
    std::string name() const { return slider->name + (sign > 0 ? '+' : '-'); }
};

std::vector<End> ends_of(const FaceRig& rig) {
    std::vector<End> out;
    for (const face::Slider& s : rig.set.sliders) {
        if (s.high > 0) out.push_back({&s, +1, s.high});
        if (s.low < 0) out.push_back({&s, -1, s.low});
    }
    return out;
}

// The weight (0..1) of that end's key with the slider at `position`.
float end_weight(const End& e, float position) {
    return std::max(0.0f, e.slider->value(position) / e.value);
}

// Every end by its key's name.
std::unordered_map<std::string, End> ends_by_name(const FaceRig& rig) {
    std::unordered_map<std::string, End> out;
    for (End& e : ends_of(rig)) {
        std::string name = e.name();
        out.emplace(std::move(name), e);
    }
    return out;
}

} // namespace

bool FaceRig::has_shape(uint64_t token) const {
    return token && std::any_of(set.sliders.begin(), set.sliders.end(), [token](const face::Slider& s) {
        return !s.region && (s.negative == token || s.positive == token);
    });
}

FaceRig make_face_rig(face::SliderSet set, const composite::CompositeRace& race, int face_index) {
    FaceRig rig;
    rig.set = std::move(set);
    if (face_index < 0 || static_cast<size_t>(face_index) >= race.face_bone_scales.size()) return rig;
    for (const composite::BoneScaleGroup& g : race.face_bone_scales[static_cast<size_t>(face_index)].groups)
        if (std::any_of(rig.set.sliders.begin(), rig.set.sliders.end(), [&](const face::Slider& s) { return s.region == g.token; }))
            rig.regions.push_back(g);
    return rig;
}

std::shared_ptr<const std::vector<face::SliderSet>> face_slider_sets(Gw2Dat& dat) {
    using Sets = std::vector<face::SliderSet>;
    static std::mutex mutex;
    static std::string cached_for;
    static std::shared_ptr<const Sets> cached;
    std::error_code ec;   // the archive may be patched in place under the same path
    const std::string& path = dat.file_info.file_path;
    const std::u8string wide(path.begin(), path.end());
    const std::filesystem::path file(wide);
    const auto bytes = std::filesystem::file_size(file, ec);
    const auto written = std::filesystem::last_write_time(file, ec).time_since_epoch().count();
    const std::string key = path + '|' + std::to_string(bytes) + '|' + std::to_string(written);
    std::lock_guard<std::mutex> lock(mutex);
    if (cached && key == cached_for) return cached;
    Sets found;
    // They are in one of the content packs, whose file ids follow the first one's. The pack it
    // was in when this was written goes first; after a game update the others are looked through.
    constexpr uint32_t kLastSeen = 1282849, kPacks = 512;
    const auto look_in = [&](uint32_t id) {
        try {
            const uint32_t entry = get_by_base_id(dat, id);
            if (entry == 0 || entry > dat.mft_data_list.size()) return false;
            const MftData& e = dat.mft_data_list[entry - 1];
            found = face::parse_slider_sets(read_entry(dat.file_info.file_path, e));
        } catch (const std::exception&) {
        }
        return !found.empty();
    };
    if (!look_in(kLastSeen))
        for (uint32_t id = cschema::CONTENT_ROOT_FILE_ID; id < cschema::CONTENT_ROOT_FILE_ID + kPacks && !look_in(id); ++id) {}
    cached = std::make_shared<const Sets>(std::move(found));
    cached_for = key;
    return cached;
}

int skin_style_of(const face::SliderSet* set, const composite::CompositeRace& race, int physique, int chosen) {
    if (chosen >= 0) return chosen;
    if (!set || physique < 0 || static_cast<size_t>(physique) >= race.body_bone_scale_files.size()) return 0;
    for (const face::Body& b : set->bodies)
        if (b.name == race.body_bone_scale_files[static_cast<size_t>(physique)])
            return b.skin_style < race.skin_styles.size() ? static_cast<int>(b.skin_style) : 0;
    return 0;
}

int skin_style_of(Gw2Dat& dat, const composite::CompositeRace& race, int physique, int chosen) {
    if (chosen >= 0 || physique < 0) return std::max(chosen, 0);
    const auto sets = face_slider_sets(dat);
    const auto it = std::find_if(sets->begin(), sets->end(), [&](const face::SliderSet& s) { return s.race == race.name; });
    return skin_style_of(it == sets->end() ? nullptr : &*it, race, physique, chosen);
}

std::shared_ptr<const FaceRig> load_face_rig(Gw2Dat& dat, const composite::CompositeRace& race, int face_index) {
    const auto sets = face_slider_sets(dat);
    for (const face::SliderSet& s : *sets)
        if (s.race == race.name) return std::make_shared<const FaceRig>(make_face_rig(s, race, face_index));
    return nullptr;
}

static Amounts amounts_of(const FaceRig& rig, const std::map<std::string, float>& values) {
    Amounts amounts;
    for (const face::Slider& s : rig.set.sliders)
        if (const float v = s.value(position_of(values, s.name)); s.region && v != 0) amounts.emplace_back(s.region, v);
    return amounts;
}

std::vector<std::array<double, 16>> face_worlds(const std::vector<ModelJoint>& joints, const std::vector<std::array<double, 16>>& world,
                                                const FaceRig& rig, const std::map<std::string, float>& values) {
    return moved_worlds(joints, world, rig, amounts_of(rig, values));
}

std::vector<std::array<double, 3>> face_place_factors(const std::vector<ModelJoint>& joints, const FaceRig& rig,
                                                      const std::map<std::string, float>& values) {
    std::vector<std::array<double, 3>> out(joints.size(), {1, 1, 1});
    for (const auto& [joint, f] : factors_of(joints, rig, amounts_of(rig, values))) out[joint] = f.place;
    return out;
}

std::vector<std::pair<uint64_t, float>> face_shape_weights(const FaceRig& rig, const std::map<std::string, float>& values) {
    std::vector<std::pair<uint64_t, float>> out;
    for (const face::Slider& s : rig.set.sliders) {
        const float v = s.value(position_of(values, s.name));
        if (s.region || v == 0) continue;
        if (!s.positive) out.emplace_back(s.negative, v);
        else out.emplace_back(v > 0 ? s.positive : s.negative, std::fabs(v));
    }
    return out;
}

std::vector<float> face_morph_weights(const ModelMeshCPU& mesh, const FaceRig& rig, const std::map<std::string, float>& values) {
    const std::unordered_map<std::string, End> ends = ends_by_name(rig);
    std::vector<float> out;
    for (const MorphTargetCPU& t : mesh.morphs) {
        const auto e = ends.find(t.name);
        out.push_back(e == ends.end() ? t.weight : end_weight(e->second, position_of(values, e->second.slider->name)));
    }
    return out;
}

std::map<std::string, float> face_slider_reach(const ModelPreview& model, const FaceRig& rig) {
    const std::unordered_map<std::string, End> ends = ends_by_name(rig);
    std::map<std::string, float> out;
    for (const face::Slider& s : rig.set.sliders) out[s.name] = 0.0f;
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (mesh.uvDiscarded || mesh.morphs.empty()) continue;
        std::vector<bool> drawn(mesh.vertices.size(), false);
        for (const uint32_t i : mesh.indices)
            if (i < drawn.size()) drawn[i] = true;
        for (const MorphTargetCPU& t : mesh.morphs) {
            const auto e = ends.find(t.name);
            if (e == ends.end() || t.delta.size() != mesh.vertices.size() * 3) continue;
            float& best = out[e->second.slider->name];
            for (size_t v = 0; v < drawn.size(); ++v) {
                if (!drawn[v]) continue;
                const float* d = &t.delta[v * 3];
                best = std::max(best, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
            }
        }
    }
    return out;
}

void keep_face_shapes(ModelPreview& model, const FaceRig* rig) {
    for (ModelMeshCPU& mesh : model.meshes)
        std::erase_if(mesh.morphs, [&](const MorphTargetCPU& t) { return t.token && (!rig || !rig->has_shape(t.token)); });
}

size_t add_face_morphs(ModelPreview& model, const FaceRig& rig, const std::map<std::string, float>& values, bool as_made) {
    const std::vector<End> ends = ends_of(rig);
    // Where a region has the joints, and what that does to a vertex on each of them.
    std::vector<Mat> world;
    for (const ModelJoint& j : model.joints) {
        Mat inv;
        std::copy(std::begin(j.invWorld), std::end(j.invWorld), inv.begin());
        world.push_back(inverse(inv));
    }
    std::vector<Key> region_keys;
    std::vector<size_t> key_of(ends.size(), SIZE_MAX);
    const auto weight = [&](const End& e) { return as_made ? 0.0f : end_weight(e, position_of(values, e.slider->name)); };
    for (size_t i = 0; i < ends.size(); ++i) {
        const End& e = ends[i];
        if (!e.slider->region) continue;
        const std::vector<Mat> now = moved_worlds(model.joints, world, rig, {{e.slider->region, e.value}});
        Key k{e.name(), weight(e), {}, {}};
        for (size_t j = 0; j < world.size(); ++j) {
            k.eff.push_back(mul(inverse(world[j]), now[j]));
            k.moved.push_back(now[j] != world[j]);
        }
        key_of[i] = region_keys.size();
        region_keys.push_back(std::move(k));
    }
    size_t touched = 0;
    for (ModelMeshCPU& mesh : model.meshes) {
        std::vector<MorphTargetCPU> game;   // the file's own shapes: each becomes a key or goes
        for (MorphTargetCPU& t : mesh.morphs)
            if (t.token) game.push_back(std::move(t));
        std::erase_if(mesh.morphs, [](const MorphTargetCPU& t) { return t.token != 0; });
        const size_t before = mesh.morphs.size();
        for (size_t i = 0; i < ends.size(); ++i) {
            const End& e = ends[i];
            if (e.slider->region) {
                bake_key(mesh, model.joints.size(), region_keys[key_of[i]]);
                continue;
            }
            const bool pair = e.slider->positive != 0;
            const uint64_t token = pair && e.sign > 0 ? e.slider->positive : e.slider->negative;
            const float at = pair ? std::fabs(e.value) : e.value;
            for (const MorphTargetCPU& t : game) {
                if (t.token != token || t.delta.size() != mesh.vertices.size() * 3) continue;
                MorphTargetCPU key{e.name(), t.delta, weight(e)};
                for (float& d : key.delta) d *= at;
                if (std::any_of(key.delta.begin(), key.delta.end(), [](float d) { return d != 0; })) mesh.morphs.push_back(std::move(key));
                break;
            }
        }
        touched += mesh.morphs.size() > before;
    }
    return touched;
}

size_t add_vrchat_face_keys(ModelPreview& model) {
    const std::optional<Joints> rig = rig_of(model);
    if (!rig) return 0;
    std::vector<Key> keys;
    for (const NamedKey& nk : vrchat_keys()) keys.push_back(make_key(*rig, nk.name, 0, nk.edits));
    return bake_keys(model, keys);
}

const std::vector<std::string>& vrchat_face_key_names() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> n;
        for (const NamedKey& k : vrchat_keys()) n.push_back(k.name);
        return n;
    }();
    return names;
}

} // namespace castlemist::ripper
