/// @file
/// @brief A scene cut down to a rectangle (see castlemist/world/map_piece.h).

#include "castlemist/world/map_piece.h"

#include "castlemist/world/terrain.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace castlemist::world {
namespace {

constexpr uint32_t kGone = UINT32_MAX;
/// Ground points this many tiles past the piece keep their height: the ground's slope at the edge needs them.
constexpr int kEdgeTiles = 2;
/// Map units two rectangles must share before they count as overlapping: an edge that falls on a tile's own
/// edge takes no second row of tiles for a rounding error.
constexpr float kShare = 0.02f;

struct Box {
    float lo[2] = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float hi[2] = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
    void add(float x, float y, float r = 0) {
        lo[0] = std::min(lo[0], x - r); lo[1] = std::min(lo[1], y - r);
        hi[0] = std::max(hi[0], x + r); hi[1] = std::max(hi[1], y + r);
    }
    void add_all(const std::vector<float>& v, size_t stride) {
        for (size_t i = 0; i + 1 < v.size(); i += stride) add(v[i], v[i + 1]);
    }
    bool touches(const PieceRect& r) const { return lo[0] <= r[2] && hi[0] >= r[0] && lo[1] <= r[3] && hi[1] >= r[1]; }
    bool inside(const PieceRect& r) const { return lo[0] >= r[0] && hi[0] <= r[2] && lo[1] >= r[1] && hi[1] <= r[3]; }
};

bool overlaps(const PieceRect& r, const float box[4]) {
    // A piece narrower than the margin still has the tile it lies on.
    const float mx = std::min(kShare, 0.25f * (r[2] - r[0])), my = std::min(kShare, 0.25f * (r[3] - r[1]));
    return box[0] < r[2] - mx && box[2] > r[0] + mx && box[1] < r[3] - my && box[3] > r[1] + my;
}

bool stands_in(const PieceRect& r, const float world[16]) { return in_piece(r, world[12], world[13]); }

bool numbers(const std::string& text, size_t count, float* out) {
    size_t pos = 0;
    for (size_t i = 0; i < count; ++i) {
        try {
            size_t used = 0;
            out[i] = std::stof(text.substr(pos), &used);
            pos += used;
        } catch (const std::exception&) { return false; }
        while (pos < text.size() && text[pos] == ' ') ++pos;
        if (i + 1 < count) {
            if (pos >= text.size() || text[pos] != ',') return false;
            ++pos;
        }
        if (!std::isfinite(out[i])) return false;
    }
    return pos == text.size();
}

/// The ground tile (i, j) of @p c as x0, y0, x1, y1.
void tile_rect(const TerrainChunk& c, int i, int j, float out[4]) {
    const double seg = std::max(1, c.samples - 1);
    const double dx = (double(c.rect[2]) - c.rect[0]) / seg, dy = (double(c.rect[3]) - c.rect[1]) / seg;
    out[0] = float(c.rect[0] + i * dx);
    out[2] = float(c.rect[0] + (i + 1) * dx);
    out[3] = float(c.rect[3] - j * dy);
    out[1] = float(c.rect[3] - (j + 1) * dy);
}

/// A polygon cut at a rectangle, one edge after the other; x, y pairs.
std::vector<float> clip_outline(const std::vector<float>& in, const PieceRect& r) {
    std::vector<float> v = in;
    v.resize(v.size() / 2 * 2);
    for (int side = 0; side < 4 && !v.empty(); ++side) {
        const int ax = side & 1;
        const bool low = side < 2;
        const float at = r[size_t(low ? ax : ax + 2)];
        const auto out = [&](const float* p) { return low ? p[ax] < at : p[ax] > at; };
        std::vector<float> n;
        for (size_t i = 0, c = v.size() / 2; i < c; ++i) {
            const float* a = &v[2 * i];
            const float* b = &v[2 * ((i + 1) % c)];
            if (!out(a)) n.insert(n.end(), {a[0], a[1]});
            if (out(a) != out(b)) {
                const float t = (at - a[ax]) / (b[ax] - a[ax]);
                float p[2] = {a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])};
                p[ax] = at;
                n.insert(n.end(), {p[0], p[1]});
            }
        }
        v = std::move(n);
    }
    if (v.size() < 6) v.clear();
    return v;
}

double outline_area(const std::vector<float>& v) {
    double a = 0;
    for (size_t i = 0, n = v.size() / 2; i < n; ++i) {
        const size_t k = (i + 1) % n;
        a += double(v[2 * i]) * v[2 * k + 1] - double(v[2 * k]) * v[2 * i + 1];
    }
    return std::fabs(a) / 2;
}

