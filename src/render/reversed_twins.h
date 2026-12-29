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

namespace detail {
/// Numbers distinct keys of N words from 0, in the order they come. A flat table: a model's
/// triangles are looked up here in every load.
template <size_t N>
class Numbers {
public:
    using Key = std::array<uint32_t, N>;
    void reserve(size_t n) {
        keys_.reserve(n);
        if (slots_.size() < n * 2) grow(std::bit_ceil(n * 2));
    }
    uint32_t add(const Key& k) {
        if (slots_.size() < (keys_.size() + 1) * 2) grow(slots_.empty() ? 64 : slots_.size() * 2);
        uint32_t& s = slots_[find(k)];
        if (!s) {
            keys_.push_back(k);
            s = static_cast<uint32_t>(keys_.size());
        }
        return s - 1;
    }
    bool has(const Key& k) const { return !slots_.empty() && slots_[find(k)] != 0; }

private:
    size_t find(const Key& k) const {   // its slot, or the empty one it would take
        uint64_t h = 1469598103934665603ull;
        for (const uint32_t v : k) h = (h ^ v) * 1099511628211ull;
        h ^= h >> 32;
        for (size_t i = static_cast<size_t>(h);; ++i) {
            const uint32_t s = slots_[i & (slots_.size() - 1)];
            if (!s || keys_[s - 1] == k) return i & (slots_.size() - 1);
        }
    }
    void grow(size_t slots) {
        slots_.assign(slots, 0);
        for (size_t i = 0; i < keys_.size(); ++i) slots_[find(keys_[i])] = static_cast<uint32_t>(i + 1);
    }
    std::vector<Key> keys_;
    std::vector<uint32_t> slots_;   ///< key number + 1; 0 = empty. A power of two, at most half full.
};
}  // namespace detail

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
    // Corners and triangles are compared by number: every distinct corner (and point) gets one,
    // once per vertex, so a triangle is three numbers.
    detail::Numbers<7> corners;   // x, y, z bits, then the influence
    detail::Numbers<3> points;    // x, y, z bits: the same point whatever the skinning
    constexpr uint32_t kUnread = ~0u, kNotFinite = ~0u - 1;
    struct Corner { uint32_t id = kUnread, point = 0; };
    auto read = [&](Index i) {
        const auto p = position(i);
        std::array<uint32_t, 3> at{};
        for (size_t k = 0; k < 3; ++k) {
            const float f = static_cast<float>(p[k]);
            if (!std::isfinite(f)) return Corner{kNotFinite, 0};
            at[k] = std::bit_cast<uint32_t>(f == 0.0f ? 0.0f : f);   // -0 == +0
        }
        const CornerInfluence w = influence(i);
        return Corner{corners.add({at[0], at[1], at[2], w[0], w[1], w[2], w[3]}), points.add(at)};
    };
    const size_t triCount = indices.size() / 3;
    size_t low = 0, span = 0;   // the vertices named: [low, low + span)
    if (triCount) {
        const auto [a, b] = std::minmax_element(indices.begin(), indices.begin() + static_cast<std::ptrdiff_t>(triCount * 3));
        low = *a;
        span = static_cast<size_t>(*b) - low + 1;
    }
    std::vector<Corner> known(std::min(span, indices.size() * 4));   // a stray far index is read each time
    auto cornerOf = [&](Index i) {
        const size_t at = static_cast<size_t>(i) - low;
        if (at >= known.size()) return read(i);
        if (known[at].id == kUnread) known[at] = read(i);
        return known[at];
    };

    using Tri = std::array<uint32_t, 3>;
    std::vector<Tri> canon(triCount);   // the smallest corner first; all zero: it pairs with nothing
    detail::Numbers<3> seen;
    seen.reserve(triCount);
    for (size_t t = 0; t < triCount; ++t) {
        const Corner a = cornerOf(indices[t * 3]), b = cornerOf(indices[t * 3 + 1]), c = cornerOf(indices[t * 3 + 2]);
        if (a.id == kNotFinite || b.id == kNotFinite || c.id == kNotFinite || a.point == b.point ||
            b.point == c.point || a.point == c.point) {
            canon[t] = {0, 0, 0};
            continue;
        }
        // Rotated so the smallest corner leads: the three rotations of one winding then
        // compare equal, and the reverse winding of (a,b,c) is exactly (a,c,b).
        Tri tri{a.id, b.id, c.id};
        std::rotate(tri.begin(), std::min_element(tri.begin(), tri.end()), tri.end());
        canon[t] = tri;
        seen.add(tri);
    }

    std::vector<Index> paired, lone;
    paired.reserve(indices.size());
    lone.reserve(indices.size());
    for (size_t t = 0; t < triCount; ++t) {
        const Tri& c = canon[t];
        const bool hasTwin = c[0] != c[1] && seen.has({c[0], c[2], c[1]});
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
