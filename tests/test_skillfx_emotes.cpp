/// @file
/// @brief An emote and a finisher on real seconds (castlemist/skillfx/emote_show.h), and the words of their names.

#include "test_framework.h"

#include "castlemist/skillfx/emote_show.h"

#include <cmath>

namespace {
using namespace castlemist::skillfx;

constexpr uint64_t kStart = 4ull << 60, kRound = 8ull << 60, kEnd = 12ull << 60;

ActOrder emote(std::vector<EmoteEffect> effects = {}) {
    ActOrder o;
    o.race = 2, o.sex = 1;
    o.emote.id = 7;
    o.emote.clip = 100;
    o.emote.effects = std::move(effects);
    return o;
}
EmoteEffect effect(uint32_t model, uint32_t delay_ms = 0, bool held = false) {
    EmoteEffect e;
    e.part.kind = 6;
    e.part.model = model;
    e.part.delay_ms = delay_ms;
    e.held = held;
    return e;
}
std::vector<ActClip> dance() { return {{ActClip::Start, 100 | kStart, 1.0}, {ActClip::Round, 100 | kRound, 2.0}, {ActClip::End, 100 | kEnd, 0.5}}; }
bool near(double a, double b) { return std::abs(a - b) < 1e-6; }
TimelineOptions lasts(double seconds) {
    TimelineOptions t;
    t.length = [seconds](const SkillPart&) { return seconds; };
    return t;
}
}  // namespace

CM_TEST(skillfx_emotes, a_move_that_goes_on_has_rounds_and_then_its_end) {
    ActOrder o = emote({effect(5, 0, true)});
    o.rounds = 3;
    const ActShow s = act_show(o, dance(), lasts(1));
    CHECK(s.loops);
    CHECK(near(s.round_begin, 1.0) && near(s.round, 2.0) && near(s.body_ends, 7.5));
    CHECK_EQ(s.round_at(0.5), -1);
    CHECK_EQ(s.round_at(1.0), 0);
    CHECK_EQ(s.round_at(6.9), 2);
    CHECK_EQ(s.round_at(7.1), -1);
    // What is held stays as long as the body goes on.
    const SkillTimeline& line = s.show.casts.front().line;
    CHECK(near(line.items.front().end, 7.5));
    CHECK_EQ(line.plan.runs.size(), size_t(5));
    CHECK(near(line.plan.runs[3].clip, 1.0));   // every round starts at the middle part
}

CM_TEST(skillfx_emotes, the_end_of_an_emote_stops_its_effects) {
    EmoteEffect cup = effect(5, 0, true), puff = effect(6), hours = effect(8);
    cup.fades = puff.fades = true;
    hours.part.last_ms = 36000000;
    const auto item = [](const ActShow& s, uint32_t model) {
        for (const SkillItem& i : s.show.casts.front().line.items)
            if (s.show.casts.front().line.parts[static_cast<size_t>(i.part)].model == model) return i;
        return SkillItem{};
    };
    const ActShow brief = act_show(emote({cup, puff, effect(7, 0, true)}), dance(), lasts(0.5));
    CHECK(item(brief, 5).fades && !item(brief, 6).fades && !item(brief, 6).stopped && !item(brief, 7).fades);
    // Longer than the emote: one that fades goes with it, one with a time of its own plays the round it is in, and one
    // that is as long as its clip plays it to its end.
    ActOrder once = emote({puff, hours, effect(9)});
    once.rounds = 1;
    const ActShow s = act_show(once, dance(), lasts(50));
    CHECK(item(s, 6).fades && item(s, 6).stopped && near(item(s, 6).end, s.body_ends));
    CHECK(!item(s, 8).fades && item(s, 8).stopped && near(item(s, 8).end, s.body_ends));
    CHECK(!item(s, 9).stopped && near(item(s, 9).end, 50));
}