/// Whether the straight line from a to b touches the piece.
bool line_touches(const PieceRect& r, const float* a, const float* b) {
    double t0 = 0, t1 = 1;
    for (int k = 0; k < 2; ++k) {
        const double d = double(b[k]) - a[k];
        const double lo = double(r[size_t(k)]) - a[k], hi = double(r[size_t(k + 2)]) - a[k];
        if (d == 0) {
            if (lo > 0 || hi < 0) return false;
            continue;
        }
        t0 = std::max(t0, std::min(lo / d, hi / d));
        t1 = std::min(t1, std::max(lo / d, hi / d));
    }
    return t0 <= t1;
}

/// The runs of points of a line whose steps touch the piece: (first point, last point).
std::vector<std::pair<size_t, size_t>> runs_in(const std::vector<float>& pts, size_t stride, const PieceRect& r) {
    std::vector<std::pair<size_t, size_t>> out;
    const size_t n = pts.size() / stride;
    for (size_t i = 0; i + 1 < n; ++i) {
        if (!line_touches(r, &pts[i * stride], &pts[(i + 1) * stride])) continue;
        if (!out.empty() && out.back().second == i) out.back().second = i + 1;
        else out.push_back({i, i + 1});
    }
    return out;
}

std::vector<float> points_of(const std::vector<float>& v, size_t stride, size_t first, size_t last) {
    return {v.begin() + static_cast<std::ptrdiff_t>(stride * first), v.begin() + static_cast<std::ptrdiff_t>(stride * (last + 1))};
}

void move_points(std::vector<float>& v, size_t stride, const float by[2]) {
    for (size_t i = 0; i + 1 < v.size(); i += stride) { v[i] -= by[0]; v[i + 1] -= by[1]; }
}

using Sky = castlemist::model::Extractor::MapSky;
using EnvZone = castlemist::model::Extractor::MapEnvZone;

bool zone_touches(const EnvZone& z, const PieceRect& r) {
    for (size_t i = 0; i < std::max(z.shapeInfo.size(), z.shapes.size()); ++i) {
        Box b;
        if (i < z.shapes.size())
            for (const auto& p : z.shapes[i]) b.add(p[0], p[1]);
        if (i < z.shapeInfo.size() && (i >= z.shapes.size() || z.shapes[i].empty())) {   // a ball or a drum
            const auto& s = z.shapeInfo[i];
            b.add(s.center[0], s.center[1], std::max({s.fadeInner, s.fadeOuter, 0.0f}));
        }
        if (b.touches(r)) return true;
    }
    return false;
}

template <class Cutout>
void cut_cutouts(std::vector<Cutout>& list, const PieceRect& r, const float by[2]) {
    std::erase_if(list, [&](const Cutout& c) {
        Box b;
        for (int k = 0; k < 4; ++k) b.add(c.x[k], c.y[k]);
        return !b.touches(r);
    });
    for (Cutout& c : list)
        for (int k = 0; k < 4; ++k) { c.x[k] -= by[0]; c.y[k] -= by[1]; }
}

/// Inclusive grid numbers; none: x1 < x0.
struct Span { int x0 = 0, y0 = 0, x1 = -1, y1 = -1; bool none() const { return x1 < x0; } };

void widen(Span& s, int x, int y) {
    if (s.none()) { s = {x, y, x, y}; return; }
    s.x0 = std::min(s.x0, x); s.x1 = std::max(s.x1, x);
    s.y0 = std::min(s.y0, y); s.y1 = std::max(s.y1, y);
}

