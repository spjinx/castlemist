/// @file
/// @brief Tests for how a cutscene's music plays along its clock (castlemist/ui/cinematic_music.h). No device is opened.

#include "test_framework.h"

#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/cinematic_music.h"
#include "castlemist/ui/cinematic_player.h"
#include "castlemist/world/dat_read.h"

#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace shell = castlemist::ui::shell;
namespace snd = castlemist::snd;

namespace {

std::shared_ptr<const snd::Pcm> seconds_of(double seconds, int16_t level = 8000) {
    auto p = std::make_shared<snd::Pcm>();
    p->channels = 1;
    p->sampleRate = 48000;
    p->samples.assign(static_cast<size_t>(seconds * 48000), level);
    return p;
}

shell::CinematicScore score(std::vector<castlemist::extract::CinematicMusicCue> cues, std::vector<shell::CinematicScore::Piece> pieces) {
    shell::CinematicScore s;
    s.cues = std::move(cues);
    s.pieces = std::move(pieces);
    return s;
}

shell::CinematicScore::Piece piece(double seconds, bool once = false, bool loops = false) {
    shell::CinematicScore::Piece p;
    p.pcm = seconds_of(seconds);
    p.once = once;
    p.loops = loops;
    return p;
}

} // namespace

CM_TEST(cinematic_music, one_play_starts_on_time_and_ends) {
    shell::CinematicScore::Piece p = piece(4, true);
    p.volume = 0.7f;
    p.fade_out = 3;
    p.first = 1;
    const shell::CinematicScore s = score({{2, 9, 3, 0, false}}, {p});
    CHECK(!s.voice_at(1.9, 1, 1));
    CHECK(!s.voice_at(2.9, 1, 1));   // a second of silence first
    const auto v = s.voice_at(3.5, 0.5f, 1);
    CHECK(v.has_value());
    if (!v) return;
    CHECK(v->once && !v->loop && v->flat);
    CHECK_NEAR(v->gain, 0.35, 1e-5);
    CHECK_NEAR(v->begin, 0.5, 1e-5);
    CHECK_NEAR(v->fadeOut, 3, 1e-6);
    CHECK_EQ(s.voice_at(6.5, 1, 1)->key, v->key);   // the same play
    CHECK(s.voice_at(6.5, 1, 2)->key != v->key);    // after a seek another one
    CHECK(!s.voice_at(7.1, 1, 1));
}

CM_TEST(cinematic_music, what_is_over_lets_the_music_below_come_back) {
    const shell::CinematicScore s = score({{0, 1, 2, 0, false}, {5, 2, 4, 1, false}}, {piece(3, false, true), piece(2, true)});
    const uint64_t below = s.voice_at(4, 1, 1)->key;
    CHECK(s.voice_at(4, 1, 1)->loop);
    CHECK_NEAR(s.voice_at(4, 1, 1)->begin, 1, 1e-5);   // its second round
    CHECK(s.voice_at(6, 1, 1)->key != below);
    CHECK_EQ(s.voice_at(7.5, 1, 1)->key, below);
}

CM_TEST(cinematic_music, a_list_that_goes_on_has_its_silence_between_two_plays) {
    shell::CinematicScore::Piece p = piece(3);
    p.between = 2;
    const shell::CinematicScore s = score({{0, 1, 2, 0, false}}, {p});
    CHECK(s.voice_at(2.9, 1, 1).has_value());
    CHECK(!s.voice_at(4, 1, 1));
    CHECK(s.voice_at(5.5, 1, 1).has_value());
    CHECK(s.voice_at(5.5, 1, 1)->key != s.voice_at(1, 1, 1)->key);
    CHECK_NEAR(s.voice_at(5.5, 1, 1)->begin, 0.5, 1e-5);
}

CM_TEST(cinematic_music, music_that_did_not_read_or_a_stop_is_silence) {
    CHECK(!score({{0, 1, 2, 0, false}}, {{}}).voice_at(1, 1, 1));
    CHECK(!score({{0, 1, 2, 0, false}}, {}).voice_at(1, 1, 1));
    CHECK(!score({{0, 1, 2, 0, false}, {1, 0, 0, 0, false}}, {piece(9), {}}).voice_at(2, 1, 1));
}

