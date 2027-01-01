/// @file
/// @brief A model as a small .obj for RefOBJ (castlemist/exportgltf/simple_obj.h).

#include "castlemist/exportgltf/simple_obj.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <map>
#include <queue>
#include <unordered_map>

#include "castlemist/core/write_atomic.h"
#include "castlemist/exportgltf/blend_mode.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/model_looks.h"
#include "castlemist/extract/model_types.h"

namespace castlemist::exportgltf {
namespace {

namespace ex = castlemist::extract;

constexpr double kGrid = 10000;   // the file has a tenth of a millimetre

struct V3 {
    double x = 0, y = 0, z = 0;
    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(double s) const { return {x * s, y * s, z * s}; }
};
double dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double length(const V3& a) { return std::sqrt(dot(a, a)); }

/// Joins corners at one place of the file's grid into one point.
class Welder {
public:
    explicit Welder(SimpleMesh& out) : out_(out) {}
    uint32_t point(const V3& p) {
        const std::array<int64_t, 3> key{std::llround(p.x * kGrid), std::llround(p.y * kGrid), std::llround(p.z * kGrid)};
        const auto [it, fresh] = at_.try_emplace(key, static_cast<uint32_t>(out_.points.size()));
        if (fresh)
            out_.points.push_back({static_cast<float>(static_cast<double>(key[0]) / kGrid), static_cast<float>(static_cast<double>(key[1]) / kGrid),
                                   static_cast<float>(static_cast<double>(key[2]) / kGrid)});
        return it->second;
    }
    /// A triangle that is one, and is not there yet the same way round.
    void face(uint32_t a, uint32_t b, uint32_t c) {
        if (a == b || b == c || a == c) return;
        std::array<uint32_t, 3> f{a, b, c};
        std::rotate(f.begin(), std::min_element(f.begin(), f.end()), f.end());
        if (seen_.try_emplace(f, true).second) out_.faces.push_back(f);
    }

private:
    struct Hash {
        size_t operator()(const std::array<int64_t, 3>& k) const {
            uint64_t h = 1469598103934665603ull;
            for (const int64_t v : k) h = (h ^ static_cast<uint64_t>(v)) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
            return static_cast<size_t>(h);
        }
    };
    SimpleMesh& out_;
    std::unordered_map<std::array<int64_t, 3>, uint32_t, Hash> at_;
    std::map<std::array<uint32_t, 3>, bool> seen_;
};

/// The points no face uses taken out, and what became one place or one triangle joined.
SimpleMesh tidy(const std::vector<V3>& points, const std::vector<std::array<uint32_t, 3>>& faces) {
    SimpleMesh out;
    Welder w(out);
    for (const auto& f : faces) {
        const uint32_t a = w.point(points[f[0]]), b = w.point(points[f[1]]), c = w.point(points[f[2]]);
        w.face(a, b, c);
    }
    return out;
}

bool only_light(const ModelMaterialCPU& m) {
    const BlendInfo b = decode_blend(m.renderState, m.hasRenderState, m.isEffect, false);
    const BlendPreset p = b.preset == BlendPreset::Custom ? b.nearest : b.preset;
    return p == BlendPreset::Additive || p == BlendPreset::SoftAdditive || p == BlendPreset::Multiplicative || p == BlendPreset::Multiplicative2x;
}

/// The sum of squared distances to planes, by area. weight: that area.
struct Quadric {
    double a2 = 0, ab = 0, ac = 0, ad = 0, b2 = 0, bc = 0, bd = 0, c2 = 0, cd = 0, d2 = 0, weight = 0;
    static Quadric plane(const V3& n, double d, double w) {
        return {n.x * n.x * w, n.x * n.y * w, n.x * n.z * w, n.x * d * w, n.y * n.y * w, n.y * n.z * w, n.y * d * w, n.z * n.z * w, n.z * d * w, d * d * w, w};
    }
    void add(const Quadric& q) {
        a2 += q.a2, ab += q.ab, ac += q.ac, ad += q.ad, b2 += q.b2, bc += q.bc, bd += q.bd, c2 += q.c2, cd += q.cd, d2 += q.d2, weight += q.weight;
    }
    double at(const V3& p) const {
        return std::max(0.0, a2 * p.x * p.x + 2 * ab * p.x * p.y + 2 * ac * p.x * p.z + 2 * ad * p.x + b2 * p.y * p.y + 2 * bc * p.y * p.z + 2 * bd * p.y +
                                 c2 * p.z * p.z + 2 * cd * p.z + d2);
    }
    /// Where it is least; false when that is a line or a plane.
    bool least(V3& p) const {
        const double x = b2 * c2 - bc * bc, y = ac * bc - ab * c2, z = ab * bc - ac * b2;
        const double det = a2 * x + ab * y + ac * z, scale = a2 + b2 + c2;
        if (!(std::abs(det) > 1e-4 * scale * scale * scale)) return false;
        p.x = -(ad * x + bd * y + cd * z) / det;
        p.y = -(ad * y + bd * (a2 * c2 - ac * ac) + cd * (ab * ac - a2 * bc)) / det;
        p.z = -(ad * z + bd * (ab * ac - a2 * bc) + cd * (a2 * b2 - ab * ab)) / det;
        return true;
    }
};

class Simplifier {
public:
    Simplifier(const SimpleMesh& m, const std::function<bool()>& cancelled) : cancelled_(cancelled) {
        for (const auto& p : m.points) points_.push_back({p[0], p[1], p[2]});
        faces_ = m.faces;
        alive_.assign(faces_.size(), true);
        left_ = faces_.size();
        around_.resize(points_.size());
        quadrics_.resize(points_.size());
        version_.assign(points_.size(), 0);
        for (uint32_t f = 0; f < faces_.size(); ++f)
            for (const uint32_t p : faces_[f]) around_[p].push_back(f);
        measure();
    }