void cut_ground(Terrain& t, const PieceRect& r, const float by[2]) {
    Span s;
    if (t.present)
        for (const TerrainChunk& c : t.chunks)
            if (overlaps(r, c.rect)) widen(s, c.cx, c.cy);
    if (s.none()) { t = Terrain{}; return; }
    std::map<std::pair<int, int>, size_t> at;
    for (size_t i = 0; i < t.chunks.size(); ++i) at.emplace(std::pair(t.chunks[i].cy, t.chunks[i].cx), i);
    std::vector<TerrainChunk> chunks;
    std::vector<uint32_t> flags;
    const bool hasFlags = t.chunkFlags.size() == size_t(std::max(0, t.chunksX)) * size_t(std::max(0, t.chunksY));
    for (int cy = s.y0; cy <= s.y1; ++cy)
        for (int cx = s.x0; cx <= s.x1; ++cx) {
            if (const auto it = at.find({cy, cx}); it != at.end()) chunks.push_back(std::move(t.chunks[it->second]));
            if (hasFlags) {
                const size_t k = size_t(cy) * size_t(t.chunksX) + size_t(cx);
                flags.push_back(k < t.chunkFlags.size() ? t.chunkFlags[k] : 0);
            }
        }
    t.chunks = std::move(chunks);
    if (hasFlags) t.chunkFlags = std::move(flags);
    t.chunksX = s.x1 - s.x0 + 1;
    t.chunksY = s.y1 - s.y0 + 1;

    TerrainHoleStats& hs = t.holeStats;
    if (!hs.chunkFlags.empty()) {
        std::map<uint32_t, uint32_t> count;
        for (uint32_t f : t.chunkFlags) ++count[f];
        hs.chunkFlags.assign(count.begin(), count.end());
    }
    for (int k = 0; k < 4; ++k) hs.tileCodes[k] = hs.tileCodesFlagged[k] = 0;
    hs.holeChunks = hs.holeTiles = hs.oneBitChunks = 0;

    for (TerrainChunk& c : t.chunks) {
        c.cx -= s.x0;
        c.cy -= s.y0;
        const int n = c.samples, q = std::max(0, n - 1);
        const size_t tiles = size_t(q) * size_t(q);
        const size_t ci = size_t(c.cy) * size_t(t.chunksX) + size_t(c.cx);
        const uint32_t cut = (ci < t.chunkFlags.size() ? t.chunkFlags[ci] : 0) & kTerrainChunkCut;
        if (cut && cut != kTerrainChunkCut) ++hs.oneBitChunks;
        Span in;   // the tiles that reach in
        for (int j = 0; j < q; ++j)
            for (int i = 0; i < q; ++i) {
                float b[4];
                tile_rect(c, i, j, b);
                if (overlaps(r, b)) {
                    widen(in, i, j);
                } else {
                    if (c.holes.size() != tiles) c.holes.assign(tiles, 0);
                    c.holes[size_t(j) * size_t(q) + size_t(i)] = 1;
                }
            }
        // The land outside is not in the files, not even under a hole: it takes the height at the edge.
        if (!in.none() && c.heights.size() == size_t(n) * size_t(n)) {
            const std::vector<float> h = c.heights;
            const int i0 = std::max(0, in.x0 - kEdgeTiles), i1 = std::min(n - 1, in.x1 + 1 + kEdgeTiles);
            const int j0 = std::max(0, in.y0 - kEdgeTiles), j1 = std::min(n - 1, in.y1 + 1 + kEdgeTiles);
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i)
                    c.heights[size_t(j) * size_t(n) + size_t(i)] =
                        h[size_t(std::clamp(j, j0, j1)) * size_t(n) + size_t(std::clamp(i, i0, i1))];
        }
        const size_t holes = size_t(std::count_if(c.holes.begin(), c.holes.end(), [](uint8_t k) { return k != 0; }));
        hs.holeTiles += holes;
        if (tiles && holes == tiles) ++hs.holeChunks;
        for (uint8_t k : c.tileCodes) {
            ++hs.tileCodes[k & 3];
            if (cut) ++hs.tileCodesFlagged[k & 3];
        }
        c.rect[0] -= by[0]; c.rect[2] -= by[0];
        c.rect[1] -= by[1]; c.rect[3] -= by[1];
    }
}

/// How a solid thing lies to the piece. The walls of the map ("obs") are judged by their shape, as one can be
/// a single body for a large part of the map; the rest by where it stands.
enum class Lies : uint8_t { Out, In, Across };

Lies mesh_lies(const CollisionMesh& m, const float w[16], const PieceRect& r) {
    Box b;
    for (size_t i = 0; i + 2 < m.verts.size(); i += 3) {
        const float* v = &m.verts[i];
        b.add(w[0] * v[0] + w[4] * v[1] + w[8] * v[2] + w[12], w[1] * v[0] + w[5] * v[1] + w[9] * v[2] + w[13]);
    }
    if (m.verts.size() < 3 || !b.touches(r)) return Lies::Out;
    return b.inside(r) ? Lies::In : Lies::Across;
}

/// @p m as it lies in the map, cut at the piece, around its own @p middle. Each triangle keeps its kind.
CollisionMesh cut_wall(const CollisionMesh& m, const float w[16], const PieceRect& r, float middle[3]) {
    CollisionMesh out;
    const bool perTriangle = m.surfaces.size() > 1;
    std::vector<float>& pos = out.verts;
    for (size_t t = 0; t < m.indices.size() / 3; ++t) {
        std::vector<float> p, none;
        for (size_t k = 0; k < 3; ++k) {
            const size_t v = size_t(m.indices[3 * t + k]) * 3;
            if (v + 2 >= m.verts.size()) break;
            const float* q = &m.verts[v];
            for (int a = 0; a < 3; ++a) p.push_back(w[a] * q[0] + w[4 + a] * q[1] + w[8 + a] * q[2] + w[12 + a]);
        }
        if (p.size() != 9) continue;
        std::vector<uint32_t> idx = {0, 1, 2};
        clip_to_rect(r.data(), p, none, none, idx);
        const uint32_t first = static_cast<uint32_t>(pos.size() / 3);
        pos.insert(pos.end(), p.begin(), p.end());
        for (uint32_t i : idx) out.indices.push_back(first + i);
        if (perTriangle)
            out.surfaces.insert(out.surfaces.end(), idx.size() / 3, t < m.surfaces.size() ? m.surfaces[t] : kNoSurface);
    }
    if (!perTriangle) out.surfaces = m.surfaces;
    for (size_t a = 0; a < 3; ++a) {
        float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
        for (size_t i = a; i < pos.size(); i += 3) { lo = std::min(lo, pos[i]); hi = std::max(hi, pos[i]); }
        middle[a] = pos.empty() ? 0.0f : 0.5f * (lo + hi);
        for (size_t i = a; i < pos.size(); i += 3) pos[i] -= middle[a];
    }
    return out;
}

