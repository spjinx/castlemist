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
#include <map>
#include <memory>
#include <set>
#include <thread>
#include <utility>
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
    for (uint64_t k = 0; k < 300; ++k) many.push_back(voice(k, level(100)));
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

CM_TEST(loop_mixer, a_wait_from_the_start_counts_the_clip_in) {
    snd::LoopVoice v = voice(1, level(10000, kRate / 10));   // 0.1 s of every 0.4 s
    v.loop = false;
    v.waitMin = v.waitMax = 0.4f;
    v.waitFromStart = true;
    snd::LoopMix m(kRate);
    m.set({v});
    listen(m, 1);
    std::vector<int16_t> s(kRate * 10 * 2);
    m.render(s.data(), kRate * 10);
    size_t loud = 0;
    for (size_t i = 0; i < s.size(); i += 2) loud += s[i] > 5000 ? 1 : 0;
    CHECK_NEAR(static_cast<double>(loud) / (kRate * 10), 0.25, 0.02);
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

// ---- which file, how loud ----

namespace {

/// Five files told apart by their level: 2000, 4000, ... Each lasts 20 ms and comes back after 20 ms.
snd::LoopVoice five(int order, bool here = true) {
    snd::LoopVoice v;
    v.key = 1;
    v.flat = true;
    v.loop = false;
    v.waitMin = v.waitMax = 0.02f;
    v.order = order;
    for (uint32_t i = 0; i < 5; ++i) v.takes.push_back({here ? level(static_cast<int16_t>(2000 * (i + 1)), kRate / 50) : nullptr, 1, 1, 101 + i});
    return v;
}

std::vector<int16_t> left_of(snd::LoopMix& m, double seconds) {
    std::vector<int16_t> s(static_cast<size_t>(seconds * kRate) * 2);
    m.render(s.data(), s.size() / 2);
    std::vector<int16_t> out;
    for (size_t i = 0; i < s.size(); i += 2) out.push_back(s[i]);
    return out;
}

/// The loudest sample of each stretch of sound, one for each play.
std::vector<int> plays(const std::vector<int16_t>& left) {
    std::vector<int> out;
    bool on = false;
    for (const int16_t v : left) {
        if (v > 0 && !on) out.push_back(0);
        on = v > 0;
        if (on) out.back() = std::max<int>(out.back(), v);
    }
    return out;
}

int file_of(int loud) { return static_cast<int>(std::lround(loud / 2000.0)) - 1; }

int biggest_step(const std::vector<int16_t>& s) {
    int most = 0;
    for (size_t i = 1; i < s.size(); ++i) most = std::max(most, std::abs(s[i] - s[i - 1]));
    return most;
}

/// A tone of whole waves, so that it loops without a seam.
std::shared_ptr<const snd::Pcm> tone(double hz, double height = 10000) {
    auto p = std::make_shared<snd::Pcm>();
    p->channels = 1;
    p->sampleRate = kRate;
    for (unsigned i = 0; i < kRate; ++i) p->samples.push_back(static_cast<int16_t>(std::lround(height * std::sin(6.283185307 * hz * i / kRate))));
    return p;
}

double loudness(const std::vector<int16_t>& s) {
    double sum = 0;
    for (const int16_t v : s) sum += static_cast<double>(v) * v;
    return std::sqrt(sum / static_cast<double>(s.size()));
}
double db(double a, double b) { return 20 * std::log10(a / b); }

} // namespace

CM_TEST(loop_mixer, a_thousand_plays_follow_the_sounds_own_rule) {
    for (int order = 0; order <= 4; ++order) {
        snd::LoopMix m(kRate, 11);
        m.set({five(order)});
        std::vector<int> files;
        for (const int loud : plays(left_of(m, 41))) files.push_back(file_of(loud));
        CHECK(files.size() >= 1000);
        files.resize(1000);
        std::map<int, int> count;
        int twice = 0;
        for (size_t i = 0; i < files.size(); ++i) {
            CHECK(files[i] >= 0 && files[i] < 5);
            ++count[files[i]];
            twice += i && files[i] == files[i - 1] ? 1 : 0;
        }
        std::printf("  rule %d: %d %d %d %d %d, twice in a row %d\n", order, count[0], count[1], count[2], count[3], count[4], twice);
        CHECK_EQ(twice, 0);
        CHECK_EQ(count.size(), size_t(5));   // every file is heard, not the likeliest four
        if (order == 1)
            for (size_t i = 0; i < files.size(); ++i) CHECK_EQ(files[i], static_cast<int>(i % 5));
        if (order == 2 || order == 3)        // a deck: each five plays have each file once
            for (size_t i = 0; i + 5 <= files.size(); i += 5) CHECK_EQ((std::set<int>(files.begin() + static_cast<int>(i), files.begin() + static_cast<int>(i) + 5).size()), size_t(5));
        if (order >= 3) CHECK_EQ(files[0], 0);
        if (order == 4) CHECK_EQ(count[0], 1);
    }
}

CM_TEST(loop_mixer, the_weights_count_without_a_deck) {
    snd::LoopVoice v = five(0);
    v.takes.resize(3);
    v.takes[2].weight = 0.1f;
    snd::LoopMix m(kRate, 5);
    m.set({v});
    std::map<int, int> count;
    for (const int loud : plays(left_of(m, 20))) ++count[file_of(loud)];
    CHECK(count[2] > 10);
    CHECK(count[2] * 4 < count[0]);
}

CM_TEST(loop_mixer, a_voice_that_comes_back_does_not_play_its_last_file_again) {
    for (int order : {0, 2}) {
        snd::LoopMix m(kRate, 3);
        int last = -1, twice = 0, visits = 0;
        for (int i = 0; i < 200; ++i) {
            m.set({five(order)});
            std::vector<int> heard = plays(left_of(m, 0.09));
            const bool cut = !heard.empty() && heard.back() % 2000 != 0;   // by the end, while it came up: which it was is not told
            if (cut) heard.pop_back();
            m.set({});
            left_of(m, 0.1);
            CHECK_EQ(m.voices(), size_t(0));
            if (heard.empty()) {
                last = -1;
                continue;
            }
            ++visits;
            if (last >= 0) twice += file_of(heard.front()) == last ? 1 : 0;
            last = cut ? -1 : file_of(heard.back());
        }
        CHECK(visits > 150);
        CHECK_EQ(twice, 0);
    }
}

CM_TEST(loop_mixer, each_play_has_a_volume_and_a_pitch_of_its_own) {
    snd::LoopVoice v = voice(1, level(10000, kRate / 50));
    v.flat = true;
    v.loop = false;
    v.waitMin = v.waitMax = 0.02f;
    v.volumeMin = 0.5f;
    v.volumeMax = 1;
    v.pitchMin = 0.8f;
    v.pitchMax = 1.25f;
    snd::LoopMix m(kRate, 9);
    m.set({v});
    const std::vector<int16_t> s = left_of(m, 20);
    const std::vector<int> loud = plays(s);
    CHECK(loud.size() > 400);
    const auto [least, most] = std::minmax_element(loud.begin(), loud.end());
    CHECK(*least >= 4990 && *least < 5200);
    CHECK(*most <= 10000 && *most > 9800);
    double sum = 0;
    for (const int l : loud) sum += l;
    CHECK_NEAR(sum / static_cast<double>(loud.size()), 7500, 250);   // an even draw
    std::set<size_t> lengths;
    size_t run = 0;
    for (const int16_t x : s) {
        if (x > 0) ++run;
        else if (run) lengths.insert(std::exchange(run, 0));
    }
    CHECK(lengths.size() > 100);
    CHECK(*lengths.rbegin() < 1.3 * kRate / 50);
}

CM_TEST(loop_mixer, one_loop_of_one_file_keeps_its_volume_at_the_seam) {
    snd::LoopVoice v = voice(1, level(10000, 480));
    v.volumeMin = 0.3f;
    v.volumeMax = 1;
    snd::LoopMix m(kRate, 9);
    m.set({v});
    listen(m, 1);
    const Heard h = listen(m, 1);
    CHECK(h.most - h.least <= 2);
}

// ---- files that are read when they are due ----

CM_TEST(loop_mixer, a_file_is_asked_for_when_it_is_due_and_waited_for) {
    snd::LoopVoice v = five(2, false);
    v.waitMin = v.waitMax = 20;   // a bird now and then
    snd::LoopMix m(kRate, 4);
    std::map<uint32_t, std::shared_ptr<const snd::Pcm>> here;
    std::set<size_t> asked;
    std::vector<int> files;
    std::vector<int16_t> all;
    size_t most = 0;
    for (int tick = 0; tick < 3000; ++tick) {
        for (snd::LoopTake& t : v.takes) t.pcm = here.contains(t.id) ? here[t.id] : nullptr;
        m.set({v});
        const std::vector<int16_t> tenth = left_of(m, 0.1);
        all.insert(all.end(), tenth.begin(), tenth.end());
        const std::vector<uint32_t> needs = m.needs();
        most = std::max(most, needs.size());
        // The reader is slow, and drops what is not asked for.
        std::erase_if(here, [&](const auto& h) { return std::find(needs.begin(), needs.end(), h.first) == needs.end(); });
        if (tick % 7 == 0)
            for (const uint32_t id : needs)
                if (!here.contains(id)) here[id] = level(static_cast<int16_t>(2000 * (id - 100)), kRate / 50);
    }
    for (const int loud : plays(all)) files.push_back(file_of(loud));
    std::printf("  %zu plays, at most %zu files at once:", files.size(), most);
    for (const int f : files) std::printf(" %d", f);
    std::printf("\n");
    CHECK(files.size() >= 13 && files.size() <= 17);   // 300 s at 20 s each
    for (size_t i = 1; i < files.size(); ++i) CHECK(files[i] != files[i - 1]);
    CHECK_EQ((std::set<int>(files.begin(), files.begin() + 5).size()), size_t(5));
    CHECK(most <= 2);   // never all five at once
}

CM_TEST(loop_mixer, a_late_file_leaves_silence_and_not_the_last_one_again) {
    snd::LoopVoice v = five(1, false);
    v.loop = true;
    v.takes[0].pcm = level(2000, kRate / 2);
    snd::LoopMix m(kRate, 4);
    m.set({v});
    left_of(m, 1);
    CHECK((m.needs() == std::vector<uint32_t>{102}));
    CHECK_EQ(plays(left_of(m, 1)).size(), size_t(0));
    v.takes[1].pcm = level(4000, kRate);
    m.set({v});
    const std::vector<int> heard = plays(left_of(m, 0.5));
    CHECK_EQ(heard.size(), size_t(1));
    CHECK_EQ(file_of(heard.at(0)), 1);
}

CM_TEST(loop_mixer, a_file_that_does_not_decode_is_passed_over) {
    snd::LoopVoice v = five(1, false);
    v.takes[1].pcm = level(4000, kRate / 50);
    v.takes[2].pcm = level(6000, kRate / 50);
    snd::LoopMix m(kRate, 4);
    m.set({v});
    CHECK_EQ(plays(left_of(m, 0.2)).size(), size_t(0));   // it waits for its first file
    v.takes.erase(v.takes.begin());                      // which turns out to be no sound
    v.takes.resize(2);
    m.set({v});
    std::set<int> files;
    for (const int loud : plays(left_of(m, 1))) files.insert(file_of(loud));
    CHECK((files == std::set<int>{1, 2}));
}

// ---- soft starts and ends ----

CM_TEST(loop_mixer, a_loop_starts_and_ends_by_its_own_times) {
    snd::LoopVoice v = voice(1, level(10000));
    v.flat = true;
    v.fadeIn = 0.5f;
    v.fadeOut = 2;
    snd::LoopMix m(kRate, 2);
    m.set({v});
    const std::vector<int16_t> in = left_of(m, 1);
    CHECK_NEAR(in[kRate / 4], 5000, 60);                  // half way up after half of 0.5 s
    CHECK(in[kRate / 2 - 200] < 10000 && in[kRate / 2 + 10] >= 9990);
    m.set({});
    const std::vector<int16_t> out = left_of(m, 2.5);
    CHECK_NEAR(out[kRate], 5000, 60);
    const auto gone = std::find_if(out.begin(), out.end(), [](int16_t s) { return s == 0; });
    CHECK_NEAR(static_cast<double>(gone - out.begin()) / kRate, 2, 0.01);
    CHECK_EQ(m.voices(), size_t(0));
    CHECK(biggest_step(in) <= 2 && biggest_step(out) <= 2);
}

CM_TEST(loop_mixer, a_voice_wanted_again_while_it_fades_goes_on_from_there) {
    snd::LoopVoice v = voice(1, level(10000));
    v.flat = true;
    v.fadeIn = v.fadeOut = 1;
    snd::LoopMix m(kRate, 2);
    m.set({v});
    left_of(m, 1.5);
    m.set({});
    std::vector<int16_t> all = left_of(m, 0.5);
    m.set({v});
    const std::vector<int16_t> back = left_of(m, 1);
    all.insert(all.end(), back.begin(), back.end());
    CHECK(biggest_step(all) <= 2);
    CHECK_NEAR(back.front(), 5000, 60);
    CHECK(back.back() >= 9990);
}

CM_TEST(loop_mixer, a_long_fade_is_cut_short_for_one_who_left_at_once) {
    snd::LoopVoice v = voice(1, level(10000));
    v.fadeOut = 10;
    snd::LoopMix m(kRate, 2);
    m.set({v});
    left_of(m, 1);
    m.set({});
    left_of(m, 1);
    CHECK_EQ(m.voices(), size_t(1));
    m.set({}, 0.2f);
    left_of(m, 0.3);
    CHECK_EQ(m.voices(), size_t(0));
}

CM_TEST(loop_mixer, no_more_than_a_few_voices_fade_at_once) {
    snd::LoopMix m(kRate);
    std::vector<snd::LoopVoice> many;
    for (uint64_t k = 0; k < snd::kMaxLoopVoices; ++k) {
        many.push_back(voice(k, level(100)));
        many.back().fadeOut = 10;
    }
    m.set(many);
    listen(m, 0.5);
    m.set({});
    listen(m, 0.5);
    CHECK(m.voices() > 10 && m.voices() < 30);
}

// ---- under water ----

CM_TEST(loop_mixer, under_water_takes_the_treble_and_some_level_and_gives_them_back) {
    struct Case { double hz, down; };
    // 0.6 cuts above 1.8 kHz; 0.562 / 0.708 of the volume is 2 dB less.
    for (const Case c : {Case{300, -2.0}, Case{6000, -23.0}}) {
        snd::LoopVoice v = voice(1, tone(c.hz));
        v.flat = true;
        v.waterGain = 0.562f / 0.708f;
        v.waterDull = 0.6f;
        snd::LoopMix m(kRate, 2);
        m.set({v});
        left_of(m, 0.5);
        const double before = loudness(left_of(m, 0.5));
        m.set_under_water(true, 1.5f);
        std::vector<int16_t> all = left_of(m, 1.5);
        const double below = loudness(left_of(m, 0.5));
        m.set_under_water(false, 1.5f);
        const std::vector<int16_t> up = left_of(m, 1.5);
        const std::vector<int16_t> after = left_of(m, 0.5);
        all.insert(all.end(), up.begin(), up.end());
        all.insert(all.end(), after.begin(), after.end());
        std::printf("  %.0f Hz: %.1f dB under water, %.2f dB back above\n", c.hz, db(below, before), db(loudness(after), before));
        CHECK_NEAR(db(below, before), c.down, c.hz < 1000 ? 0.4 : 2.0);
        CHECK_NEAR(db(loudness(after), before), 0, 0.01);
        // No click: never a bigger step than the tone itself has.
        CHECK(biggest_step(all) <= 10000 * 2 * std::sin(3.14159265 * c.hz / kRate) * 1.02 + 2);
    }
}

CM_TEST(loop_mixer, the_way_under_water_takes_its_time) {
    snd::LoopVoice v = voice(1, level(10000));
    v.flat = true;
    v.waterGain = 0.5f;
    snd::LoopMix m(kRate, 2);
    m.set({v});
    left_of(m, 0.5);
    m.set_under_water(true, 1.5f);
    std::vector<int16_t> s = left_of(m, 0.75);
    CHECK_NEAR(s.back(), 7500, 30);
    m.set_under_water(false, 1.5f);          // back up half way
    s = left_of(m, 0.5);
    CHECK_NEAR(s.front(), 7500, 30);
    left_of(m, 0.3);
    CHECK(left_of(m, 0.1).back() >= 9990);
}

CM_TEST(loop_mixer, one_who_starts_under_water_hears_it_so_at_once) {
    snd::LoopVoice v = voice(1, level(10000));
    v.flat = true;
    v.waterGain = 0.5f;
    snd::LoopMix m(kRate, 2);
    m.set_under_water(true, 1.5f);
    m.set({v});
    CHECK_NEAR(left_of(m, 0.2).back(), 5000, 20);
}

CM_TEST(loop_mixer, a_sound_that_stays_clear_under_water_is_the_same_to_the_sample) {
    snd::LoopVoice v = voice(1, tone(440));
    snd::LoopMix dry(kRate, 2), wet(kRate, 2);
    dry.set({v});
    wet.set({v});
    left_of(dry, 0.1);
    left_of(wet, 0.1);
    wet.set_under_water(true, 1.5f);
    CHECK(left_of(dry, 2) == left_of(wet, 2));
}

CM_TEST(loop_mixer, the_low_filters_number_is_the_games) {
    CHECK_NEAR(snd::dull_cutoff(0.3f), 4183, 5);
    CHECK_NEAR(snd::dull_cutoff(0.5f), 2408, 5);
    CHECK_NEAR(snd::dull_cutoff(0.6f), 1775, 5);
    CHECK(snd::dull_cutoff(0) > 20000);
}

CM_TEST(loop_mixer, stopping_a_player_that_never_started_is_safe) {
    snd::LoopPlayer p;
    p.set({voice(1, level(0))});
    p.stop();
    p.stop();
    CHECK(p.state() == snd::LoopPlayer::State::Stopped);
}

// ---- the filters of a sound, and its kind ----

namespace {
/// How much a filter that falls by the square cuts a tone of @p hz, in dB.
double cut_db(double hz, double corner, bool high) { return -10 * std::log10(1 + std::pow(high ? corner / hz : hz / corner, 4)); }
} // namespace

CM_TEST(loop_mixer, the_two_filters_take_the_treble_and_the_bass) {
    CHECK_NEAR(snd::dull_cutoff(0.5f), 2408, 2);
    CHECK_NEAR(snd::thin_cutoff(0.15f), 565, 2);
    CHECK_NEAR(snd::join_filters(0.5f, 0.5f), 0.75, 1e-6);
    for (const double hz : {300.0, 1000.0, 6000.0})
        for (const auto& [dull, thin] : std::vector<std::pair<float, float>>{{0, 0}, {0.13f, 0}, {0.5f, 0}, {0.8f, 0}, {0, 0.06f}, {0, 0.15f}, {0.5f, 0.15f}}) {
            const auto play = [&](float d, float t) {
                snd::LoopVoice v = voice(1, tone(hz));
                v.dull = d, v.thin = t;
                snd::LoopMix m(kRate, 2);
                m.set({v});
                left_of(m, 0.5);
                return loudness(left_of(m, 0.5));
            };
            const double got = db(play(dull, thin), play(0, 0));
            const double want = (dull > 0 ? cut_db(hz, snd::dull_cutoff(dull), false) : 0) + (thin > 0 ? cut_db(hz, snd::thin_cutoff(thin), true) : 0);
            std::printf("  %.0f Hz, low %.2f, high %.2f: %.1f dB (%.1f)\n", hz, static_cast<double>(dull), static_cast<double>(thin), got, want);
            CHECK_NEAR(got, want, want < -10 ? 2.0 : 0.5);
        }
}

CM_TEST(loop_mixer, its_own_filter_joins_the_one_under_water) {
    const auto play = [&](float dull, float water) {
        snd::LoopVoice v = voice(1, tone(3000));
        v.dull = dull, v.waterDull = water;
        snd::LoopMix m(kRate, 2);
        m.set_under_water(true, 1);
        m.set({v});
        left_of(m, 0.5);
        return loudness(left_of(m, 0.5));
    };
    CHECK_NEAR(db(play(0.5f, 0.5f), play(0.75f, 0)), 0, 0.05);
}

CM_TEST(loop_mixer, turning_round_as_fast_as_can_be_does_not_click) {
    for (const double hz : {300.0, 6000.0}) {
        snd::LoopVoice v = voice(1, tone(hz));
        snd::LoopMix m(kRate, 2);
        std::vector<int16_t> all;
        for (int i = 0; i < 40; ++i) {   // each tenth of a second the other way
            const bool behind = i % 2;
            v.dull = behind ? 0.6f : 0, v.thin = behind ? 0.06f : 0;
            v.gain = behind ? 0.5f : 1, v.pan = behind ? -1.0f : 1.0f, v.around = behind ? 0.8f : 0.1f;
            m.set({v});
            const std::vector<int16_t> part = left_of(m, 0.1);
            all.insert(all.end(), part.begin(), part.end());
        }
        const double own = 10000 * 2 * std::sin(3.14159265 * hz / kRate);
        std::printf("  %.0f Hz: the largest step is %d, the tone's own %.0f\n", hz, biggest_step(all), own);
        CHECK(biggest_step(all) <= own * 1.02 + 2);
    }
}

CM_TEST(loop_mixer, a_sound_all_around_comes_from_both_sides) {
    const auto play = [](float around) {
        snd::LoopVoice v = voice(1, level(10000), 1, 1);
        v.around = around;
        snd::LoopMix m;
        m.set({v});
        return listen(m, 0.3);
    };
    CHECK(play(0).right > 4 * play(0).left);
    CHECK_NEAR(play(1).left, play(1).right, 2);
    CHECK_NEAR(play(1).left, 7071, 60);
    CHECK(play(0.5f).left > play(0).left && play(0.5f).left < play(1).left);
}

CM_TEST(loop_mixer, a_turn_that_finds_its_kind_full_is_left_out) {
    // Five clips of a second, each due again after a tenth: with two places never more than two are heard.
    const auto most = [](uint32_t places) {
        std::vector<snd::LoopVoice> all;
        for (uint64_t k = 0; k < 5; ++k) {
            snd::LoopVoice v = voice(k, level(1000, kRate));
            v.loop = false;
            v.waitMin = v.waitMax = 0.1f;
            v.flat = true;
            v.group = 3;
            v.groupMost = places;
            all.push_back(v);
        }
        snd::LoopMix m;
        m.set(all);
        const std::vector<int16_t> s = left_of(m, 20);
        return (*std::max_element(s.begin(), s.end()) + 500) / 1000;
    };
    CHECK_EQ(most(5), 5);
    CHECK_EQ(most(2), 2);
}

CM_TEST(loop_mixer, one_play_starts_where_it_is_told_and_does_not_come_back) {
    snd::LoopVoice v = voice(1, level(5000, kRate * 2));
    v.flat = v.once = true;
    v.loop = false;
    v.begin = 1.5f;
    snd::LoopMix m;
    std::vector<int16_t> all;
    for (int i = 0; i < 30; ++i) {
        m.set({v});
        const std::vector<int16_t> part = left_of(m, 0.1);
        all.insert(all.end(), part.begin(), part.end());
    }
    size_t last = 0;
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i]) last = i;
    CHECK_NEAR(static_cast<double>(last) / kRate, 0.5, 0.01);
    CHECK(all[4800] > 4900);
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
