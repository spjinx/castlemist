/// @file
/// @brief Splitting a triangle list into reversed-twin pairs and lone triangles
///        (render/reversed_twins.h), the rule Game 1:1 uses to keep its forced
///        two-sided mode from drawing the inside of GW2's double-sided shells.

#include "test_framework.h"

#include "reversed_twins.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <set>
#include <vector>

namespace r = castlemist::render;

namespace {

using Pos = std::array<float, 3>;

/// A position lookup over a plain vertex array, the shape the view hands in.
struct Positions {
    std::vector<Pos> v;
    Pos operator()(uint16_t i) const { return v[i]; }
};

/// One triangle as the set of its three positions in winding order, so two lists
/// can be compared without caring which index a vertex happens to carry.
std::vector<std::array<Pos, 3>> trianglesOf(const std::vector<uint16_t>& idx, const Positions& p, size_t from,
                                            size_t count) {
    std::vector<std::array<Pos, 3>> out;
    for (size_t t = from; t < from + count; t += 3) out.push_back({p(idx[t]), p(idx[t + 1]), p(idx[t + 2])});
    return out;
}

}  // namespace

// The warclaw case (MODL 3376226, geoset 4): GW2 makes a surface double-sided by
// shipping a second copy of each triangle at the SAME positions with the winding
// reversed and the normal flipped -- through separate vertices, so the pair shares
// no index. The client culls CCW, so one copy is ever visible. Drawn two-sided the
// two tie on depth, the later one wins, and on that model it was the inward copy:
// every visible pixel had its normal facing away and the rim term painted the body
// white. The pair must be found by position, not by index.
CM_TEST(reversed_twins, pairs_a_reversed_copy_that_shares_no_index) {
    Positions p{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0},     // outward copy
                 {0, 0, 0}, {1, 0, 0}, {0, 1, 0}}};   // the same corners, separate vertices
    std::vector<uint16_t> idx = {0, 1, 2, 3, 5, 4};    // second triangle wound the other way

    const size_t paired = r::partitionReversedTwins(idx, p);

    CHECK_EQ(paired, size_t(6));
    CHECK_EQ(idx.size(), size_t(6));
}

// A lone triangle -- a cape, a skirt, a hair card -- has no back copy, and is the
// whole reason the view forces two-sided at all: culled, it vanishes from behind.
// It must stay out of the paired range, and the pairs must come first so each
// range is one contiguous index-buffer slice.
CM_TEST(reversed_twins, keeps_lone_triangles_after_the_pairs) {
    Positions p{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0},      // lone sheet
                 {5, 0, 0}, {6, 0, 0}, {5, 1, 0},      // pair, outward
                 {5, 0, 0}, {6, 0, 0}, {5, 1, 0}}};    // pair, reversed
    std::vector<uint16_t> idx = {0, 1, 2, 3, 4, 5, 6, 8, 7};
    const std::vector<uint16_t> before = idx;

    const size_t paired = r::partitionReversedTwins(idx, p);

    CHECK_EQ(paired, size_t(6));
    // Same triangles, same windings -- only their order changed.
    const auto all = trianglesOf(idx, p, 0, idx.size());
    const auto orig = trianglesOf(before, p, 0, before.size());
    using TriSet = std::multiset<std::array<Pos, 3>>;
    const bool sameTriangles = TriSet(all.begin(), all.end()) == TriSet(orig.begin(), orig.end());
    CHECK(sameTriangles);
    // The lone sheet is the one triangle past the paired range.
    const auto lone = trianglesOf(idx, p, paired, idx.size() - paired);
    CHECK_EQ(lone.size(), size_t(1));
    CHECK(lone[0][0] == (Pos{0, 0, 0}));
}

// Winding is cyclic: (a,b,c), (b,c,a) and (c,a,b) are one triangle facing one way.
// A twin written starting from another corner is still a twin, and an exact
// duplicate wound the SAME way is not one -- it faces the same side, so culling
// would not hide either copy and pairing it would buy nothing.
CM_TEST(reversed_twins, compares_windings_cyclically) {
    Positions p{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}};
    std::vector<uint16_t> rotatedTwin = {0, 1, 2, 1, 0, 2};   // (b,a,c) == reverse of (a,b,c)
    CHECK_EQ(r::partitionReversedTwins(rotatedTwin, p), size_t(6));

    std::vector<uint16_t> sameWay = {0, 1, 2, 1, 2, 0};       // (b,c,a) == (a,b,c)
    CHECK_EQ(r::partitionReversedTwins(sameWay, p), size_t(0));
}

// Degenerate triangles (two corners at one position) have no winding to reverse;
// they stay lone rather than pairing with each other. A trailing partial triangle
// is not a triangle and is left exactly where it was.
CM_TEST(reversed_twins, leaves_degenerates_and_a_partial_tail_alone) {
    Positions p{{{0, 0, 0}, {0, 0, 0}, {1, 0, 0}}};
    std::vector<uint16_t> idx = {0, 1, 2, 1, 0, 2, 2};
    const size_t paired = r::partitionReversedTwins(idx, p);
    CHECK_EQ(paired, size_t(0));
    CHECK_EQ(idx.size(), size_t(7));
    CHECK_EQ(idx[6], uint16_t(2));
}

// -0 and +0 are one coordinate. A reversed copy whose corner was written as -0
// (a mirrored export, a negated axis) is still the same surface; left unpaired,
// both copies draw, tie on depth, and the inward one can win.
CM_TEST(reversed_twins, treats_signed_zeros_as_one_position) {
    Positions p{{{0.0f, 0, 0}, {1, 0, 0}, {0, 1, 0},
                 {-0.0f, 0, 0}, {1, 0, 0}, {0, 1, 0}}};
    std::vector<uint16_t> idx = {0, 1, 2, 3, 5, 4};
    CHECK_EQ(r::partitionReversedTwins(idx, p), size_t(6));
}