std::vector<char> props_in(const WorldScene& s, const PieceRect& r) {
    std::vector<char> in(s.props.size(), 0);
    for (size_t i = 0; i < in.size(); ++i) {
        const uint32_t on = s.props[i].on;   // what a stand holds goes with its stand, which comes first
        in[i] = on < i ? in[on] : static_cast<char>(stands_in(r, s.props[i].world));
    }
    return in;
}

/// By a prop's own number: whether a prop with it is in.
using OwnIn = std::unordered_map<uint64_t, bool>;
OwnIn own_in(const WorldScene& s, const std::vector<char>& in) {
    OwnIn out;
    for (size_t i = 0; i < in.size(); ++i)
        if (const uint64_t own = s.props[i].own) {
            bool& b = out[own];
            b = b || in[i];
        }
    return out;
}

Lies collision_lies(const WorldScene& s, const CollisionInstance& c, const PieceRect& r, const OwnIn& own) {
    if (c.group == "prop" && c.token)
        if (const auto it = own.find(c.token); it != own.end()) return it->second ? Lies::In : Lies::Out;
    if (c.group == "obs" && c.mesh < s.collision.meshes.size()) return mesh_lies(s.collision.meshes[c.mesh], c.world, r);
    return stands_in(r, c.world) ? Lies::In : Lies::Out;
}

void cut_lamps(WorldScene& s, const PieceRect& r, const float by[2], const std::unordered_set<uint64_t>& propIds) {
    auto& L = s.environment.lights;
    std::erase_if(L.lights, [&](const auto& l) { return !in_piece(r, l.position[0], l.position[1]); });
    std::vector<int> now(L.groups.size(), -1);
    for (const auto& l : L.lights)
        if (l.groupIndex >= 0 && size_t(l.groupIndex) < now.size()) now[size_t(l.groupIndex)] = 0;
    decltype(L.groups) groups;
    std::unordered_set<uint64_t> groupIds;
    for (size_t i = 0; i < now.size(); ++i) {
        if (now[i] < 0) continue;
        now[i] = static_cast<int>(groups.size());
        groups.push_back(L.groups[i]);
        groups.back().lights = 0;
        groupIds.insert(groups.back().guid);
    }
    L.groups = std::move(groups);
    for (auto& l : L.lights) {
        l.groupIndex = l.groupIndex >= 0 && size_t(l.groupIndex) < now.size() ? now[size_t(l.groupIndex)] : -1;
        if (l.groupIndex >= 0) ++L.groups[size_t(l.groupIndex)].lights;
        l.position[0] -= by[0];
        l.position[1] -= by[1];
    }
    std::erase_if(L.portals, [&](const auto& p) {
        Box b;
        b.add_all(p.points, 3);
        return !b.touches(r);
    });
    for (auto& p : L.portals) move_points(p.points, 3, by);
    std::erase_if(L.volumes, [&](const auto& v) { return !in_piece(r, v.position[0], v.position[1]); });
    for (auto& v : L.volumes) {
        v.position[0] -= by[0];
        v.position[1] -= by[1];
        move_points(v.floodPoints, 3, by);
    }
    L.portalLights = std::min(L.portalLights, static_cast<uint32_t>(L.portals.size()));
    L.volumeLights = std::min(L.volumeLights, static_cast<uint32_t>(L.volumes.size()));

    // The layers name props and lamp groups by their ids.
    auto& y = s.environment.layers;
    std::erase_if(y.props, [&](const auto& p) { return !propIds.count(p.first); });
    std::erase_if(y.lights, [&](const auto& g) { return !groupIds.count(g.first); });
    std::unordered_set<uint32_t> used;
    for (const auto& p : y.props) used.insert(p.second.begin(), p.second.end());
    for (const auto& g : y.lights) used.insert(g.second.begin(), g.second.end());
    std::erase_if(y.layers, [&](const auto& l) { return !used.count(l.id); });
}

