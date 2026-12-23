/// @file
/// @brief Game 1:1's uniform bookkeeping (render/gw2bgfx_uniforms.h) on a fake device, with no
///        game data and no GPU: the two rare failures behind the reload fix.
///
/// - Out of uniform handles (bc6dda9, R41 M1): bgfx hands back an invalid handle past its 512,
///   and setting that one indexes its table with 65535. The host must never hold an invalid
///   handle, must stop at the budget without asking, must count handles freed since the last
///   frame, and must refuse one name as two types.
/// - A uniform no source has a value for (1e30269): a bgfx uniform keeps the last value set,
///   by any draw, so it must get zeros. R41 L1 found no test that seeds a value first; here a
///   draw does, and the next draw must not see it.
///
/// The real-data GPU cases (gw2bgfx_reload: load_out_of_uniform_handles_fails_cleanly,
/// uniform_without_a_value_is_zero_not_the_last_one_set) go through the surface; since the j/z fold
/// the second no longer reaches the zero fallback (see its comment), so only these cover it;
/// these run everywhere, without bgfx.

#include "test_framework.h"

#include "detail/backlight_hold.h"
#include "gw2bgfx_uniforms.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace r = castlemist::render;

namespace {

enum FakeType { kVec4, kMat3, kMat4 };

/// bgfx's uniform handles, as the table sees them: a fixed number of slots; a destroyed
/// handle stays in use until the next frame (flush); create past the slots gives the
/// invalid handle 0xffff, as bgfx's allocator does.
struct FakeUniforms {
    using Handle = uint16_t;
    using Type = FakeType;
    static Handle invalid() { return 0xffff; }
    static bool valid(Handle h) { return h != 0xffff; }
    static const char* typeName(Type t) { return t == kMat4 ? "Mat4" : t == kMat3 ? "Mat3" : "Vec4"; }

    explicit FakeUniforms(uint32_t slots) : slots(slots) {}

    uint32_t inUse() { return static_cast<uint32_t>(live.size() + pending.size()); }
    void flush() {
        ++flushes;
        for (const Handle h : pending) free.insert(h);
        pending.clear();
    }
    Handle create(const std::string&, Type, uint16_t num) {
        ++creates;
        lastNum = num;
        if (inUse() >= slots) return invalid();
        Handle h;
        if (!free.empty()) {
            h = *free.begin();
            free.erase(free.begin());
        } else {
            h = next++;
        }
        live.insert(h);
        return h;
    }
    void destroy(Handle h) {
        if (!valid(h) || !live.count(h)) {
            ++badDestroys;
            return;
        }
        live.erase(h);
        pending.insert(h);
    }

    uint32_t slots;
    std::set<Handle> live, pending, free;
    Handle next = 0;
    int flushes = 0, creates = 0, badDestroys = 0;
    uint16_t lastNum = 0;
};

using Table = r::Gw2bgfxUniformTable<FakeUniforms>;

/// True when @p s contains @p part, so a CHECK can name what it looks for.
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

struct V4 {
    float v[4];
};
using Values = std::map<std::string, V4>;

/// bgfx's uniform state as the draws see it: a name keeps the last value set, by any draw,
/// and a draw that sets nothing reads that.
struct StickyUniforms {
    std::map<std::string, std::vector<float>> last;
    void set(const std::string& name, const r::Gw2bgfxUniformValue& v) {
        if (!v.data) return;
        last[name].assign(v.data, v.data + 4 * static_cast<size_t>(v.num));
    }
};

/// One draw's pass over its declared uniforms, as the draw loops do it.
void drawWith(StickyUniforms& state, const std::vector<std::string>& declared, const Values& overrides,
              const Values& matConsts, const Values& engine) {
    for (const auto& name : declared) state.set(name, r::gw2bgfx_uniform_value(name, 1, overrides, matConsts, engine));
}

bool allZero(const std::vector<float>& v) {
    for (const float f : v)
        if (f != 0.0f) return false;
    return !v.empty();
}

}  // namespace

