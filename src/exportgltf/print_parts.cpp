/// @file
/// @brief Which see-through parts hide something once they are solid (judge_parts, print_internal.h):
///        a veil in front of a face, a glass with something in it.
///
/// Both are found by what lies behind what, not by names. All of it is measured in the pose the
/// model is made in, where a face is upright.

#include "print_internal.h"

#include <cstring>
#include <map>
#include <numeric>
#include <unordered_map>

namespace castlemist::exportgltf::print {
namespace {

constexpr double kVeil = 0.4;       // of the face behind a sheet: glasses hide less
constexpr double kHeld = 0.23;      // of the glass's own area: what is in it
constexpr double kClose = 0.0035;   // of the model's size, from the glass to what is in it: half a millimetre of 150
constexpr double kNear = 0.02;      // further than this it is no coat
constexpr double kCoat = 0.1;       // of the glass's area lies further from the solid parts than it does as a rule
constexpr double kSmall = 0.05;     // of the model's size: smaller glass is not looked at
constexpr double kLittle = 0.02;    // of the solid parts' area: less glass than that is not worth a file

/// Finds what a ray goes through.
class Rays {
public:
    Rays(const PrintSoup& s, const std::vector<std::array<float, 3>>& at) : soup(s), points(at), order(s.triangles.size()) {
        tiles.reserve(order.size());
        for (const PrintSoup::Triangle& t : s.triangles) tiles.push_back(tile_of(t.uv));
        std::iota(order.begin(), order.end(), 0u);
        if (!order.empty()) build(0, order.size());
    }
    V3 corner(size_t t, size_t k) const {
        const auto& p = points[soup.triangles[t].point[k]];
        return {p[0], p[1], p[2]};
    }
    /// @p fn(distance, triangle) for all that the ray from @p from goes through, in any order, until one says true.
    template <class F>
    void through(V3 from, V3 way, F&& fn) const {
        if (nodes.empty()) return;
        uint32_t stack[64];
        int n = 0;
        stack[n++] = 0;
        const float inv[3] = {1 / way.x, 1 / way.y, 1 / way.z};
        while (n) {
            const Node& at = nodes[stack[--n]];
            float a = 0, b = 1e30f;
            for (int k = 0; k < 3; ++k) {
                const float p = (at.lo[k] - from[k]) * inv[k], q = (at.hi[k] - from[k]) * inv[k];
                a = std::max(a, std::min(p, q)), b = std::min(b, std::max(p, q));
            }
            if (!(a <= b)) continue;
            if (!at.count) {
                stack[n++] = at.first;
                stack[n++] = at.first + 1;
                continue;
            }
            for (uint32_t i = at.first; i < at.first + at.count; ++i)
                if (const float d = hit(order[i], from, way); d > 0 && fn(d, order[i])) return;
        }
    }

private:
    struct Node {
        float lo[3], hi[3];
        uint32_t first = 0, count = 0;   ///< its triangles, or without any the first of its two halves
    };
    const PrintSoup& soup;
    const std::vector<std::array<float, 3>>& points;
    std::vector<uint32_t> order;
    std::vector<Tile> tiles;
    std::vector<Node> nodes;