CM_TEST(cinematic_music, it_sounds_in_a_mixer_as_long_as_it_should) {
    const shell::CinematicScore s = score({{0, 9, 3, 0, false}}, {piece(1, true)});
    snd::LoopMix m;
    std::vector<int16_t> all;
    for (int i = 0; i < 100; ++i) {   // two seconds, by frames of 20 ms
        std::vector<snd::LoopVoice> voices;
        if (auto v = s.voice_at(i * 0.02, 1, 1)) voices.push_back(std::move(*v));
        m.set(voices);
        std::vector<int16_t> part(960 * 2);
        m.render(part.data(), 960);
        for (size_t k = 0; k < part.size(); k += 2) all.push_back(part[k]);
    }
    CHECK_NEAR(all[24000], 8000, 40);
    size_t last = 0;
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i]) last = i;
    CHECK(last >= 47900 && last <= 48100);
}

CM_TEST(cinematic_music, a_line_takes_the_music_three_decibels_down) {
    const shell::CinematicScore s = score({{0, 9, 3, 0, false}}, {piece(20)});
    snd::LoopMix m;
    float duck = 0;
    std::vector<double> level;   // at the end of each tenth of a second
    for (int i = 0; i < 40; ++i) {
        const float gain = shell::line_duck(duck, i >= 10 && i < 20, 0.1f);
        auto v = s.voice_at(i * 0.1, gain, 1);
        CHECK(v.has_value());
        if (!v) return;
        m.set({std::move(*v)});
        std::vector<int16_t> part(4800 * 2);
        m.render(part.data(), 4800);
        level.push_back(20 * std::log10(part.back() / 8000.0));
    }
    std::printf("  before %.2f dB, in the line %.2f dB, a second after it %.2f dB\n", level[9], level[19], level[35]);
    CHECK_NEAR(level[9], 0, 0.05);
    CHECK_NEAR(level[19], -3, 0.05);
    CHECK_NEAR(level[24], -1.5, 0.3);
    CHECK_NEAR(level[35], 0, 0.05);
}

// ------------------------------------------------------------------- films --

namespace {

/// A scene of 60 s with its audio group, a film from 1.5 s on, and a line from 21 to 25 s.
std::shared_ptr<const castlemist::extract::CinematicView> film_view() {
    namespace ex = castlemist::extract;
    auto v = std::make_shared<ex::CinematicView>();
    v->ok = true;
    v->text.resize(1);
    v->text[0].name = 77;
    ex::CinematicSequenceView s;
    s.length = 60;
    ex::CinematicGroupView film;
    film.kind = ex::CinematicGroupKind::Video;
    film.prop.push_back({0, 5001, 0});
    film.track.resize(1);
    film.track[0].flagKey = {{1.5f, 1.0f}};
    ex::CinematicGroupView text;
    text.kind = ex::CinematicGroupKind::Text;
    text.track.resize(2);
    text.track[0].triggerKey.resize(1);
    text.track[0].triggerKey[0].time = 21;
    text.track[0].triggerKey[0].token1 = 77;
    text.track[1].flagKey = {{21, 1}, {25, 0}};
    s.trackGroup = {film, text};
    v->sequence = {{}, s};
    return v;
}

/// A film with music, both run by hand in steps of 8 ms, with what the music's mixer gives.
struct FilmRun {
    shell::FilmMusic music;
    snd::LoopMix mix;
    std::set<uint64_t> plays;
    double clock = 1000;
    double film = 0;
    float volume = 1;

