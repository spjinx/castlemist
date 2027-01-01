/// @file
/// @brief The music player's output (castlemist/media/music_player.h), without a sound: the
///        blocks it hands out, and its states on the silent clock.

#include "test_framework.h"

#include "castlemist/media/music_player.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <thread>

namespace {
using namespace castlemist::snd;
using State = MusicPlayer::State;

std::shared_ptr<const Pcm> piece(double seconds, unsigned channels = 2, unsigned rate = 8000) {
    auto p = std::make_shared<Pcm>();
    p->channels = channels;
    p->sampleRate = rate;
    p->samples.assign(static_cast<size_t>(seconds * rate) * channels, 10000);
    return p;
}

bool until(const std::function<bool()>& done, int budget_ms = 10000) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(budget_ms)) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

struct Silent {
    explicit Silent(double speed) { MusicPlayer::set_silent(true, speed); }
    ~Silent() { MusicPlayer::set_silent(false); }
};
} // namespace

CM_TEST(music_player, a_block_has_the_samples_then_silence) {
    MusicFeed feed(piece(100.0 / 8000));
    std::vector<int16_t> out(160, 7);
    CHECK_EQ(feed.render(out.data(), 80), size_t(80));
    CHECK(std::ranges::all_of(out, [](int16_t s) { return s == 10000; }));
    CHECK_EQ(feed.frame(), size_t(80));
    CHECK_EQ(feed.render(out.data(), 80), size_t(20));
    CHECK_EQ(int(out[39]), 10000);
    CHECK(std::all_of(out.begin() + 40, out.end(), [](int16_t s) { return s == 0; }));
    CHECK_EQ(feed.render(out.data(), 80), size_t(0));
}

CM_TEST(music_player, the_volume_glides_so_nothing_clicks) {
    MusicFeed feed(piece(1, 1));
    std::vector<int16_t> out(200);
    feed.set_volume(0);
    feed.render(out.data(), 200);
    CHECK_EQ(int(out.back()), 0);
    int last = 10000;
    for (const int16_t s : out) {
        CHECK(s <= last && last - s <= 51);   // 10000 over 200 samples
        last = s;
    }
    feed.set_volume(0.5f);
    feed.render(out.data(), 200);
    CHECK_EQ(int(out.back()), 5000);
    feed.render(out.data(), 200);
    CHECK_EQ(int(out.front()), 5000);
    feed.set_volume(9);   // never louder than the piece
    feed.render(out.data(), 200);
    CHECK_EQ(int(out.back()), 10000);
}

CM_TEST(music_player, a_piece_can_come_and_go_softly) {
    MusicFeed feed(piece(2, 1));
    feed.fade_in(0.5);
    std::vector<int16_t> out(8000);
    feed.render(out.data(), 8000);
    CHECK_NEAR(out[2000], 5000, 10);   // 8000 frames are one second
    CHECK_EQ(int(out[4100]), 10000);
    feed.fade_out(0.25);
    CHECK_FALSE(feed.faded_out());
    int last = 10000;
    std::vector<int16_t> tail(2000);
    feed.render(tail.data(), 2000);
    for (const int16_t s : tail) {
        CHECK(s <= last && last - s <= 6);
        last = s;
    }
    CHECK_EQ(last, 0);
    CHECK(feed.faded_out());
}

CM_TEST(music_player, it_ends_once_it_faded_out) {
    const Silent s(20);
    MusicPlayer p;
    p.play(piece(600), 0, 1);
    CHECK(until([&] { return p.position() > 2; }));
    p.fade_out(4);
    CHECK(p.state() == State::Playing);
    CHECK(until([&] { return p.state() == State::Ended; }));
    CHECK(p.position() < 60);
    p.play(piece(600));
    p.pause();
    p.fade_out(4);   // nobody hears it: gone at once
    CHECK(p.state() == State::Empty);
}

CM_TEST(music_player, seeking_the_feed_stays_inside) {
    MusicFeed feed(piece(1));
    feed.seek(4000);
    CHECK_EQ(feed.frame(), size_t(4000));
    feed.seek(99999);
    CHECK_EQ(feed.frame(), size_t(8000));
    MusicFeed none(nullptr);
    CHECK_EQ(none.frames(), size_t(0));
}