    /// First the collapses that turn no triangle over, then any.
    bool run(size_t target) {
        for (const bool strict : {true, false}) {
            if (left_ <= target) break;
            strict_ = strict;
            queue_ = {};
            for (uint32_t f = 0; f < faces_.size(); ++f) {
                if (!alive_[f]) continue;
                for (int k = 0; k < 3; ++k) {
                    const uint32_t a = faces_[f][static_cast<size_t>(k)], b = faces_[f][static_cast<size_t>((k + 1) % 3)];
                    if (a < b || !shares_reverse(a, b)) offer(a, b);
                }
            }
            for (size_t step = 0; left_ > target && !queue_.empty(); ++step) {
                if (step % 1024 == 0 && cancelled_ && cancelled_()) return false;
                const Edge e = queue_.top();
                queue_.pop();
                if (e.va == version_[e.a] && e.vb == version_[e.b] && !around_[e.a].empty() && !around_[e.b].empty()) collapse(e);
            }
        }
        return true;
    }

    SimpleMesh result() const {
        std::vector<std::array<uint32_t, 3>> kept;
        for (size_t f = 0; f < faces_.size(); ++f)
            if (alive_[f]) kept.push_back(faces_[f]);
        return tidy(points_, kept);
    }

private:
    struct Edge {
        double cost;
        uint32_t a, b;
        uint32_t va, vb;
        V3 to;
        bool operator<(const Edge& o) const { return cost > o.cost; }
    };

    V3 normal(const std::array<uint32_t, 3>& f) const { return cross(points_[f[1]] - points_[f[0]], points_[f[2]] - points_[f[0]]); }

    void measure() {
        // Of an edge: the one other corner of its triangles, or that there are more.
        std::unordered_map<uint64_t, uint32_t> across;
        constexpr uint32_t kMore = UINT32_MAX;
        const auto key = [](uint32_t a, uint32_t b) { return static_cast<uint64_t>(std::min(a, b)) << 32 | std::max(a, b); };
        for (const auto& f : faces_)
            for (size_t k = 0; k < 3; ++k) {
                const auto [it, fresh] = across.try_emplace(key(f[k], f[(k + 1) % 3]), f[(k + 2) % 3]);
                if (!fresh && it->second != f[(k + 2) % 3]) it->second = kMore;
            }
        for (const auto& f : faces_) {
            V3 n = normal(f);
            const double twice = length(n);
            if (!(twice > 0)) continue;
            n = n * (1 / twice);
            const Quadric q = Quadric::plane(n, -dot(n, points_[f[0]]), twice / 2);
            for (const uint32_t p : f) quadrics_[p].add(q);
            for (size_t k = 0; k < 3; ++k) {
                const uint32_t a = f[k], b = f[(k + 1) % 3];
                if (across.at(key(a, b)) == kMore) continue;
                // The rim of a sheet: a plane through it, square to the sheet, holds it.
                V3 side = cross(points_[b] - points_[a], n);
                const double l = length(side);
                if (!(l > 0)) continue;
                side = side * (1 / l);
                Quadric rim = Quadric::plane(side, -dot(side, points_[a]), l * l);
                rim.weight = 0;   // it only adds to the cost
                quadrics_[a].add(rim), quadrics_[b].add(rim);
            }
        }
    }