void cut_water(Water& w, const PieceRect& r, const float by[2]) {
    // The sea lies everywhere at one height; its cells are cut with the ground.
    std::vector<River> rivers;
    for (const River& v : w.rivers)
        for (const auto& [a, b] : runs_in(v.points, 3, r)) {
            River n = v;
            n.points = points_of(v.points, 3, a, b);
            const size_t to = std::min(v.reaches.size(), b + 1), from = std::min(a, to);
            n.reaches.assign(v.reaches.begin() + static_cast<std::ptrdiff_t>(from), v.reaches.begin() + static_cast<std::ptrdiff_t>(to));
            move_points(n.points, 3, by);
            rivers.push_back(std::move(n));
        }
    w.rivers = std::move(rivers);
    for (auto& f : w.surfaces) f.points = clip_outline(f.points, r);
    std::erase_if(w.surfaces, [](const auto& f) { return f.points.empty(); });
    for (auto& f : w.surfaces) move_points(f.points, 2, by);
    for (auto& f : w.volumes) f.vertices = clip_outline(f.vertices, r);
    std::erase_if(w.volumes, [](const auto& f) { return f.vertices.empty(); });
    for (auto& f : w.volumes) move_points(f.vertices, 2, by);
    decltype(w.shore.chains) chains;
    for (const auto& c : w.shore.chains)
        for (const auto& [a, b] : runs_in(c.points, 2, r)) {
            auto n = c;
            n.points = points_of(c.points, 2, a, b);
            move_points(n.points, 2, by);
            chains.push_back(std::move(n));
        }
    w.shore.chains = std::move(chains);
    w.riverShapes.clear();     // build_water_shapes makes them again from the points above
    w.surfaceShapes.clear();
}

} // namespace

bool parse_piece(const std::string& text, PieceRect& rect, std::string& why) {
    float v[4];
    if (!numbers(text, 4, v)) { why = "needs four numbers: x0,y0,x1,y1"; return false; }
    rect = {std::min(v[0], v[2]), std::min(v[1], v[3]), std::max(v[0], v[2]), std::max(v[1], v[3])};
    if (!(rect[0] < rect[2]) || !(rect[1] < rect[3])) { why = "is a line, not a rectangle"; return false; }
    return true;
}

bool parse_piece_around(const std::string& text, PieceRect& rect, std::string& why) {
    float v[3];
    if (!numbers(text, 3, v)) { why = "needs three numbers: x,y,size"; return false; }
    rect = piece_around(v[0], v[1], v[2]);
    if (!(v[2] > 0) || !(rect[0] < rect[2]) || !(rect[1] < rect[3])) { why = "needs a size above 0"; return false; }
    return true;
}

PieceRect piece_around(float x, float y, float size) {
    const float h = size * 0.5f;
    return {x - h, y - h, x + h, y + h};
}

std::string piece_name(const PieceRect& r) {
    const auto n = [](double v) { return std::to_string(std::llround(v)); };
    return "piece_" + n(r[0]) + "_" + n(r[1]) + "_" + n(double(r[2]) - r[0]) + "x" + n(double(r[3]) - r[1]);
}

PieceCounts count_piece(const WorldScene& s, const PieceRect& r) {
    PieceCounts out;
    std::vector<char> used(s.models.size(), 0);
    const auto used_now = [&] { return static_cast<size_t>(std::count(used.begin(), used.end(), char(1))); };
    const std::vector<char> in = props_in(s, r);
    for (size_t i = 0; i < in.size(); ++i)
        if (in[i]) {
            ++out.props;
            if (s.props[i].model < used.size()) used[s.props[i].model] = 1;
        }
    out.propModels = used_now();
    for (const ZoneInstance& z : s.zones.instances)
        if (stands_in(r, z.world)) {
            ++out.plants;
            if (z.model < used.size()) used[z.model] = 1;
        }
    out.models = used_now();
    for (const auto& l : s.environment.lights.lights) out.lamps += in_piece(r, l.position[0], l.position[1]);
    for (const MapDecal& d : s.extras.decals.decals) out.decals += in_piece(r, d.position[0], d.position[1]);
    const OwnIn own = own_in(s, in);
    for (const CollisionInstance& c : s.collision.instances) out.collision += collision_lies(s, c, r, own) != Lies::Out;
    if (s.terrain.present)
        for (const TerrainChunk& c : s.terrain.chunks) {
            if (!overlaps(r, c.rect)) continue;
            ++out.chunks;
            for (int j = 0; j + 1 < c.samples; ++j)
                for (int i = 0; i + 1 < c.samples; ++i) {
                    float b[4];
                    tile_rect(c, i, j, b);
                    out.tiles += overlaps(r, b) && !terrain_tile_is_hole(c, i, j);
                }
        }
    return out;
}

