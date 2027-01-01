/// @file
/// @brief The body's surface out of its grid (surface_of), and with fewer triangles (simplify).
///
/// surface_of() is marching cubes (Lorensen and Cline 1987) with a table worked out here from two
/// rules instead of a printed one: on a face with two inside corners across from each other the
/// two are kept apart, and no side of a triangle lies flat in a face of the cube unless the
/// neighbour has it too. With both, every edge has two triangles whatever the values are.
///
/// simplify() collapses edges by the quadric error (Garland and Heckbert 1997), in boxes that
/// run side by side; a collapse that would open or fold the surface is not made.

#include "print_internal.h"

#include <bit>
#include <iterator>
#include <queue>

namespace castlemist::exportgltf::print {
namespace {

// ------------------------------------------------------------------ marching cubes --

/// Corner c is at (c & 1, c >> 1 & 1, c >> 2 & 1); an edge runs along an axis.
struct Edge { int from, to, axis; };
constexpr std::array<Edge, 12> cube_edges() {
    std::array<Edge, 12> out{};
    int n = 0;
    for (int axis = 0; axis < 3; ++axis)
        for (int c = 0; c < 8; ++c)
            if (!(c >> axis & 1)) out[static_cast<size_t>(n++)] = {c, c | 1 << axis, axis};
    return out;
}
constexpr std::array<Edge, 12> kEdges = cube_edges();

struct Case {
    std::vector<std::array<uint8_t, 3>> triangles;   ///< by edge; 12 + i = the middle of loop i
    std::vector<std::vector<uint8_t>> middles;       ///< the loops that need a point in their middle
};

int edge_between(int a, int b) {
    for (size_t e = 0; e < 12; ++e)
        if ((kEdges[e].from == a && kEdges[e].to == b) || (kEdges[e].from == b && kEdges[e].to == a)) return static_cast<int>(e);
    return -1;
}

/// Both edges lie in one face of the cube.
bool share_face(int a, int b) {
    const Edge &p = kEdges[static_cast<size_t>(a)], &q = kEdges[static_cast<size_t>(b)];
    for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 2; ++side) {
            const auto on = [&](int c) { return (c >> axis & 1) == side; };
            if (on(p.from) && on(p.to) && on(q.from) && on(q.to)) return true;
        }
    return false;
}

/// Cuts the loop into triangles without a cut inside a face; false when there is no such way.
bool cut_loop(const std::vector<uint8_t>& loop, std::vector<std::array<uint8_t, 3>>& out) {
    if (loop.size() == 3) {
        out.push_back({loop[0], loop[1], loop[2]});
        return true;
    }
    const size_t n = loop.size();
    for (size_t i = 0; i < n; ++i) {   // the ear at i + 1
        const uint8_t a = loop[i], b = loop[(i + 1) % n], c = loop[(i + 2) % n];
        if (share_face(a, c)) continue;
        std::vector<uint8_t> rest = loop;
        rest.erase(rest.begin() + static_cast<std::ptrdiff_t>((i + 1) % n));
        const size_t had = out.size();
        out.push_back({a, b, c});
        if (cut_loop(rest, out)) return true;
        out.resize(had);
    }
    return false;
}

std::array<Case, 256> build_cases() {
    std::array<Case, 256> cases;
    for (int inside = 1; inside < 255; ++inside) {
        // On each face: from where a walk round it leaves the inside to where it entered it.
        std::array<int, 12> next;
        next.fill(-1);
        for (int axis = 0; axis < 3; ++axis)
            for (int side = 0; side < 2; ++side) {
                const int u = 1 << (axis + 1) % 3, v = 1 << (axis + 2) % 3, base = side << axis;
                std::array<int, 4> ring = {base, base | u, base | u | v, base | v};   // round +axis
                if (side) std::swap(ring[1], ring[3]);   // as seen from inside the cube: so the triangles face out
                const auto corner = [&](int k) { return ring[static_cast<size_t>(k & 3)]; };
                const auto in = [&](int k) { return (inside >> corner(k) & 1) != 0; };
                for (int k = 0; k < 4; ++k) {
                    if (!in(k) || in(k + 1)) continue;
                    int first = k + 4;
                    while (in(first - 1)) --first;   // the run of inside corners that ends at k
                    next[static_cast<size_t>(edge_between(corner(k), corner(k + 1)))] = edge_between(corner(first - 1), corner(first));
                }
            }
        Case& c = cases[static_cast<size_t>(inside)];
        std::array<bool, 12> done{};
        for (size_t e = 0; e < 12; ++e) {
            if (next[e] < 0 || done[e]) continue;
            std::vector<uint8_t> loop;
            for (size_t at = e; !done[at]; at = static_cast<size_t>(next[at])) {
                done[at] = true;
                loop.push_back(static_cast<uint8_t>(at));
            }
            if (cut_loop(loop, c.triangles)) continue;
            const auto middle = static_cast<uint8_t>(12 + c.middles.size());
            for (size_t i = 0; i < loop.size(); ++i) c.triangles.push_back({loop[i], loop[(i + 1) % loop.size()], middle});
            c.middles.push_back(std::move(loop));
        }
    }
    return cases;
}

/// The edges of a block's own voxels that the surface crosses, numbered: 3 bits a voxel.
struct Crossed {
    std::array<uint64_t, 3 * kBlock / 64> bits{};
    std::array<uint16_t, 3 * kBlock / 64> before{};
    uint32_t base = 0, count = 0, middles = 0;
    uint32_t id(int voxel, int axis) const {
        const auto bit = static_cast<size_t>(voxel * 3 + axis);
        return base + before[bit >> 6] + static_cast<uint32_t>(std::popcount(bits[bit >> 6] & ((uint64_t{1} << (bit & 63)) - 1)));
    }
};

constexpr float kEnd = 0.03f;   // no point nearer to a voxel than this: points stay apart

} // namespace