    bool shares_reverse(uint32_t a, uint32_t b) const {
        for (const uint32_t f : around_[a])
            for (size_t k = 0; k < 3; ++k)
                if (faces_[f][k] == b && faces_[f][(k + 1) % 3] == a) return true;
        return false;
    }

    /// The area that goes when @p a and @p b meet at @p to. The planes alone let a thin part, once
    /// flat, shrink to nothing for free: rods, slats and leaves would go first.
    double lost_area(uint32_t a, uint32_t b, const V3& to) const {
        double sum = 0;
        const auto round = [&](uint32_t at, uint32_t other, bool shared) {
            for (const uint32_t f : around_[at]) {
                const auto& c = faces_[f];
                const bool both = c[0] == other || c[1] == other || c[2] == other;
                if (both && !shared) continue;
                std::array<V3, 3> p{points_[c[0]], points_[c[1]], points_[c[2]]};
                sum += length(cross(p[1] - p[0], p[2] - p[0]));
                if (both) continue;
                for (size_t k = 0; k < 3; ++k)
                    if (c[k] == at) p[k] = to;
                sum -= length(cross(p[1] - p[0], p[2] - p[0]));
            }
        };
        round(a, b, true), round(b, a, false);
        return std::max(0.0, sum / 2);
    }

    void offer(uint32_t a, uint32_t b) {
        Quadric q = quadrics_[a];
        q.add(quadrics_[b]);
        const V3 &p = points_[a], &r = points_[b], mid = (p + r) * 0.5;
        const double reach = length(r - p);
        V3 best = p;
        double cost = q.at(p);
        const auto take = [&](const V3& at) {
            if (const double c = q.at(at); c < cost) cost = c, best = at;
        };
        take(r);
        take(mid);
        if (V3 least; q.least(least) && length(least - mid) <= reach * 1.5) take(least);
        const double lost = lost_area(a, b, best);
        cost += lost * lost + reach * reach * 1e-6 * q.weight;   // the short edge first where it is flat
        queue_.push({cost, a, b, version_[a], version_[b], best});
    }

    /// Whether the triangles round @p at, but for those with @p other, stay triangles that look the same way.
    bool holds(uint32_t at, uint32_t other, const V3& to) const {
        for (const uint32_t f : around_[at]) {
            const auto& c = faces_[f];
            if (c[0] == other || c[1] == other || c[2] == other) continue;
            std::array<V3, 3> p{points_[c[0]], points_[c[1]], points_[c[2]]};
            const V3 before = cross(p[1] - p[0], p[2] - p[0]);
            for (size_t k = 0; k < 3; ++k)
                if (c[k] == at) p[k] = to;
            const V3 after = cross(p[1] - p[0], p[2] - p[0]);
            const double la = length(after), longest = std::max({dot(p[1] - p[0], p[1] - p[0]), dot(p[2] - p[1], p[2] - p[1]), dot(p[0] - p[2], p[0] - p[2])});
            if (!(la > longest * 1e-3)) return false;   // a line
            if (strict_ && dot(before, after) < 0.2 * length(before) * la) return false;
        }
        return true;
    }