    void build(size_t first, size_t last) {
        struct Job {
            uint32_t node;
            size_t first, last;
        };
        nodes.emplace_back();
        std::vector<Job> jobs{{0, first, last}};
        while (!jobs.empty()) {
            const Job j = jobs.back();
            jobs.pop_back();
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            for (size_t i = j.first; i < j.last; ++i)
                for (size_t k = 0; k < 3; ++k) {
                    const V3 p = corner(order[i], k);
                    for (int c = 0; c < 3; ++c) lo[c] = std::min(lo[c], p[c]), hi[c] = std::max(hi[c], p[c]);
                }
            for (int c = 0; c < 3; ++c) nodes[j.node].lo[c] = lo[c], nodes[j.node].hi[c] = hi[c];
            if (j.last - j.first <= 6) {
                nodes[j.node].first = static_cast<uint32_t>(j.first), nodes[j.node].count = static_cast<uint32_t>(j.last - j.first);
                continue;
            }
            int axis = 0;
            for (int c = 1; c < 3; ++c)
                if (hi[c] - lo[c] > hi[axis] - lo[axis]) axis = c;
            const auto middle = [&](uint32_t t) { return corner(t, 0)[axis] + corner(t, 1)[axis] + corner(t, 2)[axis]; };
            const size_t half = (j.first + j.last) / 2;
            std::nth_element(order.begin() + static_cast<std::ptrdiff_t>(j.first), order.begin() + static_cast<std::ptrdiff_t>(half),
                             order.begin() + static_cast<std::ptrdiff_t>(j.last), [&](uint32_t a, uint32_t b) { return middle(a) < middle(b); });
            const auto next = static_cast<uint32_t>(nodes.size());
            nodes[j.node].first = next;
            nodes.emplace_back();
            nodes.emplace_back();
            jobs.push_back({next, j.first, half});
            jobs.push_back({next + 1, half, j.last});
        }
    }
    float hit(size_t t, V3 from, V3 way) const {
        const V3 a = corner(t, 0), e = corner(t, 1) - a, f = corner(t, 2) - a, p = cross(way, f);
        const float det = dot(e, p);
        if (std::abs(det) < 1e-12f) return -1;
        const V3 s = from - a;
        const float u = dot(s, p) / det;
        if (u < 0 || u > 1) return -1;
        const V3 q = cross(s, e);
        const float v = dot(way, q) / det;
        if (v < 0 || u + v > 1) return -1;
        const float d = dot(f, q) / det;
        const PrintSoup::Triangle& tri = soup.triangles[t];
        if (d <= 0 || tri.mask < 0) return d;
        const PrintSoup::Mask& m = soup.masks[static_cast<size_t>(tri.mask)];
        const float w = 1 - u - v;
        return picture_at(m, tri.uv[0][0] * w + tri.uv[1][0] * u + tri.uv[2][0] * v, tri.uv[0][1] * w + tri.uv[1][1] * u + tri.uv[2][1] * v, tiles[t]) >= m.cut ? d : -1;
    }
};

struct Box {
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    void add(V3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    bool holds(V3 p) const { return p.x >= lo.x && p.y >= lo.y && p.z >= lo.z && p.x <= hi.x && p.y <= hi.y && p.z <= hi.z; }
    bool meets(const Box& o) const {
        return lo.x <= o.hi.x && lo.y <= o.hi.y && lo.z <= o.hi.z && o.lo.x <= hi.x && o.lo.y <= hi.y && o.lo.z <= hi.z;
    }
    float size() const { return hi.x < lo.x ? 0.0f : length(hi - lo); }
};

class Judge {
public:
    Judge(PrintSoup& s, const std::vector<std::array<float, 3>>& at, const std::vector<PartRange>& p)
        : soup(s), rest(at), parts(p), rays(s, at), piece(s.triangles.size(), -1), part(s.triangles.size(), -1), box(p.size()) {
        for (size_t i = 0; i < parts.size(); ++i) {
            for (size_t t = parts[i].first; t < parts[i].last; ++t) {
                part[t] = static_cast<int>(i);
                for (size_t k = 0; k < 3; ++k) box[i].add(rays.corner(t, k));
            }
            whole.add(box[i].lo), whole.add(box[i].hi);
        }
    }
    void veils();
    void glasses();

private:
    PrintSoup& soup;
    const std::vector<std::array<float, 3>>& rest;
    const std::vector<PartRange>& parts;
    const Rays rays;
    std::vector<int> piece;       ///< per triangle: which connected piece of its part it is in; -1: not split yet
    std::vector<double> areas;    ///< per piece
    std::vector<int> part;        ///< per triangle
    std::vector<Box> box;         ///< per part
    Box whole;