CM_TEST(music_player, it_plays_to_its_end_and_again) {
    const Silent s(20);
    MusicPlayer p;
    CHECK(p.state() == State::Empty);
    CHECK(p.play(piece(4)));
    CHECK_NEAR(p.duration(), 4.0, 1e-9);
    CHECK(until([&] { return p.position() > 1; }));
    CHECK(p.state() == State::Playing);
    CHECK(until([&] { return p.state() == State::Ended; }));
    CHECK_NEAR(p.position(), 4.0, 0.05);
    p.resume();   // from the start
    CHECK(p.state() == State::Playing);
    CHECK(p.position() < 3);
    p.stop();
    CHECK(p.state() == State::Empty);
    CHECK_EQ(p.duration(), 0.0);
}

CM_TEST(music_player, a_pause_holds_the_place) {
    const Silent s(20);
    MusicPlayer p;
    p.play(piece(60));
    CHECK(until([&] { return p.position() > 1; }));
    p.pause();
    CHECK(p.state() == State::Paused);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const double held = p.position();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK_EQ(p.position(), held);
    p.resume();
    CHECK(until([&] { return p.position() > held + 1; }));
}

CM_TEST(music_player, seeking_keeps_playing_or_paused) {
    const Silent s(1);
    MusicPlayer p;
    p.play(piece(100));
    p.seek(50);
    CHECK(p.state() == State::Playing);
    CHECK(until([&] { return p.position() > 50.02; }));
    CHECK(p.position() < 60);
    for (int i = 0; i < 300; ++i) {   // the place is the new one at once, never the old one again
        const double to = i % 2 ? 80 : 10;
        p.seek(to);
        for (int k = 0; k < 20; ++k) CHECK_NEAR(p.position(), to, 0.5);
    }
    p.pause();
    p.seek(20);
    CHECK(p.state() == State::Paused);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK_NEAR(p.position(), 20.0, 1e-3);
    p.seek(1e9);
    p.resume();
    CHECK(until([&] { return p.state() == State::Ended; }));
    p.seek(10);
    CHECK(p.state() == State::Playing);
    CHECK_NEAR(p.position(), 10.0, 1.0);
}

// The real output, with a piece that is all zeros: nothing is heard.
CM_TEST(music_player, the_sound_device_plays_pauses_and_ends) {
    auto silence = std::make_shared<Pcm>();
    silence->channels = 2, silence->sampleRate = 44100;
    silence->samples.assign(44100 * 2 * 3, 0);   // 3 seconds
    MusicPlayer p;
    p.set_volume(0);
    CHECK(p.play(silence));
    CHECK(until([&] { return p.position() > 0.2 || p.state() == State::NoDevice; }));
    if (p.state() == State::NoDevice) SKIP("no sound device");
    p.pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const double held = p.position();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK_EQ(p.position(), held);
    p.resume();
    CHECK(until([&] { return p.position() > held + 0.1; }));
    p.seek(2.5);
    const auto start = std::chrono::steady_clock::now();
    CHECK(until([&] { return p.state() == State::Ended; }));
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(took > 0.3 && took < 2);
    p.play(silence, 1);
    p.stop();   // at once, with blocks on their way
    CHECK(p.state() == State::Empty);
}

CM_TEST(music_player, what_cannot_play_does_not_start) {
    const Silent s(1);
    MusicPlayer p;
    CHECK_FALSE(p.play(nullptr));
    CHECK_FALSE(p.play(std::make_shared<Pcm>()));
    auto bad = std::make_shared<Pcm>(*piece(1));
    bad->sampleRate = 0;
    CHECK_FALSE(p.play(bad));
    CHECK(p.state() == State::Empty);
}

CM_TEST(music_player, the_viewers_players_tell_that_they_start) {
    int heard = 0;
    on_clip_start([&] { ++heard; });
    clip_starts();
    CHECK_EQ(heard, 1);
    CHECK_FALSE(play_decoded(Pcm{}));   // nothing in it: it does not start
    CHECK_EQ(heard, 1);
    on_clip_start({});
    clip_starts();
    CHECK_EQ(heard, 1);
}