Mesh surface_of(const Grid& grid, const std::vector<float>& value, float far_value, const Crew& crew) {
    static const std::array<Case, 256> kCases = build_cases();
    const size_t blocks = grid.at.size();
    // The values of a block and the first layer of its neighbours on the far sides.
    constexpr int kN = kB + 1;
    using Local = std::array<float, kN * kN * kN>;
    const auto load = [&](size_t b, Local& v) {
        const auto [bx, by, bz] = grid.at[b];
        for (int part = 0; part < 8; ++part) {
            const int nx = part & 1, ny = part >> 1 & 1, nz = part >> 2;
            const bool in = grid.holds(bx + nx, by + ny, bz + nz);
            const size_t cell = in ? grid.cell(bx + nx, by + ny, bz + nz) : 0;
            const int32_t from = in ? grid.index[cell] : -1;
            const float far = in ? far_value * static_cast<float>(grid.far[cell]) : far_value;
            for (int z = nz ? kB : 0; z < (nz ? kN : kB); ++z)
                for (int y = ny ? kB : 0; y < (ny ? kN : kB); ++y)
                    for (int x = nx ? kB : 0; x < (nx ? kN : kB); ++x)
                        v[static_cast<size_t>(x + kN * (y + kN * z))] =
                            from < 0 ? far : value[static_cast<size_t>(from) * kBlock + static_cast<size_t>(Grid::in_block(x, y, z))];
        }
    };
    const auto corners = [](const Local& v, int x, int y, int z) {
        int inside = 0;
        for (int c = 0; c < 8; ++c)
            if (v[static_cast<size_t>(x + (c & 1) + kN * (y + (c >> 1 & 1) + kN * (z + (c >> 2))))] < 0) inside |= 1 << c;
        return inside;
    };
    const auto crosses = [](int inside, int axis) { return (inside & 1) != (inside >> (1 << axis) & 1); };

    std::vector<Crossed> crossed(blocks);
    std::vector<uint32_t> triangles(blocks + 1, 0);
    crew.run(blocks, 64, [&](size_t first, size_t last) {
        Local v;
        for (size_t b = first; b < last; ++b) {
            load(b, v);
            Crossed& cr = crossed[b];
            for (int z = 0; z < kB; ++z)
                for (int y = 0; y < kB; ++y)
                    for (int x = 0; x < kB; ++x) {
                        const int inside = corners(v, x, y, z);
                        if (inside == 0 || inside == 255) continue;
                        const Case& c = kCases[static_cast<size_t>(inside)];
                        triangles[b + 1] += static_cast<uint32_t>(c.triangles.size());
                        cr.middles += static_cast<uint32_t>(c.middles.size());
                        for (int axis = 0; axis < 3; ++axis)
                            if (crosses(inside, axis)) {
                                const auto bit = static_cast<size_t>(Grid::in_block(x, y, z) * 3 + axis);
                                cr.bits[bit >> 6] |= uint64_t{1} << (bit & 63);
                            }
                    }
            for (size_t w = 0; w < cr.bits.size(); ++w) {
                cr.before[w] = static_cast<uint16_t>(cr.count);
                cr.count += static_cast<uint32_t>(std::popcount(cr.bits[w]));
            }
        }
    });
    uint64_t points = 0, faces = 0;
    for (size_t b = 0; b < blocks; ++b) {
        crossed[b].base = static_cast<uint32_t>(points);
        points += crossed[b].count + crossed[b].middles;
        faces += triangles[b + 1];
        triangles[b + 1] = static_cast<uint32_t>(faces);
    }
    if (points >= 0xfffffff0u || faces >= 0xfffffff0u) throw std::length_error("the surface has too many triangles");
    Mesh mesh;
    mesh.points.resize(points);
    mesh.triangles.resize(faces);

    const auto crossing = [](const Local& v, int x, int y, int z, int axis) {   // the point on that voxel's edge
        const float a = v[static_cast<size_t>(x + kN * (y + kN * z))];
        const float b = v[static_cast<size_t>(x + (axis == 0) + kN * (y + (axis == 1) + kN * (z + (axis == 2))))];
        const float t = std::clamp(a / (a - b), kEnd, 1 - kEnd);
        V3 p{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
        (axis == 0 ? p.x : axis == 1 ? p.y : p.z) += t;
        return p;
    };
    crew.run(blocks, 64, [&](size_t first, size_t last) {
        Local v;
        for (size_t b = first; b < last; ++b) {
            if (!crossed[b].count && triangles[b] == triangles[b + 1]) continue;
            load(b, v);
            const auto [bx, by, bz] = grid.at[b];
            const V3 origin{static_cast<float>(bx * kB), static_cast<float>(by * kB), static_cast<float>(bz * kB)};
            uint32_t middle = crossed[b].base + crossed[b].count, out = triangles[b];
            for (int z = 0; z < kB; ++z)
                for (int y = 0; y < kB; ++y)
                    for (int x = 0; x < kB; ++x) {
                        const int inside = corners(v, x, y, z);
                        if (inside == 0 || inside == 255) continue;
                        const int voxel = Grid::in_block(x, y, z);
                        for (int axis = 0; axis < 3; ++axis)
                            if (crosses(inside, axis)) mesh.points[crossed[b].id(voxel, axis)] = origin + crossing(v, x, y, z, axis);
                        const Case& c = kCases[static_cast<size_t>(inside)];
                        std::array<uint32_t, 16> id;
                        id.fill(0xffffffffu);
                        const auto point_of = [&](size_t e) {
                            if (id[e] != 0xffffffffu) return id[e];
                            const Edge& k = kEdges[e];
                            const int px = x + (k.from & 1), py = y + (k.from >> 1 & 1), pz = z + (k.from >> 2);
                            const auto n = (px | py | pz) < kB ? static_cast<int32_t>(b)
                                                               : grid.index[grid.cell(bx + (px >> 3), by + (py >> 3), bz + (pz >> 3))];
                            return id[e] = crossed[static_cast<size_t>(n)].id(Grid::in_block(px, py, pz), k.axis);
                        };
                        for (size_t m = 0; m < c.middles.size(); ++m) {
                            V3 sum;
                            for (const uint8_t e : c.middles[m]) {
                                const Edge& k = kEdges[e];
                                const V3 at{static_cast<float>(k.from & 1), static_cast<float>(k.from >> 1 & 1), static_cast<float>(k.from >> 2)};
                                // The values of the cell's far corners are in v, but not the ones past them.
                                const auto val = [&](int c8) {
                                    return v[static_cast<size_t>(x + (c8 & 1) + kN * (y + (c8 >> 1 & 1) + kN * (z + (c8 >> 2))))];
                                };
                                const float t = std::clamp(val(k.from) / (val(k.from) - val(k.to)), kEnd, 1 - kEnd);
                                sum = sum + at + V3{k.axis == 0 ? t : 0, k.axis == 1 ? t : 0, k.axis == 2 ? t : 0};
                            }
                            mesh.points[middle] = origin + V3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} +
                                                  sum * (1.0f / static_cast<float>(c.middles[m].size()));
                            id[12 + m] = middle++;
                        }
                        for (const auto& t : c.triangles) mesh.triangles[out++] = {point_of(t[0]), point_of(t[1]), point_of(t[2])};
                    }
        }
    });
    return mesh;
}