void cut_sky(Sky& sky, const MapPiece& p, std::vector<uint32_t>* old) {
    const PieceRect r = {p.rect[0], p.rect[1], p.rect[2], p.rect[3]};
    std::vector<char> keep(sky.zones.size(), 0);
    std::unordered_set<uint64_t> second;   // the blocks laid over a place, wherever their own shape is
    for (size_t i = 0; i < keep.size(); ++i)
        if (zone_touches(sky.zones[i], r)) {
            keep[i] = 1;
            if (sky.zones[i].bindTarget) second.insert(sky.zones[i].bindTarget);
        }
    std::vector<EnvZone> zones;
    if (old) old->clear();
    for (size_t i = 0; i < keep.size(); ++i) {
        EnvZone& z = sky.zones[i];
        if (!keep[i] && !(z.guid && second.count(z.guid))) continue;
        if (old) old->push_back(static_cast<uint32_t>(i));
        double area = 0;   // how much of the piece it covers: a still sky takes the largest one's haze
        for (auto& shape : z.shapes) {
            std::vector<float> v;
            for (const auto& q : shape) v.insert(v.end(), {q[0], q[1]});
            area += outline_area(clip_outline(v, r));
            for (auto& q : shape) { q[0] -= p.shift[0]; q[1] -= p.shift[1]; }
        }
        z.area = static_cast<float>(area);
        for (auto& s : z.shapeInfo) { s.center[0] -= p.shift[0]; s.center[1] -= p.shift[1]; }
        cut_cutouts(z.particleFieldCutouts, r, p.shift);
        zones.push_back(std::move(z));
    }
    sky.zones = std::move(zones);
    cut_cutouts(sky.particleFieldCutouts, r, p.shift);
    for (int k = 0; k < 4; ++k) sky.mapRect[k] = r[size_t(k)] - p.shift[k & 1];
}

