/// @file
/// @brief The order Game 1:1 draws a model's draws in (render/gw2bgfx_order.h): bgfx's default
///        sort with the program handle replaced by where the program was first made, so the
///        order depends on the model alone, never on bgfx handle numbers.

#include "test_framework.h"

#include "gw2bgfx_order.h"

#include <cstdint>
#include <string>
#include <vector>

namespace r = castlemist::render;

namespace {

/// The order as "0,2,5", so a mismatch prints both.
std::string seq(const std::vector<uint32_t>& order) {
    std::string s;
    for (const uint32_t i : order) s += (s.empty() ? "" : ",") + std::to_string(i);
    return s;
}

// Blend bytes as a state word carries them: source RGB factor in the low nibble, destination
// in the high one (bgfx's BGFX_STATE_BLEND_* values, 1 ZERO .. 6 INV_SRC_ALPHA).
constexpr uint8_t kOpaque = 0x00;
constexpr uint8_t kAlpha = 0x65;     // SRC_ALPHA, INV_SRC_ALPHA
constexpr uint8_t kScreen = 0x42;    // ONE, INV_SRC_COLOR
constexpr uint8_t kMultiply = 0x31;  // ZERO, SRC_COLOR
constexpr uint8_t kAlphaRef = 0x10;  // any nonzero alpha reference

}  // namespace

// bgfx's rank as its sort key holds it: opaque 0, an alpha reference alone 1, a blend 2 or 3
// by its source factor, plus one with an alpha reference -- in two bits, so 4 wraps to 0.
CM_TEST(gw2bgfx_order, blend_rank_follows_bgfx) {
    CHECK_EQ((int)r::gw2bgfx_blend_rank(kOpaque, 0), 0);
    CHECK_EQ((int)r::gw2bgfx_blend_rank(kOpaque, kAlphaRef), 1);
    CHECK_EQ((int)r::gw2bgfx_blend_rank(kMultiply, 0), 2);
    CHECK_EQ((int)r::gw2bgfx_blend_rank(kMultiply, kAlphaRef), 3);
    CHECK_EQ((int)r::gw2bgfx_blend_rank(kScreen, 0), 3);
    CHECK_EQ((int)r::gw2bgfx_blend_rank(kAlpha, 0), 3);
    CHECK_EQ((int)r::gw2bgfx_blend_rank(kAlpha, kAlphaRef), 0);   // 3 + 1, kept to two bits
    CHECK_EQ((int)r::gw2bgfx_blend_rank(0x0f, 0), 2);             // the largest source factor stays in the table
}

// The haunted door's eleven draws (MFT 123744) as they load, with the programs bgfx made for
// them on a fresh device (handles 9..16; draw 5 shares draw 0's shaders, 7 shares 6's, 9 shares
// 8's): alpha-blended draws with an alpha reference at 0, 5 and 10 (rank 0 after the wrap),
// screen-blended ones at 8 and 9 (rank 3), the rest opaque. bgfx drew them 0,5,1,2,3,4,6,7,10
// then 8,9 on that device; the order must be the same.
CM_TEST(gw2bgfx_order, door_draws_as_on_a_fresh_device) {
    const uint8_t a = r::gw2bgfx_blend_rank(kAlpha, kAlphaRef), s = r::gw2bgfx_blend_rank(kScreen, 0), o = 0;
    const std::vector<uint8_t> rank = {a, o, o, o, o, a, o, o, s, s, a};
    const std::vector<uint32_t> program = {9, 10, 11, 12, 13, 9, 14, 14, 15, 15, 16};
    CHECK_EQ(seq(r::gw2bgfx_draw_order(rank, program)), std::string("0,5,1,2,3,4,6,7,10,8,9"));
}

// The program ids only say which draws share a program: renumbered as a later load would
// number them, the order does not move.
CM_TEST(gw2bgfx_order, program_numbers_do_not_matter) {
    const uint8_t a = r::gw2bgfx_blend_rank(kAlpha, kAlphaRef), s = r::gw2bgfx_blend_rank(kScreen, 0), o = 0;
    const std::vector<uint8_t> rank = {a, o, o, o, o, a, o, o, s, s, a};
    const std::vector<uint32_t> fresh = {9, 10, 11, 12, 13, 9, 14, 14, 15, 15, 16};
    const std::vector<uint32_t> reused = {40, 3, 27, 5, 31, 40, 2, 2, 18, 18, 1};
    CHECK_EQ(seq(r::gw2bgfx_draw_order(rank, reused)), seq(r::gw2bgfx_draw_order(rank, fresh)));
}

// Within one rank, a draw sharing an earlier draw's program goes right after it; ranks go low
// to high; missing program ids count as programs of their own; nothing gives nothing.
CM_TEST(gw2bgfx_order, shared_programs_ranks_and_edges) {
    CHECK_EQ(seq(r::gw2bgfx_draw_order({0, 0, 0, 0}, {7, 8, 9, 7})), std::string("0,3,1,2"));
    CHECK_EQ(seq(r::gw2bgfx_draw_order({3, 0, 2, 0}, {1, 2, 3, 4})), std::string("1,3,2,0"));
    CHECK_EQ(seq(r::gw2bgfx_draw_order({0, 0, 0}, {5})), std::string("0,1,2"));
    CHECK(r::gw2bgfx_draw_order({}, {}).empty());
}

// Glass that samples the scene goes after the opaque draws (that scene) and before the blended
// ones; without glass nothing moves, so the door's order above holds through the new rank too.
CM_TEST(gw2bgfx_order, glass_between_opaque_and_blended) {
    const auto rank = [](uint8_t blend, uint8_t ref, bool glass) {
        return r::gw2bgfx_order_rank(r::gw2bgfx_blend_rank(blend, ref), glass);
    };
    // blended, glass (opaque state), opaque, glass (blended state), alpha-tested, multiply
    const std::vector<uint8_t> ranks = {rank(kScreen, 0, false), rank(kOpaque, 0, true),         rank(kOpaque, 0, false),
                                        rank(kAlpha, 0, true),   rank(kOpaque, kAlphaRef, false), rank(kMultiply, 0, false)};
    CHECK_EQ(seq(r::gw2bgfx_draw_order(ranks, {1, 2, 3, 4, 5, 6})), std::string("2,4,1,3,5,0"));

    const uint8_t a = rank(kAlpha, kAlphaRef, false), s = rank(kScreen, 0, false), o = rank(kOpaque, 0, false);
    CHECK_EQ(seq(r::gw2bgfx_draw_order({a, o, o, o, o, a, o, o, s, s, a}, {9, 10, 11, 12, 13, 9, 14, 14, 15, 15, 16})),
             std::string("0,5,1,2,3,4,6,7,10,8,9"));
}
