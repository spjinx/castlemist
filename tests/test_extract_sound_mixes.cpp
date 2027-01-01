/// @file
/// @brief Tests for the game's mixes and for the scripts that make others quieter
///        (castlemist/extract/sound_mixes.h).

#include "test_framework.h"

#include "echo_fixture.h"
#include "sound_code_fixture.h"

#include "castlemist/extract/sound_mixes.h"

#include <cmath>

namespace ex = castlemist::extract;

namespace {

using sound_code_fixture::Code;
constexpr uint16_t kEase = 44, kDuck = 45;

/// SetCategoryDistanceDuck(kind, near, far, near dB, far dB): the first argument is pushed last.
void duck(Code& c, const char* kind, float near_m, float far_m, float near_db, float far_db) {
    c.num(far_db).num(near_db).num(far_m).num(near_m).word(kind).call(kDuck);
}

} // namespace

CM_TEST(sound_mixes, the_normal_one_comes_first_and_the_games_before_the_scripts) {
    const ex::SoundMixes m = ex::read_sound_mixes(echo_fixture::settings_script(), echo_fixture::echoTemplate());
    CHECK_EQ(m.mixes.size(), size_t(3));
    CHECK_EQ(m.mixes[0].label, std::string("default"));
    CHECK_EQ(m.mixes[1].label, std::string("underwtr"));
    CHECK_EQ(m.mixes[2].label, std::string("boss"));
    CHECK_EQ(m.mixes[1].title, std::string("Under water"));
    CHECK(m.mixes[1].game && !m.mixes[2].game);
    CHECK_EQ(m.mixes[1].in, 1.5f);
    CHECK_EQ(m.mixes[1].out, 1.25f);
    CHECK_EQ(m.mixes[1].rank, 4);
    CHECK(m.find("combat") == nullptr);
}

CM_TEST(sound_mixes, a_kind_a_mix_does_not_set_stays_as_usual) {
    const ex::SoundMixes m = ex::read_sound_mixes(echo_fixture::settings_script(), echo_fixture::echoTemplate());
    const uint64_t music = echo_fixture::tok("music"), amb = echo_fixture::tok("amb");
    CHECK_EQ(m.mixes[1].kinds.size(), size_t(1));      // its music is stored as 1, but not set
    CHECK_EQ(m.of("underwtr", music).volume, 0.5f);
    CHECK_EQ(m.of("underwtr", amb).volume, 0.35f);
    CHECK_EQ(m.of("underwtr", amb).low, 0.6f);
    CHECK_EQ(m.of("default", amb).low, 0.0f);
    CHECK_EQ(m.of("no such mix", amb).volume, 0.7f);
    CHECK_EQ(m.of("default", echo_fixture::tok("other")).volume, 1.0f);
}

CM_TEST(sound_mixes, a_cut_file_has_none) {
    std::vector<uint8_t> b = echo_fixture::settings_script();
    b.resize(b.size() / 2);
    ex::read_sound_mixes(b, echo_fixture::echoTemplate());   // whatever it finds, it does not throw
    CHECK(ex::read_sound_mixes({}, echo_fixture::echoTemplate()).empty());
}

CM_TEST(sound_mixes, filters_and_kinds_in_plain_words) {
    CHECK_NEAR(ex::dull_hz(0.3f), 4183, 5);
    CHECK_NEAR(ex::dull_hz(0.6f), 1775, 5);
    CHECK_EQ(ex::dull_hz(0), 0.0f);
    CHECK_NEAR(ex::thin_hz(0.085f), 309, 3);
    CHECK_NEAR(ex::thin_hz(0.15f), 565, 3);
    CHECK_EQ(ex::sound_kind_title("ambient"), std::string("Background"));
    CHECK_EQ(ex::sound_kind_title("something"), std::string("something"));
}

CM_TEST(sound_ducks, a_script_says_who_how_much_and_how_fast) {
    Code c, ease;
    duck(c, "music", 15, 25, -3, 0);
    duck(c, "ambient", 15, 25, -4, 0);
    duck(c, "ui", 15, 25, 0, 0);          // changes nothing
    c.end();
    ease.num(1).num(0.25f).word("music").call(kEase).end();
    const ex::SoundDucks d = ex::sound_ducks(sound_code_fixture::script({}, {{"voice", c}, {"start", ease}, {"again", c}}));
    CHECK(d.any);
    CHECK_EQ(d.rows.size(), size_t(2));
    CHECK_EQ(d.rows[0].kind, sound_code_fixture::tok("music"));
    CHECK_EQ(d.rows[0].near_m, 15.0f);
    CHECK_EQ(d.rows[0].far_m, 25.0f);
    CHECK_EQ(d.rows[0].near_db, -3.0f);
    CHECK_EQ(d.rows[0].far_db, 0.0f);
    CHECK_EQ(d.rows[0].in, 0.25f);
    CHECK_EQ(d.rows[0].out, 1.0f);
    CHECK_EQ(d.rows[0].handlers.size(), size_t(2));   // two programs do the same: one row
    CHECK_EQ(d.rows[1].in, 2.0f);                     // no time given: the game's own
    CHECK_EQ(d.rows[1].out, 2.0f);
}

CM_TEST(sound_ducks, the_times_count_also_where_the_program_waits_for_something) {
    Code c, ease;
    duck(c, "music", 15, 25, -3, 0);
    c.end();
    ease.num(0);
    const size_t past = ease.jump_if_not();
    ease.num(1).num(0.25f).word("music").call(kEase);
    ease.to_here(past);
    ease.end();
    const ex::SoundDucks d = ex::sound_ducks(sound_code_fixture::script({}, {{"setduck", c}, {"voice", ease}}));
    CHECK_EQ(d.rows.size(), size_t(1));
    CHECK(d.rows.at(0).in == 0.25f && d.rows.at(0).out == 1.0f);
}

CM_TEST(sound_ducks, the_numbers_may_come_from_the_scripts_properties) {
    Code c;
    c.read("vol", 0).num(0).load(0).num(25).num(15).word("music").call(kDuck).end();
    ex::SoundScriptView v = sound_code_fixture::script({}, {{"duck", c}}, {{"vol", "x"}});
    v.properties[0].tokenValue = 0;
    v.properties[0].floatValue = -9;
    CHECK_EQ(ex::sound_ducks(v).rows.at(0).near_db, -9.0f);
    v.properties[0].floatValue = 0;       // the running game sets it: nothing to show, but it is one that ducks
    const ex::SoundDucks d = ex::sound_ducks(v);
    CHECK(d.any && d.rows.empty());
    CHECK_FALSE(ex::sound_ducks(sound_code_fixture::script({"a"}, {{"step", sound_code_fixture::step_handler()}})).any);
}