PieceCut cut_to_piece(WorldScene& s, const PieceRect& r, bool toMiddle) {
    PieceCut cut;
    if (count_piece(s, r).empty()) {
        cut.why = "There is nothing in this piece of the map.";
        return cut;
    }
    MapPiece piece;
    std::copy(r.begin(), r.end(), piece.rect);
    if (toMiddle) {   // whole numbers: the file says them, and adding them back gives the old place
        piece.shift[0] = std::round(0.5f * (r[0] + r[2]));
        piece.shift[1] = std::round(0.5f * (r[1] + r[3]));
    }
    std::copy(s.bounds, s.bounds + 4, piece.mapBounds);
    piece.hasMapBounds = s.hasBounds;
    const float* by = piece.shift;
    const auto move = [&](float* p) { p[0] -= by[0]; p[1] -= by[1]; };

    // The props, and what names one by its number.
    const std::vector<char> in = props_in(s, r);
    const OwnIn own = own_in(s, in);
    std::vector<Lies> lies;
    lies.reserve(s.collision.instances.size());
    for (const CollisionInstance& c : s.collision.instances) lies.push_back(collision_lies(s, c, r, own));
    cut.propNow.assign(s.props.size(), kGone);
    std::vector<PropInstance> props;
    std::unordered_set<uint64_t> propIds;
    for (size_t i = 0; i < in.size(); ++i) {
        if (!in[i]) continue;
        cut.propNow[i] = static_cast<uint32_t>(props.size());
        PropInstance p = std::move(s.props[i]);
        move(&p.world[12]);
        move(p.pos);
        if (p.on < cut.propNow.size()) p.on = cut.propNow[p.on];
        if (p.guid) propIds.insert(p.guid);
        props.push_back(std::move(p));
    }
    s.props = std::move(props);
    const auto gone = [&](uint32_t& p) {
        p = p < cut.propNow.size() ? cut.propNow[p] : kGone;
        return p == kGone;
    };
    std::erase_if(s.motion.animatedProps, gone);

    // The plants, and the models both use.
    std::erase_if(s.zones.instances, [&](const ZoneInstance& z) { return !stands_in(r, z.world); });
    for (ZoneInstance& z : s.zones.instances) move(&z.world[12]);
    std::vector<uint32_t> modelNow(s.models.size(), kGone);
    for (const PropInstance& p : s.props) if (p.model < modelNow.size()) modelNow[p.model] = 0;
    for (const ZoneInstance& z : s.zones.instances) if (z.model < modelNow.size()) modelNow[z.model] = 0;
    std::vector<PropModel> models;
    for (size_t i = 0; i < modelNow.size(); ++i)
        if (modelNow[i] != kGone) {
            modelNow[i] = static_cast<uint32_t>(models.size());
            models.push_back(s.models[i]);
        }
    s.models = std::move(models);
    const auto model = [&](uint32_t& m) { m = m < modelNow.size() ? modelNow[m] : kGone; };
    for (PropInstance& p : s.props) model(p.model);
    for (ZoneInstance& z : s.zones.instances) model(z.model);
    for (ZoneLayer& l : s.zones.layers) {
        for (ZoneLayerModel& m : l.models) model(m.model);
        model(l.subModel.model);
    }

    // The solid things: only the hulls still used.
    std::vector<uint32_t> meshNow(s.collision.meshes.size(), kGone);
    Collision solid;
    for (size_t i = 0; i < lies.size(); ++i) {
        CollisionInstance c = std::move(s.collision.instances[i]);
        if (lies[i] == Lies::Out || c.mesh >= meshNow.size()) continue;
        if (lies[i] == Lies::Across) {
            float middle[3];
            CollisionMesh m = cut_wall(s.collision.meshes[c.mesh], c.world, r, middle);
            if (m.indices.empty()) continue;
            const float w[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, middle[0], middle[1], middle[2], 1};
            std::copy(w, w + 16, c.world);
            c.mesh = static_cast<uint32_t>(solid.meshes.size());
            solid.meshes.push_back(std::move(m));
        } else {
            uint32_t& now = meshNow[c.mesh];
            if (now == kGone) {
                now = static_cast<uint32_t>(solid.meshes.size());
                solid.meshes.push_back(s.collision.meshes[c.mesh]);
            }
            c.mesh = now;
        }
        move(&c.world[12]);
        solid.instances.push_back(std::move(c));
    }
    s.collision = std::move(solid);

    cut_ground(s.terrain, r, by);
    cut_water(s.water, r, by);
    cut_lamps(s, r, by, propIds);

    // Weather and light by place.
    std::vector<uint32_t> zoneWas;
    cut_sky(s.environment.sky, piece, &zoneWas);
    std::erase_if(s.extras.spawns.blocks, [&](auto& b) {
        if (b.kind != "local") return false;
        const auto it = std::find(zoneWas.begin(), zoneWas.end(), static_cast<uint32_t>(b.index));
        if (it == zoneWas.end()) return true;
        b.index = static_cast<int>(it - zoneWas.begin());
        return false;
    });
    auto& samples = s.environment.cubemaps.samples;
    std::erase_if(samples, [&](const auto& c) { return !in_piece(r, c.position[0], c.position[1]); });
    for (auto& c : samples) move(c.position);

    // The painted pictures, and which props they print on.
    std::vector<uint32_t> decalNow(s.extras.decals.decals.size(), kGone);
    std::vector<MapDecal> decals;
    std::vector<DecalLook> looks;
    for (size_t i = 0; i < decalNow.size(); ++i) {
        MapDecal& d = s.extras.decals.decals[i];
        if (!in_piece(r, d.position[0], d.position[1])) continue;
        decalNow[i] = static_cast<uint32_t>(decals.size());
        move(d.position);
        decals.push_back(std::move(d));
        if (i < s.extras.decalLooks.size()) looks.push_back(s.extras.decalLooks[i]);
    }
    s.extras.decals.decals = std::move(decals);
    s.extras.decalLooks = std::move(looks);
    std::erase_if(s.extras.decalProps, [&](DecalOnProp& d) {
        if (gone(d.prop) || d.decal >= decalNow.size() || decalNow[d.decal] == kGone) return true;
        d.decal = decalNow[d.decal];
        model(d.model);
        return false;
    });

    // Points, areas and sounds.
    const auto has_volume = [](const auto& a) { return a.extents[0] != 0 || a.extents[1] != 0 || a.extents[2] != 0; };
    std::erase_if(s.extras.mission.points, [&](const auto& p) { return !in_piece(r, p.position[0], p.position[1]); });
    for (auto& p : s.extras.mission.points) move(p.position);
    std::erase_if(s.extras.areas.areas, [&](const auto& a) {
        Box b;
        b.add_all(a.points, 3);
        if (a.points.empty() || has_volume(a)) b.add(a.position[0], a.position[1], std::max(std::fabs(a.extents[0]), std::fabs(a.extents[1])));
        return !b.touches(r);
    });
    for (auto& a : s.extras.areas.areas) {
        move_points(a.points, 3, by);
        if (!a.points.empty() && !has_volume(a)) continue;   // its volume is empty, not one at 0, 0
        for (float* p : {a.position, a.pointInterior, a.pointExterior}) move(p);
        for (auto& p : a.portals) move(p.position);
    }
    std::erase_if(s.extras.audio.regions, [&](const auto& a) {
        Box b;
        b.add_all(a.points, 3);
        if (a.points.empty()) b.add(a.position[0], a.position[1], std::max(a.radius, 0.0f));
        return !b.touches(r);
    });
    for (auto& a : s.extras.audio.regions) {
        move_points(a.points, 3, by);
        if (a.points.empty() || a.position[0] != 0 || a.position[1] != 0) move(a.position);
    }
    std::erase_if(s.mapDef.propSounds, [&](const MapPropSound& p) { return !propIds.count(p.guid); });

    for (int k = 0; k < 4; ++k) s.bounds[k] = r[size_t(k)] - by[k & 1];
    s.hasBounds = true;
    s.piece = piece;
    cut.ok = true;
    return cut;
}