    bool solid(size_t t) const { return soup.triangles[t].kind == PrintKind::Body; }
    bool clear(const PartRange& p) const { return p.first < p.last && soup.triangles[p.first].kind == PrintKind::SeeThrough; }
    V3 normal(size_t t) const { return cross(rays.corner(t, 1) - rays.corner(t, 0), rays.corner(t, 2) - rays.corner(t, 0)); }
    double area(size_t t) const { return length(normal(t)) / 2; }
    void split(const PartRange& p);
    static std::vector<int> meant(const std::map<int, int>& hits);
    void mark(const std::map<int, int>& hits, PrintHint hint);
    bool holds_something(size_t at, std::map<int, int>& by) const;
    bool coats(const PartRange& p, float gap) const;
};

/// Names the pieces of a part: triangles that share a place.
void Judge::split(const PartRange& p) {
    if (p.first == p.last || piece[p.first] >= 0) return;
    struct Hash {
        size_t operator()(const std::array<float, 3>& v) const {
            uint32_t w[3];
            std::memcpy(w, v.data(), sizeof w);
            return (w[0] * size_t{73856093}) ^ (w[1] * size_t{19349663}) ^ (w[2] * size_t{83492791});
        }
    };
    std::unordered_map<std::array<float, 3>, int, Hash> known;
    std::vector<int> up;
    const auto root = [&](int a) {
        while (up[static_cast<size_t>(a)] != a) a = up[static_cast<size_t>(a)] = up[static_cast<size_t>(up[static_cast<size_t>(a)])];
        return a;
    };
    const auto place = [&](size_t t, size_t k) {
        const auto [it, made] = known.try_emplace(rest[soup.triangles[t].point[k]], static_cast<int>(up.size()));
        if (made) up.push_back(it->second);
        return root(it->second);
    };
    for (size_t t = p.first; t < p.last; ++t)
        for (size_t k = 1; k < 3; ++k) {
            const int a = place(t, 0), b = place(t, k);
            up[static_cast<size_t>(b)] = a;
        }
    std::unordered_map<int, int> name;
    for (size_t t = p.first; t < p.last; ++t) {
        const auto [it, made] = name.try_emplace(place(t, 0), static_cast<int>(areas.size()));
        if (made) areas.push_back(0);
        piece[t] = it->second;
        areas[static_cast<size_t>(it->second)] += area(t);
    }
}

/// @p hits: how many rays went through each piece. What only a few met is not part of it.
std::vector<int> Judge::meant(const std::map<int, int>& hits) {
    int all = 0;
    for (const auto& [_, n] : hits) all += n;
    std::vector<int> out;
    for (const auto& [p, n] : hits)
        if (n * 20 >= all) out.push_back(p);
    return out;
}

void Judge::mark(const std::map<int, int>& hits, PrintHint hint) {
    const std::vector<int> pieces = meant(hits);
    for (size_t t = 0; t < soup.triangles.size(); ++t)
        if (soup.triangles[t].hint == PrintHint::None && std::binary_search(pieces.begin(), pieces.end(), piece[t])) soup.triangles[t].hint = hint;
}

/// Looks at the face from the front: is there a see-through sheet before most of it?
void Judge::veils() {
    Box eyes;
    V3 front{};
    double all = 0;
    for (const PartRange& p : parts)
        for (size_t t = p.first; p.eyes && t < p.last; ++t) {
            front = front + normal(t) * 0.5f, all += area(t);
            for (size_t k = 0; k < 3; ++k) eyes.add(rays.corner(t, k));
        }
    front.z = 0;
    const float facing = length(front);
    if (!(all > 0) || facing < 0.15 * all) return;   // eyes at the sides of the head
    front = front * (1 / facing);
    const V3 side{-front.y, front.x, 0}, middle = (eyes.lo + eyes.hi) * 0.5f, wide = eyes.hi - eyes.lo;
    const float w = (std::abs(wide.x * side.x) + std::abs(wide.y * side.y)) / 2;   // half of both eyes
    if (!(w > 0)) return;

    struct Seen { int part; std::vector<int> through; };
    std::vector<Seen> seen;
    std::map<int, int> near_eyes;
    for (int r = -34; r <= 8; ++r)
        for (int c = -9; c <= 9; ++c) {
            const V3 from = middle + side * (0.1f * static_cast<float>(c) * w) + V3{0, 0, 0.07f * static_cast<float>(r) * w} + front * (12 * w);
            float skin = 14.5f * w;
            int what = -1;
            std::vector<std::pair<float, uint32_t>> sheets;
            rays.through(from, front * -1.0f, [&](float d, uint32_t t) {
                if (!solid(t)) sheets.emplace_back(d, t);
                else if (d < skin) skin = d, what = part[t];
                return false;
            });
            if (what < 0) continue;
            Seen s{what, {}};
            for (const auto& [d, t] : sheets)
                if (d < skin && clear(parts[static_cast<size_t>(part[t])])) s.through.push_back(static_cast<int>(t));
            if (r >= -8 && !parts[static_cast<size_t>(what)].eyes) ++near_eyes[what];
            seen.push_back(std::move(s));
        }
    // The face is what is round the eyes. A mask that hides the eyes is not one.
    int face = -1, most = 0, eyes_seen = 0, looked = 0, covered = 0;
    for (const auto& [p, n] : near_eyes)
        if (n > most) most = n, face = p;
    std::map<int, int> by;
    for (const Seen& s : seen) {
        const bool eye = parts[static_cast<size_t>(s.part)].eyes;
        if (!eye && s.part != face) continue;
        eyes_seen += eye, ++looked;
        covered += !s.through.empty();
    }
    if (!eyes_seen || covered < kVeil * looked) return;
    for (const Seen& s : seen) {
        if (s.part != face && !parts[static_cast<size_t>(s.part)].eyes) continue;
        std::vector<int> pieces;
        for (const int t : s.through) {
            split(parts[static_cast<size_t>(part[static_cast<size_t>(t)])]);
            pieces.push_back(piece[static_cast<size_t>(t)]);
        }
        std::sort(pieces.begin(), pieces.end());
        pieces.erase(std::unique(pieces.begin(), pieces.end()), pieces.end());
        for (const int p : pieces) ++by[p];
    }
    mark(by, PrintHint::OverFace);
}

/// Looks out from solid parts near the see-through part @p at: are there some that are only seen through it?
/// @p by: how many of those looks went through each see-through piece.
bool Judge::holds_something(size_t at, std::map<int, int>& by) const {
    static const std::vector<V3> ways = [] {
        std::vector<V3> out;
        for (int i = 0; i < 40; ++i) {
            const float z = 1 - (2 * static_cast<float>(i) + 1) / 40, r = std::sqrt(1 - z * z), a = static_cast<float>(i) * 2.39996323f;
            out.push_back({r * std::cos(a), r * std::sin(a), z});
        }
        return out;
    }();
    double glass = 0, sum = 0;
    for (size_t t = parts[at].first; t < parts[at].last; ++t) glass += area(t);
    std::vector<std::pair<double, uint32_t>> in;
    std::map<int, double> inside_box;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!box[i].meets(box[at]) || parts[i].first == parts[i].last || !solid(parts[i].first)) continue;
        for (size_t t = parts[i].first; t < parts[i].last; ++t)
            if (const double a = area(t); a > 0 && box[at].holds((rays.corner(t, 0) + rays.corner(t, 1) + rays.corner(t, 2)) * (1.0f / 3))) {
                in.emplace_back(sum += a, static_cast<uint32_t>(t));
                inside_box[piece[t]] += a;
            }
    }
    if (in.empty()) return false;