// ---- out of uniform handles (bc6dda9, R41 M1) ----

// The device runs out before the budget does (bgfx's createUniform gives 0xffff): the load
// fails and says why, and the name is not held -- asked again, it fails again rather than
// finding the invalid handle cached, and find() gives the invalid handle every caller skips.
CM_TEST(gw2bgfx_uniforms, invalid_handle_from_the_device_is_never_held) {
    FakeUniforms dev(2);
    Table t;
    bool drained = false;
    std::string why;
    CHECK(t.reserve(dev, "a", kVec4, 1, 512, drained, why));
    CHECK(t.reserve(dev, "b", kVec4, 1, 512, drained, why));
    CHECK_FALSE(t.reserve(dev, "c", kVec4, 1, 512, drained, why));
    CHECK(has(why, "out of uniform handles at 'c'"));
    CHECK_FALSE(FakeUniforms::valid(t.find("c")));
    CHECK_EQ(t.size(), (size_t)2);

    why.clear();
    CHECK_FALSE(t.reserve(dev, "c", kVec4, 1, 512, drained, why));
    CHECK(has(why, "out of uniform handles at 'c'"));
    CHECK_FALSE(FakeUniforms::valid(t.find("c")));

    t.release(dev);
    CHECK_EQ(dev.badDestroys, 0);   // nothing invalid was handed back either
    CHECK_EQ(dev.pending.size(), (size_t)2);
}

// At the budget (GW2_GAME11_UNIFORM_LIMIT, or bgfx's own 512) a new name fails without the
// device being asked, so bgfx never parses a shader into an invalid handle of its own.
CM_TEST(gw2bgfx_uniforms, budget_stops_a_new_name_before_the_device_is_asked) {
    FakeUniforms dev(512);
    Table t;
    bool drained = false;
    std::string why;
    CHECK(t.reserve(dev, "a", kVec4, 1, 2, drained, why));
    CHECK(t.reserve(dev, "b", kVec4, 1, 2, drained, why));
    CHECK(t.reserve(dev, "a", kVec4, 1, 2, drained, why));   // held already: no new handle
    CHECK_EQ(dev.creates, 2);
    CHECK_FALSE(t.reserve(dev, "c", kVec4, 1, 2, drained, why));
    CHECK_EQ(dev.creates, 2);
    CHECK(has(why, "out of uniform handles at 'c' (2 of 2 in use)"));
    CHECK_FALSE(FakeUniforms::valid(t.find("c")));
}

// Handles the previous model gave back stay in use until the next frame. The first shortfall
// of a load flushes one frame and checks again; a second one in the same load does not flush.
CM_TEST(gw2bgfx_uniforms, freed_handles_come_back_after_one_frame) {
    FakeUniforms dev(2);
    Table t;
    bool drained = false;
    std::string why;
    CHECK(t.reserve(dev, "old1", kVec4, 1, 2, drained, why));
    CHECK(t.reserve(dev, "old2", kVec4, 1, 2, drained, why));
    t.release(dev);
    CHECK_EQ(dev.inUse(), 2u);   // destroyed, not yet freed

    drained = false;   // a new load
    CHECK(t.reserve(dev, "new1", kVec4, 1, 2, drained, why));
    CHECK(drained);
    CHECK_EQ(dev.flushes, 1);
    CHECK(t.reserve(dev, "new2", kVec4, 1, 2, drained, why));
    CHECK_FALSE(t.reserve(dev, "new3", kVec4, 1, 2, drained, why));
    CHECK_EQ(dev.flushes, 1);
    CHECK(has(why, "out of uniform handles at 'new3'"));
}

