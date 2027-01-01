/// @file
/// @brief The clips' visibility keys as the views read them (castlemist/extract/clip_visibility.h).

#include "test_framework.h"

#include "castlemist/extract/clip_visibility.h"

#include <memory>
#include <string>
#include <vector>

namespace ex = castlemist::extract;

namespace {
constexpr uint64_t kDoor = 11, kFade = 12, kLod = 13;

/// A door (slot 0), its fade (slot 2; slot 1 did not parse) and a far stand-in without a bone.
/// Clip 0 rests with the fade hidden; clip 1 fades in and swaps at 1.5 s; clip 2 says nothing.
ex::PartVisibility door() {
    ex::PartVisibility p;
    p.add(0, kDoor, false);
    p.add(2, kFade, false);
    p.add(3, 0, true);
    p.set_clips({{{kFade, {0.0f}}}, {{kDoor, {0.0f, 1.5f}}, {kFade, {1.5f}}}, {}}, 0);
    return p;
}
std::string shown(ex::PartVisibility& p, int clip, float t) {
    p.update(clip, t);
    std::string s;
    for (size_t i = 0; i < p.size(); ++i) s += p.shown(i) ? '1' : '0';
    return s;
}
} // namespace

CM_TEST(clip_visibility, each_key_toggles_from_visible) {
    CHECK(ex::visible_at({}, 3.0f));
    CHECK(!ex::visible_at({0.0f}, 0.0f));
    CHECK(ex::visible_at({1.0f}, 0.99f));
    CHECK(!ex::visible_at({1.0f}, 1.0f));
    CHECK(ex::visible_at({0.0f, 0.33f, 4.33f}, 1.0f));
    CHECK(!ex::visible_at({0.0f, 0.33f, 4.33f}, 5.0f));
    CHECK(ex::bone_visible_at({{kDoor, {0.0f}}}, 0, 0.0f));       // no bone
    CHECK(ex::bone_visible_at({{kDoor, {0.0f}}}, kFade, 0.0f));   // a bone the clip leaves out
}

CM_TEST(clip_visibility, rest_clip_is_zeropose_then_zeropose04) {
    const auto rest = [](std::vector<std::string> n) {
        return ex::rest_visibility_clip(n.size(), [&](size_t i) { return n[i]; });
    };
    CHECK_EQ(rest({"zeropose04", "Open", "zeropose"}), 2);
    CHECK_EQ(rest({"Open", "zeropose04"}), 1);
    CHECK_EQ(rest({"Open"}), -1);
    CHECK_EQ(rest({}), -1);
}

// The same at a time however it was reached: forwards, back, and after a loop.
CM_TEST(clip_visibility, parts_follow_the_playhead) {
    ex::PartVisibility p = door();
    CHECK_EQ(shown(p, -1, 0.0f), std::string("101"));
    CHECK_EQ(shown(p, 1, 0.0f), std::string("011"));
    CHECK_EQ(shown(p, 1, 1.6f), std::string("101"));
    CHECK_EQ(shown(p, 1, 0.2f), std::string("011"));
    CHECK_EQ(shown(p, 2, 1.0f), std::string("111"));
    CHECK_EQ(shown(p, -1, 0.0f), std::string("101"));
    CHECK(!p.update(-1, 0.0f));   // nothing changed since
    CHECK(p.clip_toggles(1, 3.0f));
    CHECK(!p.clip_toggles(1, 1.0f));   // its key is past the end
    ex::PartVisibility bare;           // no part names the bone; an emitter may
    bare.add(0, 0, false);
    bare.set_clips({{{kDoor, {1.5f}}}}, -1);
    CHECK(!bare.clip_toggles(0, 3.0f));
    CHECK(bare.clip_toggles(0, 3.0f, true) && !bare.clip_toggles(0, 1.0f, true));
    CHECK(!p.clip_toggles(0, 3.0f));   // hidden from the start is no motion
    CHECK(!p.clip_toggles(2, 3.0f) && !p.clip_toggles(-1, 3.0f) && !p.clip_toggles(9, 3.0f));
}

// The haunted door's zeropose hides all of it: at rest that shows the whole model. A clip that
// hides everything is believed, and a stand-in does not count as something to see.
CM_TEST(clip_visibility, a_rest_clip_that_hides_everything_is_ignored) {
    ex::PartVisibility p;
    p.add(0, kDoor, false);
    p.add(1, kFade, false);
    p.add(2, 0, true);
    p.set_clips({{{kDoor, {0.0f}}, {kFade, {0.0f}}}}, 0);
    CHECK_EQ(shown(p, -1, 0.0f), std::string("111"));
    CHECK_EQ(shown(p, 0, 0.0f), std::string("001"));
}

