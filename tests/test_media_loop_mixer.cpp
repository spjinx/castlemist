/// @file
/// @brief Tests for LoopMix (castlemist/media/loop_mixer.h), the Map window's mixer: loops
///        without a gap, volume and place, the voice limit, fading in and out. Nothing here
///        opens a sound device or makes a sound.

#include "test_framework.h"

#include "castlemist/media/loop_mixer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

namespace snd = castlemist::snd;

namespace {

constexpr unsigned kRate = 48000;

/// @p frames of one value: a sound whose level can be read off the output.
std::shared_ptr<const snd::Pcm> level(int16_t v, size_t frames = 480, unsigned channels = 1, unsigned rate = kRate) {
    auto p = std::make_shared<snd::Pcm>();
    p->samples.assign(frames * channels, v);
    p->channels = channels;
    p->sampleRate = rate;
    return p;
}

snd::LoopVoice voice(uint64_t key, std::shared_ptr<const snd::Pcm> pcm, float gain = 1, float pan = 0) {
    snd::LoopVoice v;
    v.key = key;
    v.takes = {{std::move(pcm), 1, 1}};
    v.gain = gain;
    v.pan = pan;
    return v;
}

struct Heard { int left = 0, right = 0, least = 0, most = 0; };
/// Renders @p seconds and gives the last frame, and the least and most left sample of the last tenth.
Heard listen(snd::LoopMix& m, double seconds) {
    const size_t frames = static_cast<size_t>(seconds * kRate);
    std::vector<int16_t> s(frames * 2);
    m.render(s.data(), frames);
    Heard h{s[frames * 2 - 2], s[frames * 2 - 1], 32767, -32768};
    for (size_t i = frames - frames / 10; i < frames; ++i) {
        h.least = std::min<int>(h.least, s[i * 2]);
        h.most = std::max<int>(h.most, s[i * 2]);
    }
    return h;
}

} // namespace

CM_TEST(loop_mixer, nothing_wanted_is_silence) {
    snd::LoopMix m(kRate);
    const Heard h = listen(m, 0.1);
    CHECK_EQ(h.least, 0);
    CHECK_EQ(h.most, 0);
    CHECK_EQ(m.voices(), size_t(0));
}

CM_TEST(loop_mixer, a_loop_never_stops_or_dips) {
    snd::LoopMix m(kRate);
    m.set({voice(1, level(10000, 480))});   // 10 ms long
    const Heard h = listen(m, 2);           // 200 times round
    CHECK_NEAR(h.left, 7071, 60);           // the middle: equal power
    CHECK_NEAR(h.right, 7071, 60);
    CHECK(h.most - h.least <= 2);
}

CM_TEST(loop_mixer, a_side_is_louder_in_its_own_ear) {
    snd::LoopMix m(kRate);
    m.set({voice(1, level(10000), 1, 1)});
    const Heard right = listen(m, 1);
    CHECK(right.right > 9500);
    CHECK(right.left > 0);                  // never quite gone from the other one
    CHECK(right.left < right.right / 4);
    m.set({voice(1, level(10000), 1, -1)});
    const Heard left = listen(m, 1);
    CHECK_NEAR(left.left, right.right, 30);
    CHECK_NEAR(left.right, right.left, 30);
}

CM_TEST(loop_mixer, a_flat_voice_keeps_its_two_sides) {
    auto two = std::make_shared<snd::Pcm>();
    two->channels = 2;
    two->sampleRate = kRate;
    for (int i = 0; i < 480; ++i) { two->samples.push_back(8000); two->samples.push_back(2000); }
    snd::LoopVoice v = voice(1, two);
    v.flat = true;
    snd::LoopMix m(kRate);
    m.set({v});
    const Heard h = listen(m, 1);
    CHECK_NEAR(h.left, 8000, 40);
    CHECK_NEAR(h.right, 2000, 20);
}

CM_TEST(loop_mixer, volume_glides_and_a_dropped_voice_fades_out) {
    snd::LoopMix m(kRate);
    m.set({voice(1, level(10000))});
    std::vector<int16_t> s(2);
    m.render(s.data(), 1);
    CHECK(s[0] < 100);                      // it starts from silence
    listen(m, 1);
    m.set({});
    m.render(s.data(), 1);
    CHECK(s[0] > 6500);                     // no click: still nearly as loud
    CHECK_EQ(m.voices(), size_t(1));
    const Heard h = listen(m, 1);
    CHECK_EQ(h.most, 0);
    CHECK_EQ(m.voices(), size_t(0));        // and then forgotten
}

