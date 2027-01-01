/// @file
/// @brief Tests for the echo part of the audio settings (castlemist/extract/echo_settings.h): the
///        echoes, the grounds, how much of a sound goes in, and the plain words for it.

#include "test_framework.h"

#include "echo_fixture.h"

#include <cmath>

namespace ex = castlemist::extract;
using namespace echo_fixture;
using castlemist::audio::ReverbNumbers;

CM_TEST(echo_settings, reads_the_echoes_and_the_grounds) {
    const ex::EchoSettings e = settings();
    CHECK(e.ok);
    CHECK_EQ(e.rooms.size(), size_t(2));
    CHECK_EQ(e.materials.size(), size_t(2));
    CHECK_EQ(e.busses.size(), size_t(2));
    CHECK_EQ(e.categories.size(), size_t(2));
    const ex::EchoRoom* cave = e.room(tok("cavea"));
    CHECK(cave != nullptr);
    if (!cave || e.busses.size() != 2) return;
    CHECK_EQ(cave->title, std::string("Cave"));
    const ReverbNumbers& n = cave->numbers;
    CHECK_NEAR(n.roomHF, -500, 1e-3);
    CHECK_NEAR(n.decayTime, 2.5, 1e-6);
    CHECK_NEAR(n.reflectionsDelay, 0.1, 1e-6);
    CHECK_NEAR(n.referenceHF, 4000, 1e-3);
    CHECK_NEAR(n.echoWetMix, 0.3, 1e-6);
    const ex::EchoMaterial* stone = e.material(tok("stn"));
    CHECK(stone != nullptr);
    if (stone) {
        CHECK_EQ(stone->title, std::string("Stone"));
        CHECK_NEAR(stone->high, 0.05, 1e-6);
    }
    CHECK_EQ(e.busses[0].output, std::string("master"));
    CHECK_NEAR(e.busses[0].threshold, -15.5, 1e-6);
    CHECK(e.room(tok("nowhere")) == nullptr);
    CHECK(e.room(0) == nullptr);
}

CM_TEST(echo_settings, how_much_goes_into_the_echo) {
    const ex::EchoSettings e = settings();
    // The category's curve and its level in the normal snapshot, not in another one.
    const float level = std::pow(10.0f, -0.3f);
    CHECK_NEAR(e.send(tok("amb"), {}, 0), 0.5f * level, 1e-4);
    CHECK_NEAR(e.send(tok("amb"), {}, 20), 0.75f * level, 1e-4);
    CHECK_NEAR(e.send(tok("amb"), {}, 500), level, 1e-4);
    CHECK_NEAR(e.send(tok("music"), {}, 5), 0, 1e-6);
    CHECK_NEAR(e.send(tok("nothing"), {}, 5), 0, 1e-6);
    // The sound's own curve goes first.
    ex::EchoCurve own;
    own.value = 0.25f;
    CHECK_NEAR(e.send(tok("amb"), own, 500), 0.25f * level, 1e-4);
    CHECK_NEAR(e.send(tok("music"), own, 500), 0, 1e-6);   // a dry kind stays dry
}

CM_TEST(echo_settings, a_script_names_its_echo) {
    const ex::SoundScriptView v = ex::read_sound_script(settings_script("citya"), echoTemplate());
    CHECK(v.ok);
    CHECK_EQ(v.reverbOverride, tok("citya"));
    CHECK(v.echo != nullptr);
    if (v.echo) CHECK_EQ(v.echo->rooms.size(), size_t(2));
    const ex::SoundScriptView plain = ex::read_sound_script(sample_script(), scriptTemplate());
    CHECK_EQ(plain.reverbOverride, uint64_t(0));
    CHECK(plain.echo == nullptr);
    CHECK_FALSE(ex::read_echo_settings(sample_script(true), scriptTemplate()).ok);   // settings without echoes
    CHECK_FALSE(ex::read_echo_settings({}, scriptTemplate()).ok);
}

CM_TEST(echo_settings, a_cut_file_does_not_throw) {
    const std::vector<uint8_t> whole = settings_script("cavea");
    for (size_t n = 0; n < whole.size(); n += 7) {
        const std::vector<uint8_t> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        const ex::EchoSettings e = ex::read_echo_settings(cut, echoTemplate());
        CHECK(e.rooms.size() <= 2);
    }
}

CM_TEST(echo_settings, plain_words) {
    const ex::EchoSettings e = settings();
    CHECK_EQ(ex::echo_words(e.rooms[0].numbers), std::string("rings for 2.5 s, loud, soft, first echo after 0.1 s"));
    CHECK_EQ(ex::echo_words(e.rooms[1].numbers), std::string("rings for 1.0 s, not too loud, clear, first echo after 0.03 s"));
    CHECK_EQ(ex::echo_room_title("foresta"), std::string("Forest"));
    CHECK_EQ(ex::echo_room_title("newone"), std::string("newone"));
}

CM_TEST(echo_settings, limits_are_the_games) {
    ReverbNumbers n;
    n.reverbDelay = 1.0233f;   // one of the game's own numbers is over its limit
    n.room = 300;
    n.decayTime = 0;
    n = castlemist::audio::clamp_reverb(n);
    CHECK_NEAR(n.reverbDelay, 0.1, 1e-6);
    CHECK_NEAR(n.room, 0, 1e-6);
    CHECK_NEAR(n.decayTime, 0.1, 1e-6);
    CHECK_NEAR(castlemist::audio::mb_gain(-2000), 0.1, 1e-6);
    CHECK_NEAR(castlemist::audio::gain_mb(0.1f), -2000, 1e-2);
    CHECK_NEAR(castlemist::audio::mb_gain(-10000), 0, 1e-9);
    CHECK_NEAR(castlemist::audio::gain_mb(0), -10000, 1e-3);
}