    void collapse(const Edge& e) {
        if (!holds(e.a, e.b, e.to) || !holds(e.b, e.a, e.to)) return;
        const uint32_t a = e.a, b = e.b;
        points_[b] = e.to;
        quadrics_[b].add(quadrics_[a]);
        std::vector<uint32_t> mine = std::move(around_[a]);
        around_[a].clear();
        for (const uint32_t f : mine) {
            auto& c = faces_[f];
            if (c[0] == b || c[1] == b || c[2] == b) {
                drop(f, a);
                continue;
            }
            for (uint32_t& p : c)
                if (p == a) p = b;
            around_[b].push_back(f);
        }
        // Two that became the same triangle are one; back to back they are the two sides of a sheet.
        std::map<std::array<uint32_t, 3>, uint32_t> seen;
        for (const uint32_t f : std::vector<uint32_t>(around_[b])) {
            std::array<uint32_t, 3> c = faces_[f];
            std::rotate(c.begin(), std::min_element(c.begin(), c.end()), c.end());
            if (!seen.try_emplace(c, f).second) drop(f, UINT32_MAX);
        }
        ++version_[a], ++version_[b];
        std::vector<uint32_t> near;
        for (const uint32_t f : around_[b])
            for (const uint32_t p : faces_[f])
                if (p != b) near.push_back(p);
        std::sort(near.begin(), near.end());
        near.erase(std::unique(near.begin(), near.end()), near.end());
        for (const uint32_t p : near) offer(p, b);
    }

    void drop(uint32_t f, uint32_t gone) {
        alive_[f] = false;
        --left_;
        for (const uint32_t p : faces_[f])
            if (p != gone) std::erase(around_[p], f);
    }

