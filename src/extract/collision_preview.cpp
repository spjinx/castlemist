#include "castlemist/extract/collision_preview.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace castlemist::extract {

namespace fmt = castlemist::format;

namespace {

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(V3 a) { return std::sqrt(dot(a, a)); }
V3 normalized(V3 a) {
    const float l = length(a);
    return l > 1e-20f ? a * (1.0f / l) : V3{0, 0, 1};
}
bool finite(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

/// A stored vertex in the model's space: (32x, 32y, -32z). Not finite: the origin.
V3 model_point(const float* v, bool* ok = nullptr) {
    const V3 p{v[0] * kCollisionScale, v[1] * kCollisionScale, -v[2] * kCollisionScale};
    const bool good = finite(p);
    if (ok) *ok = good;
    return good ? p : V3{};
}

struct Box {
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    bool any = false;
    void add(V3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        any = true;
    }
};

GVertex vertex(V3 p, V3 n) {
    GVertex v{};
    v.px = p.x; v.py = p.y; v.pz = p.z;
    v.nx = n.x; v.ny = n.y; v.nz = n.z;
    v.tx = 1; v.by = 1;
    return v;
}

void finish_mesh(ModelMeshCPU& m, uint32_t material, std::string name) {
    m.materialIndex = material;
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    m.meshName = std::move(name);
}

/// A colour byte as the light value the renderer and glTF expect (they turn it back
/// into a screen colour), so a part looks like its swatch and not a washed-out one.
float linear(uint8_t c) { return std::pow(c / 255.0f, 2.2f); }

uint32_t add_material(ModelPreview& out, CollisionColor c, ModelMaterialCPU::Flat flat) {
    ModelMaterialCPU mat;
    mat.flat = flat;
    mat.index = static_cast<uint32_t>(out.materials.size());
    mat.tint[0] = linear(c.r);
    mat.tint[1] = linear(c.g);
    mat.tint[2] = linear(c.b);
    mat.tint[3] = 1.0f;
    out.materials.push_back(std::move(mat));
    return static_cast<uint32_t>(out.materials.size() - 1);
}

/// A part as a mesh with smooth normals. The z flip mirrors the part, so each
/// triangle's winding is turned to keep its front outside.
ModelMeshCPU part_mesh(const fmt::CollisionPart& p) {
    ModelMeshCPU m;
    const size_t n = p.vertices.size() / 3;
    std::vector<V3> pos(n), nrm(n);
    for (size_t i = 0; i < n; ++i) pos[i] = model_point(&p.vertices[3 * i]);
    m.indices.reserve(p.indices.size());
    for (size_t t = 0; t + 2 < p.indices.size(); t += 3) {
        const uint32_t a = p.indices[t], b = p.indices[t + 2], c = p.indices[t + 1];
        if (a >= n || b >= n || c >= n) continue;   // the reader drops these already
        const V3 face = cross(pos[b] - pos[a], pos[c] - pos[a]);   // area-weighted
        nrm[a] = nrm[a] + face; nrm[b] = nrm[b] + face; nrm[c] = nrm[c] + face;
        m.indices.insert(m.indices.end(), {a, b, c});
    }
    m.vertices.reserve(n);
    for (size_t i = 0; i < n; ++i) m.vertices.push_back(vertex(pos[i], normalized(nrm[i])));
    return m;
}

/// The edges of the convex hull of @p pts (index pairs, each once). A blocker is a
/// handful of points with no order: its shape is their hull. Flat or thin sets give
/// the edges of their polygon; fewer than three distinct directions give a polyline
/// in file order, and so does a set the rest of @p budget (tests of a point) cannot pay for.
std::vector<std::pair<uint32_t, uint32_t>> hull_edges(const std::vector<V3>& pts, uint64_t& budget) {
    std::set<std::pair<uint32_t, uint32_t>> edges;
    const uint32_t n = static_cast<uint32_t>(pts.size());
    auto polyline = [&] {
        std::vector<std::pair<uint32_t, uint32_t>> e;
        for (uint32_t i = 0; i + 1 < n; ++i) e.push_back({i, i + 1});
        return e;
    };
    // Every plane through three points is tried, so keep to small sets (retail blockers have
    // a few dozen points at most).
    constexpr uint32_t kMaxHullPoints = 96;
    if (n < 3 || n > kMaxHullPoints) return polyline();
    const uint64_t cost = uint64_t(n) * n * n * n / 6;
    if (cost > budget) return polyline();
    budget -= cost;
    Box box;
    for (V3 p : pts) box.add(p);
    const float size = length(box.hi - box.lo);
    if (!(size > 0)) return {};
    const float eps = size * 1e-4f;
    std::set<std::vector<uint32_t>> faces;
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t j = i + 1; j < n; ++j)
            for (uint32_t k = j + 1; k < n; ++k) {
                const V3 raw = cross(pts[j] - pts[i], pts[k] - pts[i]);
                if (length(raw) < size * size * 1e-6f) continue;   // (nearly) on one line
                const V3 nn = normalized(raw);
                bool above = false, below = false;
                std::vector<uint32_t> on;
                for (uint32_t q = 0; q < n && !(above && below); ++q) {
                    const float d = dot(nn, pts[q] - pts[i]);
                    if (d > eps) above = true;
                    else if (d < -eps) below = true;
                    else on.push_back(q);
                }
                if (above && below) continue;   // points on both sides: not a face
                if (!faces.insert(on).second) continue;
                // Order the face's points around its centre, then walk the ring.
                V3 centre{};
                for (uint32_t q : on) centre = centre + pts[q];
                centre = centre * (1.0f / static_cast<float>(on.size()));
                const V3 ax = normalized(pts[on[0]] - centre);
                const V3 ay = cross(nn, ax);
                std::vector<std::pair<float, uint32_t>> ring;
                for (uint32_t q : on) {
                    const V3 d = pts[q] - centre;
                    ring.push_back({std::atan2(dot(d, ay), dot(d, ax)), q});
                }
                std::sort(ring.begin(), ring.end());
                // Points inside the face's polygon (not corners) would add spokes; a blocker's
                // points are hull corners, so the ring is the outline.
                for (size_t r = 0; r < ring.size(); ++r) {
                    const uint32_t a = ring[r].second, b = ring[(r + 1) % ring.size()].second;
                    if (a != b) edges.insert({std::min(a, b), std::max(a, b)});
                }
            }
    if (edges.empty()) return polyline();
    return {edges.begin(), edges.end()};
}

/// A thin three-sided bar from @p a to @p b, appended to @p m.
void add_bar(ModelMeshCPU& m, V3 a, V3 b, float radius) {
    const V3 dir = b - a;
    if (length(dir) < 1e-9f) return;
    const V3 d = normalized(dir);
    const V3 side = normalized(cross(d, std::fabs(d.z) < 0.9f ? V3{0, 0, 1} : V3{1, 0, 0}));
    const V3 up = cross(d, side);
    const uint32_t base = static_cast<uint32_t>(m.vertices.size());
    for (int end = 0; end < 2; ++end)
        for (int k = 0; k < 3; ++k) {
            const float ang = 2.0943951f * static_cast<float>(k);
            const V3 n = side * std::cos(ang) + up * std::sin(ang);
            m.vertices.push_back(vertex((end ? b : a) + n * radius, n));
        }
    for (uint32_t k = 0; k < 3; ++k) {
        const uint32_t k2 = (k + 1) % 3;
        // Both windings: a bar is seen from every side whatever the culling.
        m.indices.insert(m.indices.end(), {base + k, base + k2, base + 3 + k, base + k2, base + 3 + k2, base + 3 + k,
                                           base + k, base + 3 + k, base + k2, base + k2, base + 3 + k, base + 3 + k2});
    }
}

std::vector<uint32_t> unique_in_range(const std::vector<uint32_t>& list, size_t count) {
    std::vector<uint32_t> v;
    for (uint32_t i : list)
        if (i < count) v.push_back(i);
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

std::vector<uint32_t> everything(size_t count) {
    std::vector<uint32_t> v(count);
    for (size_t i = 0; i < count; ++i) v[i] = static_cast<uint32_t>(i);
    return v;
}

std::string count_text(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

/// The name a sequence number packs, five bits a letter (1 = a .. 26 = z, 0 = a space),
/// or "" when it does not unpack to letters. "zeropose", "open", "close", "on", "off".
std::string sequence_name(uint64_t token) {
    std::string out;
    for (uint64_t t = token; t != 0; t >>= 5) {
        const unsigned g = static_cast<unsigned>(t & 0x1F);
        if (g > 26) return {};
        out.push_back(g == 0 ? ' ' : static_cast<char>('a' + g - 1));
    }
    if (out.empty() || out.front() == ' ' || out.back() == ' ') return {};
    return out;
}

} // namespace

CollisionColor collision_part_color(size_t part) {
    // Distinct, mid-bright colours; red is left for the blockers and grey for the model.
    static constexpr std::array<CollisionColor, 12> kColors = {{
        {232, 142, 150}, {160, 214, 122}, {232, 198, 96},  {110, 176, 226}, {178, 140, 222}, {226, 164, 92},
        {104, 208, 190}, {222, 132, 204}, {196, 208, 110}, {128, 150, 232}, {236, 176, 140}, {140, 204, 152},
    }};
    return kColors[part % kColors.size()];
}

std::vector<uint32_t> collision_view_parts(const fmt::ModelCollision& c, int state) {
    if (state < 0 || static_cast<size_t>(state) >= c.states.size()) return everything(c.parts.size());
    return unique_in_range(c.states[static_cast<size_t>(state)].parts, c.parts.size());
}

std::vector<uint32_t> collision_view_blockers(const fmt::ModelCollision& c, int state) {
    if (state < 0 || static_cast<size_t>(state) >= c.states.size()) return everything(c.blockers.size());
    return unique_in_range(c.states[static_cast<size_t>(state)].blockers, c.blockers.size());
}

std::shared_ptr<ModelPreview> build_collision_preview(const fmt::ModelCollision& c, const CollisionView& view) {
    auto out = std::make_shared<ModelPreview>();

    // The frame: everything in the file, whatever the state shows.
    Box box;
    auto add_points = [&](const std::vector<float>& v) {
        for (size_t i = 0; i + 2 < v.size(); i += 3) {
            bool ok = false;
            const V3 p = model_point(&v[i], &ok);
            if (ok) box.add(p);
        }
    };
    for (const fmt::CollisionPart& p : c.parts) add_points(p.vertices);
    for (const fmt::CollisionBlocker& b : c.blockers) add_points(b.vertices);
    if (view.overlay)
        for (const ModelMeshCPU& m : view.overlay->meshes)
            for (const GVertex& v : m.vertices) {
                const V3 p{v.px, v.py, v.pz};
                if (finite(p)) box.add(p);
            }
    float radius = 1.0f;
    if (box.any) {
        const V3 centre = (box.lo + box.hi) * 0.5f;
        out->center[0] = centre.x; out->center[1] = centre.y; out->center[2] = centre.z;
        // Half the box's diagonal, as a model's is. A long thin file (a wall, a bridge)
        // would run off both sides at that distance, so its longest side counts for more.
        const V3 size = box.hi - box.lo;
        const float longest = std::max({size.x, size.y, size.z});
        radius = std::max({length(size) * 0.5f, longest * 0.625f, 1e-3f});
    }
    out->radius = radius;

    for (uint32_t i : collision_view_parts(c, view.state)) {
        ModelMeshCPU m = part_mesh(c.parts[i]);
        if (m.indices.empty()) continue;
        finish_mesh(m, add_material(*out, collision_part_color(i), ModelMaterialCPU::Flat::Solid), "part " + std::to_string(i));
        out->meshes.push_back(std::move(m));
    }

    if (view.blockers) {
        uint32_t red = UINT32_MAX;
        const float bar = radius * 0.004f;
        uint64_t budget = 1u << 30;   // for the whole file: a made-up one cannot hold the app up
        for (uint32_t i : collision_view_blockers(c, view.state)) {
            const std::vector<float>& v = c.blockers[i].vertices;
            std::vector<V3> pts;
            for (size_t k = 0; k + 2 < v.size(); k += 3) {
                bool ok = false;
                const V3 p = model_point(&v[k], &ok);
                if (ok) pts.push_back(p);
            }
            ModelMeshCPU m;
            for (const auto& [a, b] : hull_edges(pts, budget)) add_bar(m, pts[a], pts[b], bar);
            if (m.indices.empty()) continue;
            if (red == UINT32_MAX) red = add_material(*out, kCollisionBlockerColor, ModelMaterialCPU::Flat::OnTop);
            finish_mesh(m, red, "blocker " + std::to_string(i));
            out->meshes.push_back(std::move(m));
        }
    }

    if (view.overlay) {
        uint32_t grey = UINT32_MAX;
        for (const ModelMeshCPU& src : view.overlay->meshes) {
            if (src.vertices.empty() || src.indices.empty()) continue;
            ModelMeshCPU m;
            m.vertices = src.vertices;
            m.indices = src.indices;   // full detail only
            for (GVertex& v : m.vertices) {
                // At rest, with no rig behind it: bone 0 at full weight, plain white.
                v.bidx[0] = v.bidx[1] = v.bidx[2] = v.bidx[3] = 0;
                v.bwt[0] = 1; v.bwt[1] = v.bwt[2] = v.bwt[3] = 0;
                v.col[0] = v.col[1] = v.col[2] = v.col[3] = 255;
            }
            if (grey == UINT32_MAX) grey = add_material(*out, kCollisionOverlayColor, ModelMaterialCPU::Flat::SeeThrough);
            finish_mesh(m, grey, "model");
            out->meshes.push_back(std::move(m));
        }
    }

    for (const ModelMeshCPU& m : out->meshes) {
        out->totalVerts += static_cast<uint32_t>(m.vertices.size());
        out->totalTris += static_cast<uint32_t>(m.indices.size() / 3);
    }
    return out;
}

std::string collision_state_label(const fmt::ModelCollision& c, size_t state) {
    if (state >= c.states.size()) return {};
    const fmt::CollisionState& s = c.states[state];
    const std::string name = sequence_name(s.sequence);
    std::string label = name.empty() ? "State " + std::to_string(state) + " (" + std::to_string(s.sequence) + ")"
                                     : name + " (" + std::to_string(s.sequence) + ")";
    label += ": " + count_text(collision_view_parts(c, static_cast<int>(state)).size(), "part", "parts");
    const size_t blockers = collision_view_blockers(c, static_cast<int>(state)).size();
    if (blockers) label += ", " + count_text(blockers, "blocker", "blockers");
    return label;
}

std::vector<std::pair<uint16_t, size_t>> collision_surface_counts(const fmt::ModelCollision& c) {
    std::map<uint16_t, size_t> counts;
    for (const fmt::CollisionPart& p : c.parts)
        for (uint16_t s : p.surfaces) ++counts[s];
    return {counts.begin(), counts.end()};
}

std::vector<CollisionFact> collision_facts(const fmt::ModelCollision& c) {
    std::vector<CollisionFact> f;
    size_t verts = 0, dropped = 0, mopp = 0;
    for (const fmt::CollisionPart& p : c.parts) {
        verts += p.vertices.size() / 3;
        dropped += p.dropped_triangles;
        mopp += p.mopp_bytes;
    }
    f.push_back({"Format", "havk version " + std::to_string(c.version)});
    f.push_back({"Parts", grouped(c.parts.size())});
    f.push_back({"Triangles", grouped(c.triangles())});
    f.push_back({"Vertices", grouped(verts)});
    f.push_back({"Blockers", grouped(c.blockers.size())});
    f.push_back({"States", grouped(c.states.size())});
    f.push_back({"Flags", std::to_string(c.flags)});
    std::string surfaces;
    for (const auto& [word, n] : collision_surface_counts(c)) {
        if (surfaces.size() > 60) { surfaces += ", ..."; break; }
        if (!surfaces.empty()) surfaces += ", ";
        surfaces += std::to_string(word) + " (x" + std::to_string(n) + ")";
    }
    if (!surfaces.empty()) f.push_back({"Surface numbers", surfaces});
    if (mopp) f.push_back({"Havok MOPP code", grouped(mopp) + " bytes (not read)"});
    if (dropped) f.push_back({"Bad triangles left out", grouped(dropped)});
    if (c.bad_references) f.push_back({"Bad state entries left out", grouped(c.bad_references)});
    Box box;
    for (const fmt::CollisionPart& p : c.parts)
        for (size_t i = 0; i + 2 < p.vertices.size(); i += 3) {
            bool ok = false;
            const V3 q = model_point(&p.vertices[i], &ok);
            if (ok) box.add(q);
        }
    if (box.any) {
        char text[96];
        const V3 size = box.hi - box.lo;
        std::snprintf(text, sizeof text, "%.1f x %.1f x %.1f", size.x, size.y, size.z);
        f.push_back({"Size (model units)", text});
    }
    for (size_t i = 0; i < c.states.size(); ++i)
        f.push_back({"State " + std::to_string(i), collision_state_label(c, i)});
    for (size_t i = 0; i < c.geometries.size(); ++i) {
        const fmt::CollisionGeometry& g = c.geometries[i];
        f.push_back({"Geometry " + std::to_string(i),
                     count_text(g.states.size(), "state", "states") + ", extents " + std::to_string(g.quantized_extents) +
                         ", nav mesh " + std::to_string(g.nav_mesh_index)});
    }
    const size_t placed = c.obs_models + c.prop_models + c.zone_models + c.water_volumes;
    if (placed) f.push_back({"Map placements (not shown)", grouped(placed)});
    return f;
}

} // namespace castlemist::extract