// ------------------------------------------------------------------------ simplify --

namespace {

struct D3 {
    double x = 0, y = 0, z = 0;
    D3 operator+(D3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    D3 operator-(D3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    D3 operator*(double s) const { return {x * s, y * s, z * s}; }
};
double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 cross(D3 a, D3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

/// The sum of squared distances to planes.
struct Quadric {
    double a00 = 0, a01 = 0, a02 = 0, a11 = 0, a12 = 0, a22 = 0, b0 = 0, b1 = 0, b2 = 0, c = 0;
    void add_plane(D3 n, double d) {
        a00 += n.x * n.x, a01 += n.x * n.y, a02 += n.x * n.z, a11 += n.y * n.y, a12 += n.y * n.z, a22 += n.z * n.z;
        b0 += n.x * d, b1 += n.y * d, b2 += n.z * d, c += d * d;
    }
    Quadric operator+(const Quadric& o) const {
        return {a00 + o.a00, a01 + o.a01, a02 + o.a02, a11 + o.a11, a12 + o.a12, a22 + o.a22, b0 + o.b0, b1 + o.b1, b2 + o.b2, c + o.c};
    }
    double at(D3 p) const {
        return p.x * (a00 * p.x + 2 * a01 * p.y + 2 * a02 * p.z + 2 * b0) + p.y * (a11 * p.y + 2 * a12 * p.z + 2 * b1) +
               p.z * (a22 * p.z + 2 * b2) + c;
    }
    bool lowest(D3& p) const {
        const double c00 = a11 * a22 - a12 * a12, c01 = a02 * a12 - a01 * a22, c02 = a01 * a12 - a02 * a11;
        const double det = a00 * c00 + a01 * c01 + a02 * c02, size = a00 + a11 + a22;
        if (std::abs(det) < 1e-4 * size * size * size) return false;
        const double c11 = a00 * a22 - a02 * a02, c12 = a01 * a02 - a00 * a12, c22 = a00 * a11 - a01 * a01;
        p = {-(c00 * b0 + c01 * b1 + c02 * b2) / det, -(c01 * b0 + c11 * b1 + c12 * b2) / det, -(c02 * b0 + c12 * b1 + c22 * b2) / det};
        return true;
    }
};

/// One box of the mesh, on its own. The points it shares with other boxes are fixed.
class Box {
public:
    std::vector<uint32_t> name;                 ///< per point: its number in the whole mesh
    std::vector<D3> pos;
    std::vector<uint8_t> fixed;
    std::vector<std::array<uint32_t, 3>> tri;   ///< [0] == [1]: gone

    void run(double tolerance) {
        limit_ = tolerance * tolerance;
        q_.assign(pos.size(), {});
        round_.assign(pos.size(), 0);
        around_.assign(pos.size(), {});
        for (uint32_t t = 0; t < tri.size(); ++t) {
            const D3 a = pos[tri[t][0]], b = pos[tri[t][1]], c = pos[tri[t][2]];
            D3 n = cross(b - a, c - a);
            const double len = std::sqrt(dot(n, n));
            for (const uint32_t v : tri[t]) around_[v].push_back(t);
            if (len < 1e-12) continue;
            n = n * (1 / len);
            for (const uint32_t v : tri[t]) q_[v].add_plane(n, -dot(n, a));
        }
        for (const auto& t : tri)
            for (size_t k = 0; k < 3; ++k)
                if (t[k] < t[(k + 1) % 3]) offer(t[k], t[(k + 1) % 3]);
        while (!queue_.empty()) {
            const Step s = queue_.top();
            queue_.pop();
            if (round_[s.keep] == s.round_keep && round_[s.drop] == s.round_drop) collapse(s);
        }
    }

private:
    struct Step {
        double error;
        uint32_t keep, drop, round_keep, round_drop;
        D3 to;
        bool operator<(const Step& o) const {   // the cheapest first, then by number: the same mesh every time
            return error != o.error ? error > o.error : keep != o.keep ? keep > o.keep : drop > o.drop;
        }
    };
    void offer(uint32_t a, uint32_t b) {
        if (fixed[a] && fixed[b]) return;
        if (fixed[b]) std::swap(a, b);   // a stays
        const Quadric q = q_[a] + q_[b];
        const D3 d = pos[a] - pos[b];
        D3 to = pos[a];
        if (!fixed[a]) {
            const D3 middle = (pos[a] + pos[b]) * 0.5;
            D3 best;
            if (q.lowest(best) && dot(best - middle, best - middle) <= 4 * dot(d, d)) {
                to = best;
            } else {
                to = middle;
                if (q.at(pos[a]) < q.at(to)) to = pos[a];
            }
            if (q.at(pos[b]) < q.at(to)) to = pos[b];
        }
        const double error = std::max(q.at(to), 0.0);
        // A little for the length: of two that cost nothing the shorter goes first.
        if (error <= limit_) queue_.push({error + 1e-7 * dot(d, d), a, b, round_[a], round_[b], to});
    }
    void ring(uint32_t v, std::vector<uint32_t>& out) const {
        out.clear();
        for (const uint32_t t : around_[v])
            for (const uint32_t p : tri[t])
                if (p != v) out.push_back(p);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }
    /// A triangle of @p v (without @p other) would turn over, or become a needle, with v at @p to.
    bool turns(uint32_t v, uint32_t other, D3 to) const {
        for (const uint32_t t : around_[v]) {
            const auto& c = tri[t];
            if (c[0] == other || c[1] == other || c[2] == other) continue;
            const size_t k = c[0] == v ? 0 : c[1] == v ? 1 : 2;
            const D3 a = pos[c[(k + 1) % 3]], b = pos[c[(k + 2) % 3]];
            const D3 was = cross(a - pos[v], b - pos[v]), now = cross(a - to, b - to);
            const double wl = dot(was, was), nl = dot(now, now), d = dot(was, now);
            const double longest = std::max({dot(b - a, b - a), dot(a - to, a - to), dot(b - to, b - to)});
            if (nl < 4e-4 * longest) return true;   // lower than 0.02 voxels
            if (d <= 0 || d * d < 0.36 * wl * nl) return true;
        }
        return false;
    }
    void collapse(const Step& s) {
        const uint32_t a = s.keep, b = s.drop;
        ring(a, ring_a_);
        ring(b, ring_b_);
        both_.clear();
        std::set_intersection(ring_a_.begin(), ring_a_.end(), ring_b_.begin(), ring_b_.end(), std::back_inserter(both_));
        if (both_.size() != 2) return;   // the surface would touch itself
        if (fixed[a])   // a's other neighbours are in other boxes: one of them may be b's too
            for (const uint32_t p : ring_b_)
                if (p != a && fixed[p] && p != both_[0] && p != both_[1]) return;
        // Each of the two loses a triangle, and needs three.
        if (around_[both_[0]].size() <= 3 || around_[both_[1]].size() <= 3) return;
        if (turns(a, b, s.to) || turns(b, a, s.to)) return;
        pos[a] = s.to;
        q_[a] = q_[a] + q_[b];
        for (const uint32_t t : around_[b]) {
            auto& c = tri[t];
            if (c[0] == a || c[1] == a || c[2] == a) {
                for (const uint32_t p : c)
                    if (p != b) std::erase(around_[p], t);
                c = {0, 0, 0};
            } else {
                for (uint32_t& p : c)
                    if (p == b) p = a;
                around_[a].push_back(t);
            }
        }
        around_[b].clear();
        ++round_[a], ++round_[b];
        ring(a, ring_a_);
        for (const uint32_t p : ring_a_) offer(std::min(a, p), std::max(a, p));
    }

    double limit_ = 0;
    std::vector<Quadric> q_;
    std::vector<uint32_t> round_;
    std::vector<std::vector<uint32_t>> around_;
    std::priority_queue<Step> queue_;
    std::vector<uint32_t> ring_a_, ring_b_, both_;
};

} // namespace

void simplify(Mesh& mesh, float tolerance, const Crew& crew, const std::function<void(double)>& progress) {
    constexpr int kRounds = 4;
    for (int round = 0; round < kRounds && !mesh.triangles.empty(); ++round) {
        // The boxes move by half a box, so what was fixed at a wall is free the next time.
        const float side = round < 2 ? 48.0f : 128.0f, shift = round % 2 ? side / 2 : 0;
        V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const V3& p : mesh.points) {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        std::array<size_t, 3> n;
        for (int k = 0; k < 3; ++k) n[static_cast<size_t>(k)] = static_cast<size_t>((hi[k] - lo[k] + shift) / side) + 1;
        const size_t boxes = n[0] * n[1] * n[2];
        const auto box_of = [&](V3 p) {
            const auto c = [&](int k) {
                return std::min(n[static_cast<size_t>(k)] - 1, static_cast<size_t>(std::max(0.0f, (p[k] - lo[k] + shift) / side)));
            };
            return static_cast<uint32_t>(c(0) + n[0] * (c(1) + n[1] * c(2)));
        };
        // A triangle is in the box of its first point; a point with triangles in two boxes is fixed.
        constexpr uint32_t kNone = 0xffffffffu, kMany = 0xfffffffeu;
        std::vector<uint32_t> home(mesh.triangles.size()), start(boxes + 1, 0), order(mesh.triangles.size());
        std::vector<uint32_t> owner(mesh.points.size(), kNone);
        for (size_t t = 0; t < mesh.triangles.size(); ++t) {
            const uint32_t b = box_of(mesh.points[mesh.triangles[t][0]]);
            home[t] = b;
            ++start[b + 1];
            for (const uint32_t p : mesh.triangles[t]) owner[p] = owner[p] == kNone || owner[p] == b ? b : kMany;
        }
        for (size_t b = 0; b < boxes; ++b) start[b + 1] += start[b];
        {
            std::vector<uint32_t> at(start.begin(), start.end() - 1);
            for (size_t t = 0; t < home.size(); ++t) order[at[home[t]]++] = static_cast<uint32_t>(t);
        }
        std::atomic<size_t> finished{0};
        crew.run(boxes, 1, [&](size_t first, size_t last) {
            for (size_t b = first; b < last; ++b) {
                const size_t from = start[b], to = start[b + 1];
                if (from == to) continue;
                Box box;
                for (size_t i = from; i < to; ++i)
                    for (const uint32_t p : mesh.triangles[order[i]]) box.name.push_back(p);
                std::sort(box.name.begin(), box.name.end());
                box.name.erase(std::unique(box.name.begin(), box.name.end()), box.name.end());
                for (const uint32_t p : box.name) {
                    box.pos.push_back({mesh.points[p].x, mesh.points[p].y, mesh.points[p].z});
                    box.fixed.push_back(owner[p] == kMany);
                }
                const auto local = [&](uint32_t p) {
                    return static_cast<uint32_t>(std::lower_bound(box.name.begin(), box.name.end(), p) - box.name.begin());
                };
                for (size_t i = from; i < to; ++i) {
                    const auto& t = mesh.triangles[order[i]];
                    box.tri.push_back({local(t[0]), local(t[1]), local(t[2])});
                }
                box.run(tolerance);
                for (size_t i = 0; i < box.name.size(); ++i)
                    if (!box.fixed[i])
                        mesh.points[box.name[i]] = {static_cast<float>(box.pos[i].x), static_cast<float>(box.pos[i].y), static_cast<float>(box.pos[i].z)};
                for (size_t i = 0; i < box.tri.size(); ++i) {
                    const auto& t = box.tri[i];
                    mesh.triangles[order[from + i]] = t[0] == t[1] ? std::array<uint32_t, 3>{0, 0, 0}
                                                                   : std::array<uint32_t, 3>{box.name[t[0]], box.name[t[1]], box.name[t[2]]};
                }
                const size_t done = finished.fetch_add(to - from) + (to - from);
                if (progress) progress((round + static_cast<double>(done) / static_cast<double>(order.size())) / kRounds);
            }
        });
        std::erase_if(mesh.triangles, [](const auto& t) { return t[0] == t[1]; });
        std::vector<uint32_t> renamed(mesh.points.size(), kNone);
        std::vector<V3> kept;
        kept.reserve(mesh.points.size() / 2);
        for (auto& t : mesh.triangles)
            for (uint32_t& p : t) {
                if (renamed[p] == kNone) renamed[p] = static_cast<uint32_t>(kept.size()), kept.push_back(mesh.points[p]);
                p = renamed[p];
            }
        mesh.points = std::move(kept);
    }
}

} // namespace castlemist::exportgltf::print