CM_TEST(loop_mixer, the_same_key_moves_without_a_new_start) {
    // A ramp: where it is in the clip can be read off its level.
    auto ramp = std::make_shared<snd::Pcm>();
    ramp->channels = 1;
    ramp->sampleRate = kRate;
    for (int i = 0; i < kRate * 3; ++i) ramp->samples.push_back(static_cast<int16_t>(i * 20000.0 / (kRate * 3)));
    snd::LoopMix m(kRate, 7), same(kRate, 7);
    m.set({voice(1, ramp)});
    same.set({voice(1, ramp)});
    listen(m, 0.5);
    listen(same, 0.5);
    m.set({voice(1, ramp)});
    CHECK_EQ(listen(m, 0.5).left, listen(same, 0.5).left);
    CHECK_EQ(m.voices(), size_t(1));
}

CM_TEST(loop_mixer, voices_are_capped_and_bad_clips_ignored) {
    snd::LoopMix m(kRate);
    std::vector<snd::LoopVoice> many;
    many.push_back(voice(1000, nullptr));
    many.push_back(voice(1001, std::make_shared<snd::Pcm>()));
    for (uint64_t k = 0; k < 100; ++k) many.push_back(voice(k, level(100)));
    many.push_back(voice(5, level(100)));
    m.set(many);
    CHECK_EQ(m.voices(), snd::kMaxLoopVoices);
}

CM_TEST(loop_mixer, many_loud_voices_never_overflow) {
    snd::LoopMix m(kRate);
    std::vector<snd::LoopVoice> many;
    for (uint64_t k = 0; k < snd::kMaxLoopVoices; ++k) many.push_back(voice(k, level(32000)));
    m.set(many);
    const Heard h = listen(m, 1);
    CHECK(h.least > 30000);                 // a wrapped sample would be negative
    CHECK(h.most <= 32767);
}

CM_TEST(loop_mixer, a_repeating_sound_leaves_its_pause) {
    snd::LoopVoice v = voice(1, level(10000, kRate / 10));   // 0.1 s, then 0.4 s of nothing
    v.loop = false;
    v.waitMin = v.waitMax = 0.4f;
    snd::LoopMix m(kRate);
    m.set({v});
    listen(m, 1);
    std::vector<int16_t> s(kRate * 10 * 2);
    m.render(s.data(), kRate * 10);
    size_t loud = 0;
    for (size_t i = 0; i < s.size(); i += 2) loud += s[i] > 5000 ? 1 : 0;
    CHECK_NEAR(static_cast<double>(loud) / (kRate * 10), 0.2, 0.02);
}

CM_TEST(loop_mixer, another_sample_rate_keeps_the_clip_length) {
    snd::LoopVoice v = voice(1, level(10000, 2205, 1, 22050));   // 0.1 s at 22.05 kHz
    v.loop = false;
    v.waitMin = v.waitMax = 0.1f;
    snd::LoopMix m(kRate);
    m.set({v});
    listen(m, 1);
    std::vector<int16_t> s(kRate * 4 * 2);
    m.render(s.data(), kRate * 4);
    size_t loud = 0;
    for (size_t i = 0; i < s.size(); i += 2) loud += s[i] > 5000 ? 1 : 0;
    CHECK_NEAR(static_cast<double>(loud) / (kRate * 4), 0.5, 0.04);
}

CM_TEST(loop_mixer, stopping_a_player_that_never_started_is_safe) {
    snd::LoopPlayer p;
    p.set({voice(1, level(0))});
    p.stop();
    p.stop();
    CHECK(p.state() == snd::LoopPlayer::State::Stopped);
}

// The real output, with silence in it: a machine without a sound device must do as well.
CM_TEST(loop_mixer, the_player_opens_a_device_or_says_there_is_none_and_stops_at_once) {
    snd::LoopPlayer p;
    p.set({voice(1, level(0))});
    p.start();
    for (int i = 0; i < 100 && p.state() == snd::LoopPlayer::State::Opening; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(p.state() == snd::LoopPlayer::State::Playing || p.state() == snd::LoopPlayer::State::NoDevice);
    std::printf("  %s\n", p.state() == snd::LoopPlayer::State::Playing ? "a device" : "no device");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto t0 = std::chrono::steady_clock::now();
    p.stop();
    const auto took = std::chrono::steady_clock::now() - t0;
    std::printf("  stopped in %.0f ms\n", std::chrono::duration<double, std::milli>(took).count());
    CHECK(took < std::chrono::seconds(1));
    CHECK(p.state() == snd::LoopPlayer::State::Stopped);
    p.start();   // and it can start again
    p.stop();
}
