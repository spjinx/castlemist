#pragma once
/// @file
/// @brief The order Game 1:1 (gw2bgfx_view.cpp) submits a model's draws in.
///
/// The view's draws go to bgfx view 0 in ViewMode::Sequential, so the order they are
/// submitted in is the order they are drawn in. That has to be decided here. bgfx's
/// default mode sorts a view by a key of three fields, high to low: a transparency rank,
/// the PROGRAM HANDLE, and a depth (0 for every draw here), keeping submit order among
/// equal keys. A handle number is whatever bgfx's allocator had free when the model
/// loaded: it depends on what was created and freed before, so the same model drew in a
/// different order on different loads, and where two surfaces cover the same pixels a
/// different one won. The haunted door (MFT 123744, clip "Unlurk" at 1.0 s) came out
/// white on one load and wood-brown with a pale frame on the next, in the same process.
///
/// The order kept is that key with the handle replaced by something that depends on the
/// model alone: the place in the load where the draw's program was first made. On a fresh
/// device bgfx hands program handles out in creation order (and a later draw whose shader
/// pair was already made shares the earlier program), so this is exactly the order the
/// first model loaded in a process was drawn in: the look every earlier shot of Game 1:1
/// recorded, and the one the Shader view agrees with on the door. Only the dependence on
/// earlier loads is gone. The order covers every draw; render() skips the ones a level hides
/// (Draw::hidden), and the per-material texture bake walks it too, as it has no depth test.
///
/// The rank is bgfx's own, quirk included: its key keeps two bits of it, so an alpha-
/// blended draw with an alpha reference (rank 4) sorts as 0, among the opaque draws.
/// Whether the client orders those draws the same way is not known.

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

namespace castlemist::render {

/// The transparency rank bgfx's default view mode sorts a draw by: the rank from
/// EncoderImpl::setState (external/bgfx/src/bgfx_p.h) -- 0 opaque, 2 or 3 by the source RGB
/// blend factor (ONE, SRC_COLOR, SRC_ALPHA, DST_ALPHA 3; the others 2), one more with an alpha
/// reference -- kept to the two bits the sort key holds (kSortKeyDraw0BlendMask), so 4 is 0.
/// @p blend is the state word's low blend byte, `(state & BGFX_STATE_BLEND_MASK) >>
/// BGFX_STATE_BLEND_SHIFT` truncated to 8 bits (source and destination RGB factors);
/// @p alphaRef is its BGFX_STATE_ALPHA_REF field.
inline uint8_t gw2bgfx_blend_rank(uint8_t blend, uint8_t alphaRef) {
    static constexpr uint8_t kRank[19] = {0, 2, 2, 3, 3, 2, 3, 2, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2};
    return static_cast<uint8_t>((kRank[(blend & 0xf) + (blend != 0 ? 1 : 0)] + (alphaRef != 0 ? 1 : 0)) & 0x3);
}

/// True for the ranks that are drawn before every blended one: opaque, and opaque with an
/// alpha test.
inline bool gw2bgfx_opaque_rank(uint8_t blendRank) { return blendRank < 2; }

/// Where a draw of @p blendRank goes in the order. Glass that samples the scene behind it goes
/// after everything opaque, which that scene is made of, and before everything blended, which
/// can be in front of it. The other draws keep their order among themselves, so a model without
/// glass is drawn as it was.
inline uint8_t gw2bgfx_order_rank(uint8_t blendRank, bool samplesScene) {
    if (samplesScene) return 2;
    return static_cast<uint8_t>(gw2bgfx_opaque_rank(blendRank) ? blendRank : blendRank + 1);
}

/// The draws' indices in bgfx's default order with the program handle replaced: by @p rank
/// (gw2bgfx_blend_rank through gw2bgfx_order_rank), then by the first index whose @p program is the same as the draw's
/// (any id that is equal exactly when two draws share a program), then by index. A draw
/// past the end of @p program counts as having a program of its own.
inline std::vector<uint32_t> gw2bgfx_draw_order(const std::vector<uint8_t>& rank, const std::vector<uint32_t>& program) {
    std::map<uint32_t, uint32_t> firstMade;
    std::vector<uint32_t> made(rank.size());
    for (uint32_t i = 0; i < rank.size(); ++i)
        made[i] = i < program.size() ? firstMade.emplace(program[i], i).first->second : i;
    std::vector<uint32_t> order(rank.size());
    for (uint32_t i = 0; i < rank.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        return rank[a] != rank[b] ? rank[a] < rank[b] : made[a] < made[b];
    });
    return order;
}

} // namespace castlemist::render