    explicit FilmRun(shell::CinematicScore::Piece piece) {
        SetEnvironmentVariableW(L"CASTLEMIST_SILENT", L"1");
        music.open(film_view(), {5001}, -1, {});
        music.music().give(std::make_shared<const shell::CinematicScore>(score({{0, 9, 3, 0, false}}, {std::move(piece)})));
        music.music().heard = [this](const std::vector<snd::LoopVoice>& voices, float longest) {
            for (const auto& v : voices) plays.insert(v.key);
            mix.set(voices, longest);
        };
    }
    /// Lets @p seconds go by; the last sample. The film shows 30 pictures a second, each up to @p late too late.
    double run(double seconds, bool playing = true, bool ended = false, double late = 0) {
        std::vector<int16_t> part(384 * 2);
        for (int i = 0; i < static_cast<int>(std::lround(seconds / 0.008)); ++i) {
            const double shown = std::floor((film - late * (i % 40) / 40) * 30) / 30;
            music.step({playing, ended, std::max(0.0, shown), volume}, clock);
            mix.render(part.data(), 384);
            clock += 0.008;
            if (playing) film += 0.008;
        }
        return part[part.size() - 2];
    }
};

/// Music that says where it is: its level is 200 times the second it is at.
shell::CinematicScore::Piece ramp(double seconds) {
    auto p = std::make_shared<snd::Pcm>();
    p->channels = 1;
    p->sampleRate = 48000;
    for (size_t i = 0; i < static_cast<size_t>(seconds * 48000); ++i) p->samples.push_back(static_cast<int16_t>(std::lround(static_cast<double>(i) / 48000 * 200)));
    shell::CinematicScore::Piece piece;
    piece.pcm = p;
    piece.once = true;
    piece.fade_out = 1;
    return piece;
}

const double kUnderFilm = 200 * std::pow(10.0, shell::kFilmMusicDb / 20);   ///< a second of ramp(), as a film has it

} // namespace

CM_TEST(film_music, a_film_knows_its_place_in_the_scene) {
    const auto v = film_view();
    const shell::FilmScene s = shell::film_scene(*v, {4, 5001});
    CHECK_EQ(s.sequence, 1);
    CHECK_NEAR(s.from, 1.5, 1e-6);
    CHECK(!s.speaking(20.9) && s.speaking(21) && s.speaking(24.9) && !s.speaking(25));
    CHECK_EQ(shell::film_scene(*v, {5001}, 0).sequence, -1);
    CHECK_EQ(shell::film_scene(*v, {7}).sequence, -1);
}

CM_TEST(film_music, it_goes_with_the_film_over_pauses_and_jumps) {
    FilmRun f(ramp(60));
    CHECK_NEAR(f.run(2) / kUnderFilm, 3.5, 0.05);   // the film began 1.5 s into the scene
    CHECK_NEAR(f.run(4, true, false, 0.15) / kUnderFilm, 7.5, 0.05);
    CHECK_EQ(f.plays.size(), size_t(1));            // a picture that comes late is no jump
    f.film = 30;
    CHECK_NEAR(f.run(0.25) / kUnderFilm, 31.75, 0.1);   // the old place is gone by then
    CHECK_EQ(f.plays.size(), size_t(2));
    f.film = 3;                                     // back
    CHECK_NEAR(f.run(0.25) / kUnderFilm, 4.75, 0.1);
    f.run(0.2, false);
    CHECK_EQ(f.run(1, false), 0);                   // paused
    CHECK_NEAR(f.run(0.5) / kUnderFilm, 5.25, 0.1);
    f.film = 0;                                     // the film runs again and again
    CHECK_NEAR(f.run(0.5) / kUnderFilm, 2, 0.1);
    f.music.close();
}

CM_TEST(film_music, softer_under_a_line_and_with_the_films_own_volume) {
    FilmRun f(piece(60, true));
    const auto db = [](double level) { return 20 * std::log10(level / 8000); };
    CHECK_NEAR(db(f.run(5)), -3, 0.05);
    f.film = 20;                                    // 21.5 s into the scene: the line is on
    CHECK_NEAR(db(f.run(2)), -6, 0.05);
    CHECK_NEAR(db(f.run(4)), -3, 0.05);
    f.volume = 0.5f;
    CHECK_NEAR(db(f.run(1)), -9, 0.1);
    f.volume = 0;
    CHECK_EQ(f.run(1), 0);
    const size_t plays = f.plays.size();
    f.volume = 1;
    CHECK_NEAR(db(f.run(1)), -3, 0.05);
    CHECK_EQ(f.plays.size(), plays);                // it was only silent
    f.music.close();
}