// A failed load leaves nothing held once released, and the next load that fits gets valid
// handles for every name -- the fake-allocator case R41 M1 asks for.
CM_TEST(gw2bgfx_uniforms, load_after_a_failed_load_gets_valid_handles) {
    FakeUniforms dev(3);
    Table t;
    std::string why;
    bool drained = false;
    bool loaded = true;
    for (const char* name : {"u0", "u1", "u2", "u3"})
        if (!t.reserve(dev, name, kVec4, 1, 3, drained, why)) { loaded = false; break; }
    CHECK_FALSE(loaded);
    CHECK(has(why, "at 'u3'"));
    t.release(dev);   // destroyDraws on the failure
    CHECK_EQ(t.size(), (size_t)0);

    drained = false;
    for (const char* name : {"v0", "v1", "v2"}) {
        why.clear();
        CHECK(t.reserve(dev, name, kVec4, 1, 3, drained, why));
        CHECK(FakeUniforms::valid(t.find(name)));
    }
    CHECK_EQ(dev.badDestroys, 0);
}

// Character Creation tries on one item after another: each brings names of its own and shares some. The
// old item's go with it, so any number of items fits the budget; what is still worn keeps its handle.
CM_TEST(gw2bgfx_uniforms, names_go_with_the_part_that_used_them) {
    FakeUniforms dev(16);
    Table t;
    std::string why;
    bool drained = false;
    CHECK(t.reserve(dev, "body", kVec4, 1, 16, drained, why));
    const FakeUniforms::Handle body = t.find("body");
    for (int item = 0; item < 200; ++item) {
        drained = false;
        std::set<std::string> worn = {"body", "shared"};
        for (int k = 0; k < 5; ++k) worn.insert("item" + std::to_string(item) + "_" + std::to_string(k));
        for (const std::string& name : worn) CHECK(t.reserve(dev, name, kVec4, 1, 16, drained, why));
        t.release_unused(dev, worn);
        CHECK_EQ(t.size(), worn.size());
        for (const std::string& name : worn) CHECK(FakeUniforms::valid(t.find(name)));
    }
    CHECK_EQ(t.find("body"), body);
    CHECK_EQ(dev.badDestroys, 0);
    t.release_unused(dev, {});
    CHECK_EQ(t.size(), (size_t)0);
}

// One name declared as two types fails the load (bgfx asserts in debug and keeps the larger
// type in release); the first type's handle stays as it was.
CM_TEST(gw2bgfx_uniforms, one_name_as_two_types_fails) {
    FakeUniforms dev(512);
    Table t;
    bool drained = false;
    std::string why;
    CHECK(t.reserve(dev, "m", kVec4, 1, 512, drained, why));
    const FakeUniforms::Handle first = t.find("m");
    CHECK_FALSE(t.reserve(dev, "m", kMat4, 1, 512, drained, why));
    CHECK(has(why, "uniform 'm' is declared as both Vec4 and Mat4"));
    CHECK_EQ(t.find("m"), first);
    CHECK_EQ(dev.creates, 1);
}

// An array length of 0 is made as one element, as setUniform will be given at least one.
CM_TEST(gw2bgfx_uniforms, declared_length_zero_is_made_as_one) {
    FakeUniforms dev(512);
    Table t;
    bool drained = false;
    std::string why;
    CHECK(t.reserve(dev, "z", kVec4, 0, 512, drained, why));
    CHECK_EQ(dev.lastNum, (uint16_t)1);
}

// ---- a uniform with no value (1e30269, R41 L1) ----

// A draw that has a value for `prjfall` sets it; the next draw declares it and has none. It
// must get zeros, not the first draw's value -- and the same when the value came from a live
// override that was then cleared, as the GPU case seeds it.
CM_TEST(gw2bgfx_uniforms, next_draw_without_a_value_gets_zeros_not_the_last_one) {
    const Values none, engine = {{"shRed", {{0.19f, 0.08f, 0.14f, 0.66f}}}};
    const Values seeded = {{"prjfall", {{10.0f, 10.0f, 10.0f, 10.0f}}}};
    const std::vector<std::string> declared = {"prjfall"};

    StickyUniforms state;
    drawWith(state, declared, none, seeded, engine);   // draw 1: the material has it
    CHECK_EQ(state.last["prjfall"][1], 10.0f);
    drawWith(state, declared, none, none, engine);     // draw 2: nothing has it
    CHECK(allZero(state.last["prjfall"]));

    StickyUniforms live;
    drawWith(live, declared, seeded, none, engine);    // a frame with the override
    drawWith(live, declared, none, none, engine);      // cleared
    CHECK(allZero(live.last["prjfall"]));
}

