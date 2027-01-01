/// @file
/// @brief The states of a gadget out of a model's clips (castlemist/extract/gadget_states.h).

#include "test_framework.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/gadget_states.h"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/gw2model_types.hpp"

#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ex = castlemist::extract;
using castlemist::model::tokenizeBoneName;

namespace {

constexpr float kSwing = -1;   ///< out and back again

/// A clip with one bone, which goes from 0 to @p travel; 0 is a pose.
castlemist::granny::Anim clip(float seconds, float travel) {
    castlemist::granny::Anim a;
    a.valid = true;
    a.duration = seconds;
    castlemist::granny::Track t;
    t.name = "lid";
    t.pos.fmt = castlemist::granny::F_DaK16uC16u;
    t.pos.dim = 3;
    t.pos.degree = 1;
    t.pos.knots = {0, seconds};
    t.pos.controls = {0, 0, 0, travel, 0, 0};
    if (travel == kSwing) {
        t.pos.knots = {0, seconds / 2, seconds};
        t.pos.controls = {0, 0, 0, 40, 0, 0, 0, 0, 0};
    }
    a.tracks.push_back(t);
    return a;
}

struct Clip {
    const char* name;
    float seconds = 1;
    float travel = 0;
    uint32_t bank = 0;
};
ModelPreview model(const std::vector<Clip>& clips) {
    ModelPreview m;
    for (const Clip& c : clips) {
        m.animClips.push_back(clip(c.seconds, c.travel));
        m.animClipTokens.push_back(tokenizeBoneName(c.name));
        m.animClipBank.push_back(c.bank);
    }
    return m;
}
std::string labels(const std::vector<ex::GadgetState>& states) {
    std::string s;
    for (const auto& g : states) s += (s.empty() ? "" : "|") + g.label();
    return s;
}

} // namespace

CM_TEST(gadget_states, known_names_get_words_and_come_first) {
    const auto s = ex::gadget_states(model({{"zeropose", 0.03f}, {"wobble", 1, kSwing}, {"loot", 0.03f}, {"open", 0.5f, 90}, {"idle", 1, 0, 77}, {"close", 0.03f}}));
    CHECK_EQ(labels(s), std::string("Closed|Open|Looted|wobble"));   // not the rest pose, not another file's clip
    CHECK(s[0].still && !s[0].repeat && s[0].loop == 5 && s[0].name == "close");
    CHECK(!s[1].still && !s[1].repeat);   // it opens once
    CHECK(s[3].words.empty() && s[3].repeat);   // ends as it began
}

CM_TEST(gadget_states, a_name_in_parts_is_one_state) {
    const auto s = ex::gadget_states(model({{"on04", 1, 5}, {"on08", 2}, {"on12", 1}, {"off", 0.03f}, {"bone05"}, {"bone09"}, {"team04"}}));
    CHECK_EQ(labels(s), std::string("Off|On|bone01|team04"));   // "team04" has no loop: it is a name of its own
    CHECK(s[1].start == 0 && s[1].loop == 1 && s[1].end == 2 && s[1].repeat && !s[1].still);
    CHECK_NEAR(s[1].seconds, 3.0f, 1e-5f);
    CHECK(s[1].has(2) && !s[1].has(3) && !s[1].has(-1));
    CHECK(s[2].start == 4 && s[2].loop == 5 && s[2].end == -1);
}

CM_TEST(gadget_states, models_without_a_known_name_have_none) {
    CHECK(ex::gadget_states(model({{"ummwalk"}, {"ummrun"}})).empty());
    CHECK(ex::gadget_states(model({{"on"}})).empty());   // nothing to choose
    CHECK(ex::gadget_states(ModelPreview{}).empty());
}

CM_TEST(gadget_states, the_same_words_twice_give_way_to_the_names) {
    CHECK_EQ(labels(ex::gadget_states(model({{"close"}, {"closed"}, {"open"}}))), std::string("close|closed|Open"));
}

CM_TEST(gadget_states, once_or_round) {
    const auto s = ex::gadget_states(model({{"on", 2, kSwing}, {"off", 2, 30}, {"destroy", 2, kSwing}, {"full", 2}}));
    CHECK(s[1].repeat && s[1].name == "on");
    CHECK(!s[0].repeat);   // ends elsewhere
    CHECK(!s[3].repeat && s[3].name == "destroy");   // an act
    CHECK(s[2].still && !s[2].repeat);   // a pose, held for two seconds
    ModelPreview m = model({{"on"}, {"off"}});
    m.animClipVis = {{{7, {0.5f}}}, {{7, {0.5f, 0.8f}}}};   // hidden for good; hidden for a while
    CHECK(!ex::clip_ends_as_it_began(m, 0) && ex::clip_ends_as_it_began(m, 1));
    m = model({{"on"}, {"off"}});
    m.animClipUvs.resize(2);
    for (int i = 0; i < 2; ++i) {
        ModelUvAnimCPU u;
        u.type = 4;
        u.hasTrack = true;
        u.curve.fmt = castlemist::granny::F_DaK16uC16u;
        u.curve.dim = 1;
        u.curve.degree = 1;
        u.curve.knots = {0, 1};
        u.curve.controls = {0, i ? 0.5f : 2.0f};
        m.animClipUvs[static_cast<size_t>(i)].push_back(u);
    }
    CHECK(ex::clip_ends_as_it_began(m, 0) && !ex::clip_ends_as_it_began(m, 1));   // two whole turns; a half
}

// A light has no meshes: it opens as an animation file, which has only the clips' lengths.
CM_TEST(gadget_states, of_an_animation_file) {
    ex::AnimFileView f;
    for (const auto& [name, frames, bank] : {std::tuple{"zeropose", 2, 0u}, {"white", 2, 0u}, {"whiteflash04", 2, 0u}, {"whiteflash08", 196, 0u}, {"open", 30, 5u}}) {
        ex::AnimClipInfo c;
        c.token = tokenizeBoneName(name);
        c.frames = frames;
        c.duration = static_cast<float>(frames) / 60;
        c.bankFileId = bank;
        f.clips.push_back(c);
    }
    const auto s = ex::gadget_states(f);
    CHECK_EQ(labels(s), std::string("White|White, flashing"));
    CHECK(s[0].still && s[0].loop == 1 && s[1].start == 2 && s[1].loop == 3 && s[1].repeat);
}