CM_TEST(skillfx_emotes, the_bar_shows_one_round) {
    ActOrder o = emote();
    o.rounds = 3;
    const ActShow s = act_show(o, dance(), lasts(1));
    CHECK(near(s.bar_total(), 3.5));
    CHECK(near(s.to_bar(0.5), 0.5));
    CHECK(near(s.to_bar(5.25), 1.25));   // in the third round
    CHECK(near(s.to_bar(7.25), 3.25));   // in the end part
    for (const double at : {0.0, 0.7, 1.5, 3.2, 3.5}) CHECK(near(s.to_bar(s.from_bar(at)), at));
}

CM_TEST(skillfx_emotes, one_clip_plays_once_or_goes_round_when_the_game_says_so) {
    ActOrder o = emote({effect(5, 500)});
    const std::vector<ActClip> one{{ActClip::Whole, 100, 2.0}};
    ActShow s = act_show(o, one, lasts(3));
    CHECK(!s.loops);
    CHECK(near(s.show.total, 3.5));   // the effect goes on after the body
    CHECK(near(s.bar_total(), 3.5));
    o.goes_round = true, o.rounds = 4;
    s = act_show(o, one, lasts(1));
    CHECK(s.loops);
    CHECK(near(s.body_ends, 8.0));
    CHECK(s.clips.front().kind == ActClip::Round);
}

CM_TEST(skillfx_emotes, only_the_effects_for_this_body) {
    EmoteEffect asura = effect(1), man = effect(2), all = effect(3);
    asura.race = 0, man.sex = 0;
    const ActOrder o = emote({asura, man, all});
    CHECK_EQ(effects_for(o.emote, 2, 1).size(), size_t(1));
    CHECK_EQ(effects_for(o.emote, 0, 0).size(), size_t(3));
    CHECK_EQ(effects_for(o.emote, -1, -1).size(), size_t(1));   // a creature
    CHECK_EQ(act_show(o, dance(), lasts(1)).show.casts.front().line.items.size(), size_t(1));
}

CM_TEST(skillfx_emotes, a_body_without_the_move_still_shows_the_effects) {
    const ActShow s = act_show(emote({effect(5)}), {}, lasts(2));
    CHECK(near(s.show.total, 2.0));
    CHECK(near(s.body_ends, 0.0));
    CHECK(s.show.casts.front().line.plan.runs.empty());
}

CM_TEST(skillfx_emotes, a_finisher_comes_down_on_one_who_lies_there) {
    ActOrder o;
    o.finisher = true;
    FinisherEffect first{effect(5).part, 0, true}, later{effect(6).part, 700, true};
    o.how.effects = {first, later};
    const ActShow s = act_show(o, {{ActClip::Lies, 8, 0.4}, {ActClip::Dies, 9, 1.5}}, lasts(3));
    const SkillTimeline& line = s.show.casts.front().line;
    CHECK(near(line.items[0].begin, kLiesBefore));
    CHECK(near(line.items[1].begin, kLiesBefore + 0.7));
    CHECK(near(s.show.total, kLiesBefore + 3.7));
    // The body breathes until then, dies, and stays where it fell.
    CHECK(near(line.plan.runs.back().end, s.show.total));
    CHECK(near(line.plan.runs.back().rate, 0.0));
    CHECK(!s.loops);
}

CM_TEST(skillfx_emotes, names_from_what_the_game_says) {
    CHECK_EQ(emote_text_words("\xE2\x80\xA6 agrees."), std::string("Agrees"));
    CHECK_EQ(emote_text_words("... waves at you."), std::string("Waves at you"));
    CHECK_EQ(emote_text_words("(new string)"), std::string());
    CHECK_EQ(emote_command("/drink: Unlocked in the store."), std::string("/drink"));
    CHECK_EQ(emote_command("Unlocked"), std::string());
    CHECK_EQ(emote_clip_words("ughhitdown04"), std::string("Hitdown"));
    CHECK_EQ(emote_clip_words("wave"), std::string("Wave"));
    CHECK(act_clip_kind(100 | kEnd) == ActClip::End);
    CHECK(act_clip_kind(100) == ActClip::Whole);
}
