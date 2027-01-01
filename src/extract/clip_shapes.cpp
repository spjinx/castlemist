/// @file
/// @brief A model's blend shapes as its clips move them (clip_shapes.h).

#include "castlemist/extract/clip_shapes.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::extract {

namespace {

constexpr float kLeastWeight = 1e-6f;    // the client leaves a smaller one out
constexpr float kLeastChange = 0.001f;   // and does not make a mesh again for less
constexpr uint32_t kFvfPackedFrame = 0x80;

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void cross(const float a[3], const float b[3], float out[3]) {
    const float r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    std::copy_n(r, 3, out);
}
bool unit(float v[3]) {
    const float l = std::sqrt(dot(v, v));
    if (!(l > 1e-8f)) return false;
    for (int k = 0; k < 3; ++k) v[k] /= l;
    return true;
}

float track_at(const castlemist::granny::Curve& c, float seconds) {
    if (!c.knots.empty()) seconds = std::min(seconds, c.knots.back());   // a spline runs on past its last key
    float v = 0;
    castlemist::granny::sample(c, seconds, &v, 1);
    return std::isfinite(v) ? v : 0.0f;
}

bool varies(const castlemist::granny::Curve& c) {
    if (c.knots.size() <= 1 || c.dim <= 0) return false;
    const size_t dim = static_cast<size_t>(c.dim);
    for (size_t i = dim; i < c.controls.size(); i += dim)
        if (std::fabs(c.controls[i] - c.controls[0]) >= kLeastChange) return true;
    return false;
}

} // namespace

std::vector<std::string> shape_names(const castlemist::model::Mesh& mesh) {
    std::vector<std::string> out;
    std::map<std::string, int> uses;
    for (const auto& t : mesh.morphTargets) {
        std::string name = t.name.empty() ? castlemist::model::labelName64(t.token) : t.name;
        if (name.empty()) name = "shape";
        // The stored name keeps twelve letters and no lone digit, so two shapes of a mesh can
        // read the same ("blow1", "blow2"); Blender and Unity want them apart.
        if (const int k = ++uses[name]; k > 1) name += " " + std::to_string(k);
        out.push_back(std::move(name));
    }
    return out;
}

std::shared_ptr<const FileShapes> file_shapes(const castlemist::model::Mesh& mesh) {
    if (mesh.morphTargets.empty()) return nullptr;
    const auto nothing = [](const float v[3]) { return v[0] == 0 && v[1] == 0 && v[2] == 0; };
    auto out = std::make_shared<FileShapes>();
    out->packedFrame = (mesh.fvf & kFvfPackedFrame) != 0;
    const std::vector<std::string> names = shape_names(mesh);
    std::vector<uint32_t> place(mesh.vertices.size(), 0);
    for (size_t k = 0; k < mesh.morphTargets.size(); ++k) {
        const auto& t = mesh.morphTargets[k];
        std::map<uint32_t, ShapeOffset> moves;
        for (const auto& v : t.positions)
            if (v.index < place.size() && !nothing(v.v)) std::copy_n(v.v, 3, moves[v.index].place);
        for (const auto& v : t.normals)
            if (v.index < place.size() && !nothing(v.v)) std::copy_n(v.v, 3, moves[v.index].normal);
        if (moves.empty()) continue;
        for (const auto& [vertex, move] : moves) place[vertex] = 1;
        // Files before V47 keep the name alone.
        out->shapes.push_back({t.token ? t.token : castlemist::model::tokenizeBoneName(t.name), names[k],
                               {moves.begin(), moves.end()}});
    }
    if (out->shapes.empty()) return nullptr;
    for (uint32_t v = 0; v < place.size(); ++v)
        if (place[v]) {
            place[v] = static_cast<uint32_t>(out->vertices.size());
            out->vertices.push_back(v);
        }
    for (FileShapes::Shape& s : out->shapes)
        for (auto& [at, move] : s.moves) at = place[at];
    return out;
}

// ---- the clips' weights ----------------------------------------------------------------

void ClipShapeWeights::add(const castlemist::granny::Anim& clip, float seconds, float strength) {
    if (!(strength > 0) || !std::isfinite(seconds)) return;
    for (const castlemist::granny::ShapeTrack& t : clip.shapeTracks) {
        if (t.track >= clip.vectorTracks.size()) continue;
        auto it = std::find_if(sums_.begin(), sums_.end(), [&](const Sum& s) { return s.token == t.token; });
        if (it == sums_.end()) it = sums_.insert(it, Sum{t.token});
        it->value += strength * track_at(clip.vectorTracks[t.track].curve, seconds);
        it->strength += strength;
    }
}

float ClipShapeWeights::of(uint64_t token) const {
    for (const Sum& s : sums_)
        if (s.token == token) return s.strength > 0 ? s.value / s.strength : 0.0f;
    return 0.0f;
}

bool clips_touch_shapes(const std::vector<castlemist::model::AnimClip>& clips) {
    return std::any_of(clips.begin(), clips.end(), [](const auto& c) { return !c.morphGroups.empty(); });
}

// ---- the model's shapes ----------------------------------------------------------------

void ModelShapes::add(std::shared_ptr<const FileShapes> shapes) {
    any_ = any_ || shapes;
    const size_t n = shapes ? shapes->shapes.size() : 0;
    meshes_.push_back({std::move(shapes), std::vector<float>(n, 0.0f)});
}

void ModelShapes::hold(const std::string& name, float weight) {
    if (!std::isfinite(weight)) return;
    for (HeldShape& h : held_)
        if (h.name == name) {
            h.weight = weight;
            return;
        }
    held_.push_back({name, weight});
}