// A NaN or infinite corner has no position to match on: never paired, so the
// triangle keeps the forced two-sided state it had before twins were split out.
CM_TEST(reversed_twins, never_pairs_a_non_finite_triangle) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Positions p{{{nan, 0, 0}, {1, 0, 0}, {0, 1, 0}}};
    std::vector<uint16_t> idx = {0, 1, 2, 0, 2, 1};
    CHECK_EQ(r::partitionReversedTwins(idx, p), size_t(0));
}

// Two faces can coincide in the bind pose yet follow different bones; once posed
// apart each is its own single-sided sheet and must stay visible from behind. A
// reversed pair only counts when matching corners carry the same skinning.
CM_TEST(reversed_twins, requires_matching_skinning_at_each_corner) {
    Positions p{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0},
                 {0, 0, 0}, {1, 0, 0}, {0, 1, 0}}};
    std::vector<uint16_t> idx = {0, 1, 2, 3, 5, 4};

    auto sameBones = [](uint16_t) { return r::CornerInfluence{(1u << 8) | 255u, 0, 0, 0}; };
    std::vector<uint16_t> a = idx;
    CHECK_EQ(r::partitionReversedTwins(a, p, sameBones), size_t(6));

    // Vertex 4 (the reversed copy's corner at (1,0,0)) follows another bone.
    auto otherBone = [](uint16_t i) {
        return r::CornerInfluence{((i == 4 ? 2u : 1u) << 8) | 255u, 0, 0, 0};
    };
    std::vector<uint16_t> b = idx;
    CHECK_EQ(r::partitionReversedTwins(b, p, otherBone), size_t(0));
}

// The Shader view keeps 32-bit indices for its merged vertex buffer.
CM_TEST(reversed_twins, pairs_with_32_bit_indices) {
    const std::vector<Pos> at = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    std::vector<uint32_t> idx = {70000, 70001, 70002, 5, 6, 7, 80000, 80002, 80001};
    const auto pos = [&](uint32_t i) {
        return i >= 80000 ? at[i - 80000] : i >= 70000 ? at[i - 70000] : Pos{float(i), 9, float(i * i)};
    };
    CHECK_EQ(r::partitionReversedTwins(idx, pos), size_t(6));
    CHECK_EQ(idx[6], uint32_t(5));  // the lone triangle goes last
}

// Against a plain look at every pair of triangles, on random triangles over a few points: many
// duplicates, twins, degenerates, bad coordinates and corners that differ in skinning only.
CM_TEST(reversed_twins, matches_a_search_over_every_pair) {
    std::mt19937 rng(94);
    const float inf = std::numeric_limits<float>::infinity();
    const float coords[] = {0.0f, -0.0f, 1.0f, 2.5f};
    size_t pairedEver = 0;
    for (int round = 0; round < 200; ++round) {
        struct Vertex { Pos p; uint32_t bone; };
        std::vector<Vertex> verts(6 + rng() % 40);
        for (Vertex& v : verts) {
            v = {{coords[rng() % 4], coords[rng() % 4], coords[rng() % 3]}, static_cast<uint32_t>(rng() % 8 ? 1 : 2)};
            if (rng() % 40 == 0) v.p[1] = inf;
        }
        std::vector<uint16_t> idx(3 * (1 + rng() % 60) + rng() % 3);
        for (uint16_t& i : idx) i = static_cast<uint16_t>(500 + rng() % verts.size());
        const auto pos = [&](uint16_t i) { return verts[i - 500].p; };
        const auto bones = [&](uint16_t i) { return r::CornerInfluence{verts[i - 500].bone, 0, 0, 0}; };

        const size_t tris = idx.size() / 3;
        auto same = [&](uint16_t a, uint16_t b) { return pos(a) == pos(b) && bones(a) == bones(b); };
        auto usable = [&](size_t t) {
            const Pos a = pos(idx[t * 3]), b = pos(idx[t * 3 + 1]), c = pos(idx[t * 3 + 2]);
            for (const Pos& p : {a, b, c})
                for (const float x : p)
                    if (!std::isfinite(x)) return false;
            return a != b && b != c && a != c;
        };
        std::vector<uint16_t> pairs, lone;
        for (size_t t = 0; t < tris; ++t) {
            bool twin = false;
            for (size_t o = 0; o < tris && !twin; ++o)
                for (size_t turn = 0; turn < 3 && !twin && usable(t) && usable(o); ++turn)
                    twin = same(idx[t * 3], idx[o * 3 + turn]) && same(idx[t * 3 + 1], idx[o * 3 + (turn + 2) % 3]) &&
                           same(idx[t * 3 + 2], idx[o * 3 + (turn + 1) % 3]);
            auto& out = twin ? pairs : lone;
            out.insert(out.end(), idx.begin() + static_cast<std::ptrdiff_t>(t * 3), idx.begin() + static_cast<std::ptrdiff_t>(t * 3 + 3));
        }
        const size_t want = pairs.size();
        pairs.insert(pairs.end(), lone.begin(), lone.end());
        pairs.insert(pairs.end(), idx.begin() + static_cast<std::ptrdiff_t>(tris * 3), idx.end());

        CHECK_EQ(r::partitionReversedTwins(idx, pos, bones), want);
        CHECK(idx == pairs);
        pairedEver += want;
    }
    CHECK(pairedEver > 0);
}