// The zeros cover the declared length (at least one element) up to bgfx's largest uniform,
// 255 Mat4s, whatever type the name settled on.
CM_TEST(gw2bgfx_uniforms, zeros_cover_the_declared_length) {
    const Values none;
    const r::Gw2bgfxUniformValue one = r::gw2bgfx_uniform_value("x", 0, none, none, none);
    CHECK(one.data != nullptr);
    CHECK_EQ(one.num, (uint16_t)1);
    const r::Gw2bgfxUniformValue many = r::gw2bgfx_uniform_value("x", 255, none, none, none);
    CHECK(many.data != nullptr);
    CHECK_EQ(many.num, (uint16_t)255);
    if (many.data) {
        bool zero = true;
        for (size_t i = 0; i < 255 * 16; ++i) zero = zero && many.data[i] == 0.0f;
        CHECK(zero);
    }
}

// The fallback is only the last resort: a live override wins over the material's constant,
// which wins over the engine table, each one vec4.
CM_TEST(gw2bgfx_uniforms, sources_win_in_order_before_the_zeros) {
    const Values ov = {{"k", {{1, 1, 1, 1}}}};
    const Values mc = {{"k", {{2, 2, 2, 2}}}, {"m", {{2, 2, 2, 2}}}};
    const Values eg = {{"k", {{3, 3, 3, 3}}}, {"m", {{3, 3, 3, 3}}}, {"e", {{3, 3, 3, 3}}}};
    const r::Gw2bgfxUniformValue k = r::gw2bgfx_uniform_value("k", 4, ov, mc, eg);
    const r::Gw2bgfxUniformValue m = r::gw2bgfx_uniform_value("m", 4, ov, mc, eg);
    const r::Gw2bgfxUniformValue e = r::gw2bgfx_uniform_value("e", 4, ov, mc, eg);
    CHECK(k.data && m.data && e.data);
    if (k.data && m.data && e.data) {
        CHECK_EQ(k.data[0], 1.0f);
        CHECK_EQ(m.data[0], 2.0f);
        CHECK_EQ(e.data[0], 3.0f);
    }
    CHECK_EQ(k.num, (uint16_t)1);
    CHECK_EQ(m.num, (uint16_t)1);
    CHECK_EQ(e.num, (uint16_t)1);
}

// Which masks count as "nothing is masked" (detail/backlight_hold.h).
CM_TEST(gw2bgfx_uniforms, only_a_tiny_white_image_masks_nothing) {
    using castlemist::render::backlight_mask_slot;
    using castlemist::render::solid_white_mask;
    std::vector<uint8_t> px(4 * 4 * 4, 255);
    CHECK(solid_white_mask(px, 4, 4));
    CHECK(solid_white_mask({255, 255, 255, 255}, 1, 1));
    px[21] = 254;   // one green value
    CHECK(!solid_white_mask(px, 4, 4));
    CHECK(!solid_white_mask(std::vector<uint8_t>(8 * 8 * 4, 255), 8, 8));   // a real texture's size
    CHECK(!solid_white_mask({255, 255, 255}, 1, 1));                        // cut short
    CHECK(!solid_white_mask({}, 0, 0));
    CHECK(backlight_mask_slot(3) && backlight_mask_slot(4));
    CHECK(!backlight_mask_slot(0) && !backlight_mask_slot(2) && !backlight_mask_slot(5));
}