// A pick stays through clips until it is cleared, and goes by the file's mesh number.
CM_TEST(clip_visibility, picks_win_over_the_clip) {
    ex::PartVisibility p = door();
    p.update(1, 0.0f);
    p.pick_slot(2, false);
    p.pick(0, true);
    CHECK_EQ(shown(p, 1, 0.0f), std::string("101"));
    CHECK_EQ(shown(p, 1, 2.0f), std::string("101"));
    CHECK(p.picked(1) && !p.picked(2));
    CHECK_EQ(p.slot(1), 2u);
    p.clear_picks();
    CHECK_EQ(shown(p, 1, 0.0f), std::string("011"));
    p.pick(99, true);   // out of range: nothing
    CHECK(!p.shown(99));
}

CM_TEST(clip_visibility, a_far_copy_stands_beside_ordinary_parts) {
    ex::PartVisibility v;
    v.add(0, 0, true);
    CHECK(!v.far_copy(0));   // alone it is the model
    v.add(1, 0, false);
    CHECK(v.far_copy(0));
    CHECK(!v.far_copy(1));
    CHECK(!v.far_copy(2));
}

// Two clips at once: a part goes when the clips that hide it have more than half, not before.
CM_TEST(clip_visibility, a_blend_switches_a_part_past_the_half) {
    ex::PartVisibility p = door();
    const auto both = [&p](float first, float second) {
        p.update(std::vector<ex::ClipShare>{{1, 0.5f, first}, {2, 0.0f, second}});   // clip 1 hides the door here
        return std::string(p.shown(0) ? "1" : "0") + (p.shown(1) ? "1" : "0");
    };
    CHECK_EQ(both(0.6f, 0.4f), std::string("01"));
    CHECK_EQ(both(0.5f, 0.5f), std::string("11"));
    CHECK(p.bone_visible(99) && p.bone_visible(kDoor));
    CHECK_EQ(both(0.4f, 0.6f), std::string("11"));
    CHECK_EQ(both(3.0f, 1.0f), std::string("01"));   // shares of all, whatever they add up to
    CHECK(!p.bone_visible(kDoor));
    CHECK(!p.update(std::vector<ex::ClipShare>{{1, 0.5f, 3.0f}, {2, 0.0f, 1.0f}}));   // nothing new
    CHECK(p.update(std::vector<ex::ClipShare>{{1, 1.6f, 1.0f}}));                     // one clip: as ever
    CHECK(p.shown(0) && !p.shown(1));
    CHECK_EQ(shown(p, -1, 0.0f), std::string("101"));
}

// A mix brings clips of its own and holds until it ends, whatever clip is selected.
CM_TEST(clip_visibility, a_mix_has_clips_of_its_own) {
    struct Layer { int clip; float time, weight; bool additive; };
    ex::PartVisibility p = door();
    p.begin_mix(std::make_shared<std::vector<ex::ClipVisTracks>>(std::vector<ex::ClipVisTracks>{{{kFade, {0.0f}}}, {{kDoor, {1.0f}}}}));
    CHECK_EQ(shown(p, -1, 0.0f), std::string("101"));   // nothing plays yet: at rest
    p.set_mix(ex::clip_shares(std::vector<Layer>{{0, 0, 0.7f, false}, {1, 2, 0.3f, false}}));
    CHECK_EQ(shown(p, -1, 0.0f), std::string("101"));
    CHECK(!p.update(1, 1.0f));
    p.set_mix(ex::clip_shares(std::vector<Layer>{{0, 0, 0.3f, false}, {1, 2, 0.7f, false}}));
    CHECK_EQ(shown(p, -1, 0.0f), std::string("011"));
    p.set_mix(ex::clip_shares(std::vector<Layer>{{0, 0, 0.3f, false}, {1, 2, 0.7f, true}}));   // an additive clip hides nothing
    CHECK_EQ(shown(p, -1, 0.0f), std::string("101"));
    p.pick(1, true);
    CHECK_EQ(shown(p, -1, 0.0f), std::string("111"));
    p.clear_picks();
    p.begin_mix(nullptr);
    CHECK_EQ(shown(p, 1, 0.0f), std::string("011"));
}
