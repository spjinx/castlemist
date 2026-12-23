#pragma once
/// @file
/// @brief Finding GW2's reversed-copy double-sided triangles in a triangle list.
///
/// GW2 makes a surface double-sided in the mesh, not in the renderer: the geoset
/// carries a second copy of each triangle at the same three positions with the
/// winding reversed (and the normal flipped), through separate vertices. The client
/// draws every material with CULL_CCW, so from either side exactly one copy is
/// visible.
///
/// Game 1:1 forces two-sided rendering by default (State::forceTwoSided) so that
/// single-sided sheets -- capes, skirts, hair cards -- do not vanish from behind.
/// Applied to a reversed pair, that draws both copies at identical depth; under
/// LEQUAL the later one wins, and when that is the inward copy every visible pixel
/// shades with a normal facing away from the camera (Aurene's Prismatic Warclaw,
/// MODL 3376226: the rim term washed the whole body out).
///
/// So the view splits each forced-two-sided draw: triangles that have a reversed
/// twin keep the material's own cull, and only the lone ones are forced two-sided.
/// The split order lives in a second index buffer; the material's normal draw and
/// the UV bake keep the mesh's own triangle order. The Shader view does the same
/// (g_ibTwins): undivided, the coat skirts and flaps of armor showed dark patches of
/// their inward copy, and its light pass kept the other copy's normal.

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace castlemist::render {

/// The skinning a corner carries, for matching: four (bone, weight) entries that
/// compare equal exactly when two vertices follow the same bones by the same
/// amounts. A rigid or unskinned draw passes all zeros (noInfluence).
using CornerInfluence = std::array<uint32_t, 4>;

/// The influence lookup for draws whose vertices all move together.
struct NoInfluence {
    CornerInfluence operator()(uint32_t) const { return {0, 0, 0, 0}; }
};

/// Reorders the whole triangles of `indices` so every triangle with a reversed twin
/// comes first, and returns how many indices that paired range holds (a multiple
/// of 3). A twin is another triangle over the same three positions -- compared
/// bit-exactly, since the copies are duplicated vertices, except that -0 and +0 are
/// the same coordinate -- wound the other way, whose matching corners also carry
/// the same skinning (`influence`): two faces that coincide only in the bind pose
/// can be posed apart, and then each needs to stay visible from both sides.
/// Winding is compared cyclically. Degenerate triangles and triangles with a
/// non-finite coordinate never pair, and a trailing partial triangle is left in
/// place after the lone ones. Within each range the original order is kept.
///
/// `position(i)` returns vertex i's position as three floats; `influence(i)` its
/// CornerInfluence.
template <class Index, class PositionFn, class InfluenceFn = NoInfluence>
size_t partitionReversedTwins(std::vector<Index>& indices, PositionFn&& position,
                              InfluenceFn&& influence = InfluenceFn{}) {
    using Key = std::array<uint32_t, 7>;   // x, y, z bits, then the influence
    using Tri = std::array<Key, 3>;
    const size_t triCount = indices.size() / 3;

    bool finite = true;
    auto bitsOf = [&](float f) {
        if (!std::isfinite(f)) finite = false;
        return std::bit_cast<uint32_t>(f == 0.0f ? 0.0f : f);   // -0 == +0
    };
    auto keyOf = [&](Index i) {
        const auto p = position(i);
        const CornerInfluence w = influence(i);
        return Key{bitsOf(static_cast<float>(p[0])), bitsOf(static_cast<float>(p[1])),
                   bitsOf(static_cast<float>(p[2])), w[0], w[1], w[2], w[3]};
    };
    // Rotate so the smallest corner leads: the three rotations of one winding then
    // compare equal, and the reverse winding of (a,b,c) is exactly (a,c,b).
    auto canonical = [](Tri t) {
        const size_t lead = static_cast<size_t>(std::min_element(t.begin(), t.end()) - t.begin());
        std::rotate(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(lead), t.end());
        return t;
    };
    // Corners are the same point when their positions match, whatever the skinning.
    auto samePoint = [](const Key& a, const Key& b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; };

    std::vector<Tri> canon(triCount);
    std::vector<bool> unpairable(triCount, false);
    struct TriHash {
        size_t operator()(const Tri& t) const {
            uint64_t h = 1469598103934665603ull;
            for (const Key& k : t)
                for (const uint32_t v : k) h = (h ^ v) * 1099511628211ull;
            return static_cast<size_t>(h ^ (h >> 32));
        }
    };
    std::unordered_set<Tri, TriHash> seen;
    seen.reserve(triCount);
    for (size_t t = 0; t < triCount; ++t) {
        finite = true;
        const Tri tri{keyOf(indices[t * 3]), keyOf(indices[t * 3 + 1]), keyOf(indices[t * 3 + 2])};
        unpairable[t] = !finite || samePoint(tri[0], tri[1]) || samePoint(tri[1], tri[2]) ||
                        samePoint(tri[0], tri[2]);
        if (unpairable[t]) continue;
        canon[t] = canonical(tri);
        seen.insert(canon[t]);
    }

    std::vector<Index> paired, lone;
    paired.reserve(indices.size());
    lone.reserve(indices.size());
    for (size_t t = 0; t < triCount; ++t) {
        bool hasTwin = false;
        if (!unpairable[t]) {
            const Tri& c = canon[t];
            hasTwin = seen.count(Tri{c[0], c[2], c[1]}) != 0;
        }
        auto& out = hasTwin ? paired : lone;
        out.insert(out.end(), indices.begin() + static_cast<std::ptrdiff_t>(t * 3),
                   indices.begin() + static_cast<std::ptrdiff_t>(t * 3 + 3));
    }
    const size_t pairedCount = paired.size();
    paired.insert(paired.end(), lone.begin(), lone.end());
    paired.insert(paired.end(), indices.begin() + static_cast<std::ptrdiff_t>(triCount * 3), indices.end());
    indices = std::move(paired);
    return pairedCount;
}

}  // namespace castlemist::render