CM_TEST(film_music, after_the_last_picture_it_fades_by_its_own_time) {
    FilmRun f(piece(60));
    CHECK(f.run(2) > 0);
    CHECK_EQ(f.run(0.2, false, true), 0);          // it has no time of its own
    FilmRun g([] { auto p = piece(60); p.fade_out = 2; return p; }());
    const double full = g.run(2);
    CHECK_NEAR(g.run(1, false, true) / full, 0.5, 0.05);
    CHECK_EQ(g.run(1.2, false, true), 0);
    g.film = 0;                                     // once more, from the start
    CHECK_NEAR(g.run(0.5) / full, 1, 0.01);
}

/// With the real archive: the films' music reads, and is on where it should be. No sound is played.
CM_TEST(film_music, real_films_have_their_music) {
    const char* path = std::getenv("GW2_TEST_DAT");
    const char* tpl = std::getenv("GW2_TEST_TEMPLATE");
    std::string err;
    if (!path || !*path || !tpl || !*tpl) SKIP_NO_DATA("needs GW2_TEST_DAT and GW2_TEST_TEMPLATE");
    CHECK(castlemist::tpl::load_from_file(tpl, err));
    SetEnvironmentVariableW(L"CASTLEMIST_SILENT", L"1");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto view = [&](uint32_t file) {
        return std::make_shared<const castlemist::extract::CinematicView>(
            castlemist::extract::read_cinematic(castlemist::world::read_file_bytes(dat, file).value_or(std::vector<uint8_t>())));
    };
    const auto wait = [](const auto& step, const std::vector<snd::LoopVoice>& got) {
        for (int i = 0; i < 3000 && got.empty(); ++i) {
            step();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    };
    struct Film { uint32_t scene, film; double from, seconds, list; };
    // One that starts with the scene, and one whose film comes 1.49 s later.
    for (const Film& f : {Film{3372314, 3372313, 0, 42.07, 1.0}, Film{1726308, 1726307, 1.49, 32.93, 0.708}}) {
        shell::FilmMusic m;
        std::vector<snd::LoopVoice> got;
        m.music().heard = [&](const std::vector<snd::LoopVoice>& v, float) { if (!v.empty()) got = v; };
        m.open(view(f.scene), {f.film}, 0, path);
        wait([&] { m.step({true, false, 0.25, 1}, 50); }, got);   // before the first line
        CHECK_EQ(got.size(), size_t(1));
        if (got.empty()) continue;
        std::printf("  film %u: music of %.2f s, %.2f s in, gain %.3f\n", f.film, got[0].takes[0].pcm->seconds(), static_cast<double>(got[0].begin), static_cast<double>(got[0].gain));
        CHECK_NEAR(got[0].takes[0].pcm->seconds(), f.seconds, 0.05);
        CHECK_NEAR(got[0].begin, f.from + 0.25, 0.02);
        CHECK_NEAR(got[0].gain, f.list * 0.708, 0.005);
    }
    // A scene whose music is a plain sound of the kind `music`.
    {
        shell::CinematicMusic m;
        std::vector<snd::LoopVoice> got;
        m.heard = [&](const std::vector<snd::LoopVoice>& v, float) { if (!v.empty()) got = v; };
        m.open(view(757077), 0, path);
        wait([&] { m.follow(5, false, 0); }, got);
        CHECK_EQ(got.size(), size_t(1));
        if (!got.empty()) {
            std::printf("  scene 757077: a sound of %.2f s, %.2f s in, gain %.3f\n", got[0].takes[0].pcm->seconds(), static_cast<double>(got[0].begin), static_cast<double>(got[0].gain));
            CHECK_NEAR(got[0].takes[0].pcm->seconds(), 31, 0.05);
            CHECK_NEAR(got[0].begin, 5, 0.01);
            CHECK(got[0].once && got[0].gain > 0.05f);
        }
    }
    CHECK(shell::CinematicPlayer::wait_idle(std::chrono::seconds(20)));
}