void clip_to_rect(const float rect[4], std::vector<float>& pos, std::vector<float>& nrm, std::vector<float>& uv,
                  std::vector<uint32_t>& idx) {
    const bool hasN = !nrm.empty() && nrm.size() == pos.size(), hasUv = !uv.empty() && uv.size() / 2 == pos.size() / 3;
    for (int side = 0; side < 4; ++side) {
        const size_t ax = size_t(side & 1);
        const bool low = side < 2;
        const float at = rect[low ? ax : ax + 2];
        const auto out = [&](uint32_t v) { return low ? pos[size_t(v) * 3 + ax] < at : pos[size_t(v) * 3 + ax] > at; };
        std::map<std::pair<uint32_t, uint32_t>, uint32_t> made;   // one new vertex for a cut edge, so no cracks
        const auto cross = [&](uint32_t a, uint32_t b) {
            if (a > b) std::swap(a, b);
            const auto [it, fresh] = made.try_emplace({a, b}, static_cast<uint32_t>(pos.size() / 3));
            if (!fresh) return it->second;
            const float pa = pos[size_t(a) * 3 + ax], pb = pos[size_t(b) * 3 + ax], t = (at - pa) / (pb - pa);
            const auto mix = [&](std::vector<float>& v, size_t n) {
                for (size_t k = 0; k < n; ++k) {
                    const float x = v[size_t(a) * n + k], y = v[size_t(b) * n + k];
                    v.push_back(x + t * (y - x));
                }
            };
            mix(pos, 3);
            pos[pos.size() - 3 + ax] = at;
            if (hasUv) mix(uv, 2);
            if (hasN) {
                mix(nrm, 3);
                float* m = &nrm[nrm.size() - 3];
                if (const float len = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]); len > 0)
                    for (int k = 0; k < 3; ++k) m[k] /= len;
            }
            return it->second;
        };
        std::vector<uint32_t> now;
        now.reserve(idx.size());
        for (size_t i = 0; i + 2 < idx.size(); i += 3) {
            const uint32_t v[3] = {idx[i], idx[i + 1], idx[i + 2]};
            const bool o[3] = {out(v[0]), out(v[1]), out(v[2])};
            const int n = int(o[0]) + int(o[1]) + int(o[2]);
            if (n == 3) continue;
            if (n == 0) { now.insert(now.end(), v, v + 3); continue; }
            uint32_t poly[4];
            size_t c = 0;
            for (int k = 0; k < 3; ++k) {
                const int m = (k + 1) % 3;
                if (!o[k]) poly[c++] = v[k];
                if (o[k] != o[m]) poly[c++] = cross(v[k], v[m]);
            }
            for (size_t k = 1; k + 1 < c; ++k) now.insert(now.end(), {poly[0], poly[k], poly[k + 1]});
        }
        idx = std::move(now);
    }
    // Only the vertices still used, in their order.
    std::vector<uint32_t> at(pos.size() / 3, kGone);
    for (uint32_t i : idx) at[i] = 0;
    uint32_t n = 0;
    for (size_t i = 0; i < at.size(); ++i) {
        if (at[i] == kGone) continue;
        std::copy_n(&pos[i * 3], 3, &pos[size_t(n) * 3]);
        if (hasN) std::copy_n(&nrm[i * 3], 3, &nrm[size_t(n) * 3]);
        if (hasUv) std::copy_n(&uv[i * 2], 2, &uv[size_t(n) * 2]);
        at[i] = n++;
    }
    pos.resize(size_t(n) * 3);
    if (hasN) nrm.resize(size_t(n) * 3);
    if (hasUv) uv.resize(size_t(n) * 2);
    for (uint32_t& i : idx) i = at[i];
}

void blank_outside(const float rect[4], const float cell[4], int width, int height, int channels, const uint8_t* fill,
                   std::vector<uint8_t>& px) {
    if (width <= 0 || height <= 0 || px.size() < size_t(width) * size_t(height) * size_t(channels)) return;
    const double dx = (double(cell[2]) - cell[0]) / width, dy = (double(cell[3]) - cell[1]) / height;
    if (!(dx > 0) || !(dy > 0)) return;
    // The first and last column and row that touch the piece, and one more on each side for smooth sampling.
    const auto to = [](double v, int hi) { return static_cast<int>(std::clamp(v, -1.0, static_cast<double>(hi))); };
    const int x0 = to(std::floor((rect[0] - cell[0]) / dx) - 1, width), x1 = to(std::ceil((rect[2] - cell[0]) / dx), width);
    const int y0 = to(std::floor((cell[3] - rect[3]) / dy) - 1, height), y1 = to(std::ceil((cell[3] - rect[1]) / dy), height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            if (y >= y0 && y <= y1 && x >= x0 && x <= x1) continue;
            std::memcpy(&px[(size_t(y) * size_t(width) + size_t(x)) * size_t(channels)], fill, size_t(channels));
        }
}

} // namespace castlemist::world