    struct Piece { int inside = 0, open = 0; std::vector<float> gaps; std::map<int, int> by; };
    std::map<int, Piece> bodies;
    constexpr int kPoints = 400;
    int found = 0;
    for (int n = 0; n < kPoints; ++n) {
        const int k = n * 149 % kPoints;   // the first ones lie everywhere too
        if (n == 80 && !found) return false;
        const uint32_t t = std::lower_bound(in.begin(), in.end(), std::pair<double, uint32_t>{sum * (k + 0.5) / kPoints, 0u})->second;
        float u = std::fmod(static_cast<float>(k) * 0.7548777f, 1.0f), v = std::fmod(static_cast<float>(k) * 0.5698403f, 1.0f);
        if (u + v > 1) u = 1 - u, v = 1 - v;
        const V3 p = rays.corner(t, 0) * (1 - u - v) + rays.corner(t, 1) * u + rays.corner(t, 2) * v;
        int out = 0, covered = 0;
        float nearest = 1e30f;
        std::vector<int> through;
        for (const V3 way : ways) {
            bool shut = false;
            std::vector<int> here;
            float d0 = 1e30f;
            rays.through(p + way * (1e-4f * box[at].size()), way, [&](float d, uint32_t q) {
                if (solid(q)) shut = true;
                else if (soup.triangles[q].kind == PrintKind::SeeThrough) here.push_back(piece[q]), d0 = std::min(d0, d);
                return shut;
            });
            if (shut) continue;   // nobody looks in from there
            here.empty() ? ++out : ++covered;
            nearest = std::min(nearest, d0);
            std::sort(here.begin(), here.end());
            through.insert(through.end(), here.begin(), std::unique(here.begin(), here.end()));
        }
        if (out + covered < 2) continue;
        Piece& body = bodies[piece[t]];
        if (out * 5 >= out + covered) {
            ++body.open;
            continue;
        }
        ++found, ++body.inside;
        body.gaps.push_back(nearest);
        for (const int q : through) ++body.by[q];
    }
    // A lid or a floor is not in the glass: most of it is outside.
    double held = 0;
    std::vector<float> gaps;
    for (const auto& [p, b] : bodies) {
        const double inside = b.inside * sum / kPoints, open = b.open * sum / kPoints + areas[static_cast<size_t>(p)] - inside_box[p];
        if (inside <= open) continue;
        held += inside;
        gaps.insert(gaps.end(), b.gaps.begin(), b.gaps.end());
        for (const auto& [q, n] : b.by) by[q] += n;
    }
    if (gaps.empty()) return false;
    std::nth_element(gaps.begin(), gaps.begin() + static_cast<std::ptrdiff_t>(gaps.size() / 2), gaps.end());
    const float gap = gaps[gaps.size() / 2];
    return held >= kHeld * glass && gap >= kClose * whole.size() && !(gap < kNear * whole.size() && coats(parts[at], gap));
}

/// A see-through layer of fur or frost lies on the body all over: solid, it has the same shape. A bottle has a neck.
bool Judge::coats(const PartRange& p, float gap) const {
    std::vector<std::pair<double, uint32_t>> all;
    double sum = 0;
    for (size_t t = p.first; t < p.last; ++t)
        if (const double a = area(t); a > 0) all.emplace_back(sum += a, static_cast<uint32_t>(t));
    constexpr int kPoints = 300;
    int far = 0;
    for (int k = 0; k < kPoints; ++k) {
        const uint32_t t = std::lower_bound(all.begin(), all.end(), std::pair<double, uint32_t>{sum * (k + 0.5) / kPoints, 0u})->second;
        const V3 from = (rays.corner(t, 0) + rays.corner(t, 1) + rays.corner(t, 2)) * (1.0f / 3), n = normal(t);
        bool near = false;
        for (const float s : {1.0f, -1.0f})
            rays.through(from, n * (s / length(n)), [&](float d, uint32_t q) { return near = near || (solid(q) && d < 2 * gap); });
        far += !near;
    }
    return far < kCoat * kPoints;
}

void Judge::glasses() {
    std::map<int, int> by;
    std::vector<std::map<int, int>> found;
    for (const PartRange& p : parts) split(p);
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!clear(parts[i]) || box[i].size() < kSmall * whole.size()) continue;
        by.clear();
        if (holds_something(i, by)) found.push_back(by);
    }
    double solids = 0;
    for (size_t t = 0; t < soup.triangles.size(); ++t)
        if (solid(t)) solids += area(t);
    for (const auto& f : found) {
        double glass = 0;
        for (const int p : meant(f)) glass += areas[static_cast<size_t>(p)];
        if (glass >= kLittle * solids) mark(f, PrintHint::RoundSomething);
    }
}

} // namespace

void judge_parts(PrintSoup& soup, const std::vector<std::array<float, 3>>& rest, const std::vector<PartRange>& parts) {
    if (!soup.see_through) return;
    Judge judge(soup, rest, parts);
    judge.veils();
    judge.glasses();
}

} // namespace castlemist::exportgltf::print