    const std::function<bool()>& cancelled_;
    std::vector<V3> points_;
    std::vector<std::array<uint32_t, 3>> faces_;
    std::vector<bool> alive_;
    std::vector<std::vector<uint32_t>> around_;
    std::vector<Quadric> quadrics_;
    std::vector<uint32_t> version_;
    std::priority_queue<Edge> queue_;
    size_t left_ = 0;
    bool strict_ = true;
};

} // namespace

std::array<double, 3> SimpleMesh::size() const {
    std::array<double, 3> out{};
    if (points.empty()) return out;
    for (size_t k = 0; k < 3; ++k) {
        const auto [lo, hi] = std::minmax_element(points.begin(), points.end(), [k](const auto& a, const auto& b) { return a[k] < b[k]; });
        out[k] = static_cast<double>((*hi)[k]) - static_cast<double>((*lo)[k]);
    }
    return out;
}

SimpleSource simple_source(const ModelPreview& model, const std::vector<int8_t>* picked) {
    SimpleSource out;
    std::vector<size_t> at;   // the meshes lod_view_meshes lists
    for (size_t i = 0; i < model.meshes.size(); ++i)
        if (!model.meshes[i].indices.empty()) at.push_back(i);
    const std::vector<ex::LodViewMesh> views = ex::lod_view_meshes(model);
    const std::vector<ex::LodViewLevel> levels = ex::lod_view_levels(views);
    if (at.empty() || views.size() != at.size()) return out;

    const std::vector<int> first = ex::lod_view_select(views, levels.front());
    std::vector<bool> shown(at.size()), light(at.size());
    bool solid = false;
    for (size_t k = 0; k < at.size(); ++k) {
        const ModelMeshCPU& m = model.meshes[at[k]];
        const int8_t pick = picked && at[k] < picked->size() ? (*picked)[at[k]] : int8_t{0};
        shown[k] = (pick ? pick > 0 : first[k] >= 0 && !m.uvDiscarded) && !ex::mesh_without_material(model, m);
        light[k] = m.materialIndex < model.materials.size() && only_light(model.materials[m.materialIndex]);
        solid = solid || (shown[k] && !light[k]);
    }
    for (size_t k = 0; solid && k < at.size(); ++k)
        if (shown[k] && light[k]) shown[k] = false, ++out.light_parts;

    for (const ex::LodViewLevel& level : levels) {
        if (level.kind != levels.front().kind) break;   // the far stand-ins are copies of the whole
        const std::vector<int> set = ex::lod_view_select(views, level);
        SimpleMesh mesh;
        Welder weld(mesh);
        for (size_t k = 0; k < at.size(); ++k) {
            if (!shown[k]) continue;
            const ModelMeshCPU& m = model.meshes[at[k]];
            const std::vector<GVertex> v = shaped_vertices(m);
            const std::vector<uint32_t>* indices = &m.indices;
            int left = std::max(set[k], 0);
            for (const auto& lod : m.lodIndices)
                if (left > 0 && !lod.empty() && --left == 0) indices = &lod;
            std::vector<uint32_t> id(v.size(), UINT32_MAX);
            const auto corner = [&](uint32_t i) {
                if (id[i] == UINT32_MAX) id[i] = weld.point({-v[i].px / kGameUnitsPerMetre, -v[i].pz / kGameUnitsPerMetre, v[i].py / kGameUnitsPerMetre});
                return id[i];
            };
            const auto good = [&](uint32_t i) {
                return i < v.size() && std::abs(v[i].px) < 1e6f && std::abs(v[i].py) < 1e6f && std::abs(v[i].pz) < 1e6f;   // false for nan, too
            };
            for (size_t i = 0; i + 2 < indices->size(); i += 3) {
                const uint32_t a = (*indices)[i], b = (*indices)[i + 1], c = (*indices)[i + 2];
                if (!good(a) || !good(b) || !good(c)) continue;
                const uint32_t pa = corner(a), pc = corner(c), pb = corner(b);
                weld.face(pa, pc, pb);   // the turned x turns the triangle over
            }
        }
        if (mesh.empty() || (!out.levels.empty() && mesh.faces.size() >= out.levels.back().faces.size())) continue;
        out.levels.push_back(std::move(mesh));
        out.numbers.push_back(level.set);
    }
    return out;
}

SimpleMesh simplify_mesh(const SimpleMesh& mesh, size_t faces, const std::function<bool()>& cancelled) {
    if (mesh.faces.size() <= faces) return mesh;
    Simplifier s(mesh, cancelled);
    return s.run(faces) ? s.result() : SimpleMesh{};
}

SimpleResult make_simple(const SimpleSource& source, int faces, const std::function<bool()>& cancelled) {
    SimpleResult r;
    if (source.empty()) return r;
    const size_t want = static_cast<size_t>(std::clamp(faces, kSimpleFacesMin, kSimpleFacesMax));
    size_t from = 0;
    while (from + 1 < source.levels.size() && source.levels[from + 1].faces.size() >= want) ++from;
    r.level = source.numbers[from];
    r.level_faces = static_cast<int>(source.levels[from].faces.size());
    r.model_faces = static_cast<int>(source.levels.front().faces.size());
    r.mesh = simplify_mesh(source.levels[from], want, cancelled);
    return r;
}

std::string simple_obj_text(const SimpleMesh& mesh) {
    std::string out = "# Castlemist: a simple model in metres, Y up\n";
    out.reserve(out.size() + mesh.points.size() * 32 + mesh.faces.size() * 20);
    char b[32];
    for (const auto& p : mesh.points) {
        out += 'v';
        for (const float v : p) {
            const double r = std::round(static_cast<double>(v) * kGrid) / kGrid;
            const auto end = std::to_chars(b, b + sizeof b, r == 0 ? 0.0 : r, std::chars_format::fixed, 4);
            out += ' ';
            out.append(b, end.ptr);
        }
        out += '\n';
    }
    for (const auto& f : mesh.faces) out += "f " + std::to_string(f[0] + 1) + ' ' + std::to_string(f[1] + 1) + ' ' + std::to_string(f[2] + 1) + '\n';
    return out;
}

std::string simple_obj_name(const std::string& name) {
    std::string out;
    for (const char c : name) {
        const bool plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '.' || c == ' ';
        if (plain) out += c;
        else if (out.empty() || out.back() != '_') out += '_';
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    out.erase(0, std::min(out.find_first_not_of(" ."), out.size()));
    if (out.size() > 80) out.resize(80);
    return out.empty() || out == "_" ? "model" : out;
}

bool write_simple_obj(const SimpleMesh& mesh, const std::string& path_utf8, std::string* error) {
    std::string why;
    if (mesh.empty()) why = "There is nothing to write.";
    else if (core::write_atomic(std::filesystem::path(std::u8string(path_utf8.begin(), path_utf8.end())), simple_obj_text(mesh), why)) return true;
    if (error) *error = why;
    return false;
}

} // namespace castlemist::exportgltf