const std::vector<size_t>& ModelShapes::update(const ClipShapeWeights& clips) {
    changed_.clear();
    if (!any_) return changed_;
    for (size_t m = 0; m < meshes_.size(); ++m) {
        Mesh& mesh = meshes_[m];
        if (!mesh.shapes) continue;
        bool changed = false;
        next_.resize(mesh.now.size());
        for (size_t i = 0; i < mesh.now.size(); ++i) {
            const FileShapes::Shape& s = mesh.shapes->shapes[i];
            const auto held = std::find_if(held_.begin(), held_.end(), [&](const HeldShape& h) { return h.name == s.name; });
            float w = held != held_.end() ? held->weight : clips.of(s.token);
            if (std::fabs(w) < kLeastWeight) w = 0;
            next_[i] = w;
            // Back to 0, and what a hand sets, exactly: a picture at rest is the file's own.
            changed = changed || (w == 0 || held != held_.end() ? w != mesh.now[i] : std::fabs(w - mesh.now[i]) >= kLeastChange);
        }
        if (!changed) continue;
        mesh.now = next_;
        changed_.push_back(m);
    }
    return changed_;
}

float ModelShapes::weight(const std::string& name) const {
    for (const Mesh& m : meshes_)
        for (size_t i = 0; i < m.now.size(); ++i)
            if (m.shapes->shapes[i].name == name) return m.now[i];
    return 0.0f;
}

void ModelShapes::at_rest(size_t mesh) {
    if (mesh < meshes_.size()) std::fill(meshes_[mesh].now.begin(), meshes_[mesh].now.end(), 0.0f);
}

bool ModelShapes::moved_by(const castlemist::granny::Anim& clip) const {
    if (!any_) return false;
    return std::any_of(clip.shapeTracks.begin(), clip.shapeTracks.end(), [&](const castlemist::granny::ShapeTrack& t) {
        return t.track < clip.vectorTracks.size() && varies(clip.vectorTracks[t.track].curve) &&
               std::any_of(meshes_.begin(), meshes_.end(), [&](const Mesh& m) {
                   return m.shapes && std::any_of(m.shapes->shapes.begin(), m.shapes->shapes.end(),
                                                  [&](const FileShapes::Shape& s) { return s.token == t.token; });
               });
    });
}

const std::vector<ShapeOffset>& ModelShapes::offsets(size_t mesh) {
    const FileShapes* f = shapes(mesh);
    sum_.assign(f ? f->vertices.size() : 0, {});
    if (!f) return sum_;
    for (size_t i = 0; i < f->shapes.size(); ++i) {
        const float w = meshes_[mesh].now[i];
        if (w == 0) continue;
        for (const auto& [at, move] : f->shapes[i].moves)
            for (int k = 0; k < 3; ++k) {
                sum_[at].place[k] += w * move.place[k];
                sum_[at].normal[k] += w * move.normal[k];
            }
    }
    return sum_;
}

// ---- the vertices ----------------------------------------------------------------------

void turn_packed_frame(float n[3], float t[3], float b[3], const float add[3]) {
    float side[3], turned[3], b2[3], t2[3];
    cross(n, t, side);
    const float sign = dot(side, b) < 0 ? -1.0f : 1.0f;   // a mirrored texture
    for (int k = 0; k < 3; ++k) turned[k] = n[k] + add[k];
    if (!unit(turned)) return;
    cross(turned, t, b2);
    if (!unit(b2)) return;
    cross(b2, turned, t2);
    for (int k = 0; k < 3; ++k) {
        n[k] = turned[k];
        t[k] = t2[k];
        b[k] = b2[k] * sign;
    }
}

void shape_vertex(GVertex& v, const ShapeOffset& o, bool packedFrame) {
    v.px += o.place[0]; v.py += o.place[1]; v.pz += o.place[2];
    if (o.normal[0] == 0 && o.normal[1] == 0 && o.normal[2] == 0) return;
    if (packedFrame) {
        turn_packed_frame(&v.nx, &v.tx, &v.bx, o.normal);
        return;
    }
    v.nx += o.normal[0]; v.ny += o.normal[1]; v.nz += o.normal[2];
}

void shape_raw_vertex(uint8_t* at, const ShapeVertexLayout& layout, const ShapeOffset& o) {
    const auto add = [&](int offset, const float by[3]) {
        if (offset < 0) return;
        float f[3];
        std::memcpy(f, at + offset, sizeof f);
        for (int k = 0; k < 3; ++k) f[k] += by[k];
        std::memcpy(at + offset, f, sizeof f);
    };
    add(layout.place, o.place);
    if (o.normal[0] == 0 && o.normal[1] == 0 && o.normal[2] == 0) return;
    add(layout.normal, o.normal);
    if (layout.packedFrame < 0) return;
    uint8_t* bytes = at + layout.packedFrame;
    float frame[3][3];
    for (int v = 0; v < 3; ++v) {
        for (int k = 0; k < 3; ++k) frame[v][k] = static_cast<float>(bytes[v * 4 + 2 - k]) * (2.0f / 255.0f) - 1.0f;
        unit(frame[v]);
    }
    turn_packed_frame(frame[0], frame[1], frame[2], o.normal);
    for (int v = 0; v < 3; ++v)
        for (int k = 0; k < 3; ++k)
            bytes[v * 4 + 2 - k] = static_cast<uint8_t>(std::lround(std::clamp(frame[v][k] * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f));
}

} // namespace castlemist::extract
