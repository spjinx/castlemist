/// @file
/// @brief Tests for the echo (castlemist/media/reverb.h): it is as loud, as long and as late as its
///        numbers say, stays finite, and off leaves every sample as it was, in a clip and in the
///        Map window's mixer. All by the samples: nothing here opens a sound device.

#include "test_framework.h"

#include "castlemist/media/loop_mixer.h"
#include "castlemist/media/reverb.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <random>
#include <vector>

namespace snd = castlemist::snd;
using castlemist::audio::ReverbNumbers;

namespace {

constexpr unsigned kRate = 48000;

/// Only the late echo, at full level, equal for low and high.
ReverbNumbers late_only(float decay) {
    ReverbNumbers n;
    n.room = n.roomHF = n.roomLF = 0;
    n.decayTime = decay;
    n.decayHFRatio = 1;
    n.reflections = -10000;
    n.reflectionsDelay = n.reverbDelay = 0;
    n.reverb = 0;
    return n;
}

std::vector<float> noise(size_t frames, float level = 0.25f) {
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> d(-level, level);
    std::vector<float> v(frames);
    for (float& x : v) x = d(rng);
    return v;
}

/// The echo alone of @p in, stereo.
std::vector<float> echo(const ReverbNumbers& n, const std::vector<float>& in, unsigned rate = kRate) {
    snd::Reverb r(rate);
    r.set(n);
    std::vector<float> out(in.size() * 2, 0.0f);
    r.process(in.data(), out.data(), in.size());
    return out;
}

double rms(const std::vector<float>& v, size_t from, size_t to) {
    double s = 0;
    for (size_t i = from; i < to; ++i) s += static_cast<double>(v[i]) * v[i];
    return std::sqrt(s / static_cast<double>(std::max<size_t>(1, to - from)));
}
double db(double a) { return 20.0 * std::log10(std::max(a, 1e-12)); }

/// Seconds until the echo of a burst of noise is 60 dB down, from its slope between two times.
double decay_of(const ReverbNumbers& n, double from, double to) {
    std::vector<float> in = noise(kRate / 5);
    const size_t burst = in.size();
    in.resize(burst + static_cast<size_t>((to + 0.2) * kRate), 0.0f);
    const std::vector<float> out = echo(n, in);
    auto level = [&](double s) {
        const size_t at = (burst + static_cast<size_t>(s * kRate)) * 2;
        return db(rms(out, at, at + kRate / 5));   // a tenth of a second, two sides
    };
    return 60.0 * (to - from) / (level(from) - level(to));
}

snd::Pcm clip(size_t frames, unsigned channels = 1, unsigned rate = kRate) {
    snd::Pcm p;
    p.channels = channels;
    p.sampleRate = rate;
    for (float x : noise(frames * channels)) p.samples.push_back(static_cast<int16_t>(x * 32767));
    return p;
}

} // namespace

CM_TEST(media_reverb, a_steady_sound_comes_out_at_its_level) {
    const std::vector<float> in = noise(kRate * 6);
    const double dry = db(rms(in, 0, in.size()));
    for (float decay : {0.25f, 1.0f, 4.0f}) {
        const std::vector<float> out = echo(late_only(decay), in);
        const double wet = db(rms(out, out.size() / 2, out.size()));
        CHECK_NEAR(wet - dry, 0.0, 1.5);
    }
    ReverbNumbers quiet = late_only(1);
    quiet.room = -1000;      // 10 dB
    quiet.reverb = -600;     // 6 more
    const std::vector<float> out = echo(quiet, in);
    CHECK_NEAR(db(rms(out, out.size() / 2, out.size())) - dry, -16.0, 1.5);
}

CM_TEST(media_reverb, it_rings_as_long_as_the_number_says) {
    CHECK_NEAR(decay_of(late_only(1.0f), 0.1, 0.6), 1.0, 0.12);
    CHECK_NEAR(decay_of(late_only(2.5f), 0.2, 1.5), 2.5, 0.3);
    CHECK_NEAR(decay_of(late_only(6.0f), 0.2, 3.0), 6.0, 0.7);
}

CM_TEST(media_reverb, the_high_part_dies_faster) {
    // The difference of two samples in a row keeps the high part, their sum the low one.
    ReverbNumbers n = late_only(3.0f);
    n.decayHFRatio = 0.3f;
    std::vector<float> in = noise(kRate / 5);
    in.resize(kRate * 2, 0.0f);
    const std::vector<float> out = echo(n, in);
    auto share = [&](double s) {
        const size_t at = static_cast<size_t>(s * kRate);
        double hi = 0, lo = 0;
        for (size_t i = at; i < at + kRate / 5; ++i) {
            const double a = out[i * 2], b = out[i * 2 + 2];
            hi += (a - b) * (a - b);
            lo += (a + b) * (a + b);
        }
        return 10.0 * std::log10(hi / lo);
    };
    CHECK(share(0.25) - share(1.25) > 8.0);
}

CM_TEST(media_reverb, the_first_echo_waits) {
    ReverbNumbers n = late_only(0.5f);
    n.reflections = 0;
    n.reverb = -10000;
    n.reflectionsDelay = 0.1f;
    std::vector<float> in(kRate / 2, 0.0f);
    in[0] = 1.0f;
    const std::vector<float> out = echo(n, in);
    size_t first = 0;
    while (first < in.size() && std::fabs(out[first * 2]) < 0.05f) ++first;
    CHECK_NEAR(static_cast<double>(first) / kRate, 0.1, 0.001);
    // And their strength together is the level: 0 dB for the one sample of 1.
    double sum = 0;
    for (float x : out) sum += static_cast<double>(x) * x;
    CHECK_NEAR(sum / 2, 1.0, 0.05);
}

CM_TEST(media_reverb, the_room_takes_low_and_high_away) {
    ReverbNumbers n = late_only(1.0f);
    const std::vector<float> in = noise(kRate * 3);
    const double full = rms(echo(n, in), kRate * 2, kRate * 6);
    n.roomHF = -1000;
    n.referenceHF = 2000;
    const double dull = rms(echo(n, in), kRate * 2, kRate * 6);
    CHECK(db(dull) < db(full) - 5);
    // A low tone: only roomLF touches it.
    std::vector<float> low(kRate * 3);
    for (size_t i = 0; i < low.size(); ++i) low[i] = 0.25f * std::sin(static_cast<float>(i) * 6.2831853f * 40 / kRate);
    n = late_only(1.0f);
    const double with = rms(echo(n, low), kRate * 2, kRate * 6);
    n.roomLF = -1000;
    CHECK_NEAR(db(rms(echo(n, low), kRate * 2, kRate * 6)) - db(with), -9.5, 1.5);
}

CM_TEST(media_reverb, wild_numbers_stay_finite) {
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    std::vector<float> in = noise(kRate * 2);
    in[100] = nan;
    in[200] = inf;
    for (float v : {nan, inf, -inf, 1e30f, -1e30f, 0.0f}) {
        ReverbNumbers n;
        for (float* f : {&n.room, &n.roomHF, &n.roomLF, &n.decayTime, &n.decayHFRatio, &n.reflections, &n.reflectionsDelay, &n.reverb,
                         &n.reverbDelay, &n.referenceHF, &n.referenceLF, &n.diffusion, &n.density})
            *f = v;
        for (unsigned rate : {8000u, 48000u, 192000u}) {
            const std::vector<float> out = echo(n, in, rate);
            CHECK(std::all_of(out.begin(), out.end(), [](float x) { return std::isfinite(x) && std::fabs(x) < 50.0f; }));
        }
    }
}

CM_TEST(media_reverb, a_new_room_does_not_click) {
    std::vector<float> tone(kRate);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.25f * std::sin(static_cast<float>(i) * 6.2831853f * 200 / kRate);
    ReverbNumbers a = late_only(0.5f), b = late_only(5.0f);
    a.reflections = b.reflections = 0;
    b.reflectionsDelay = 0.2f;
    b.room = -600;
    snd::Reverb r(kRate);
    r.set(a);
    std::vector<float> out(tone.size() * 2, 0.0f);
    r.process(tone.data(), out.data(), tone.size());
    auto jump = [](const std::vector<float>& v) {
        float most = 0;
        for (size_t i = v.size() / 4 * 2; i + 2 < v.size(); ++i) most = std::max(most, std::fabs(v[i + 2] - v[i]));
        return most;
    };
    const float before = jump(out);
    r.set(b);
    std::fill(out.begin(), out.end(), 0.0f);
    r.process(tone.data(), out.data(), tone.size());
    float most = 0;
    for (size_t i = 0; i + 2 < out.size(); ++i) most = std::max(most, std::fabs(out[i + 2] - out[i]));
    CHECK(most < before * 2.5f);
}

CM_TEST(media_reverb, a_clip_without_a_send_is_not_touched) {
    const snd::Pcm was = clip(5000, 2, 22050);
    for (float send : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN()}) {
        snd::Pcm p = was;
        CHECK_FALSE(snd::apply_reverb(p, late_only(2), send));
        CHECK(p.samples == was.samples);
        CHECK_EQ(p.channels, 2u);
    }
    snd::Pcm none;
    CHECK_FALSE(snd::apply_reverb(none, late_only(2), 1));
}

CM_TEST(media_reverb, a_clip_gets_two_sides_and_a_tail) {
    const snd::Pcm was = clip(kRate / 2);
    snd::Pcm p = was;
    CHECK(snd::apply_reverb(p, late_only(1.5f), 0.5f));
    CHECK_EQ(p.channels, 2u);
    CHECK_EQ(p.sampleRate, kRate);
    CHECK_NEAR(p.seconds(), 0.5 + 1.5, 0.01);
    CHECK_EQ(p.samples[0], was.samples[0]);          // the sound itself is there from the start
    CHECK_EQ(p.samples[p.samples.size() - 1], int16_t(0));
    size_t rings = 0;
    for (size_t i = kRate; i < kRate + 4800; ++i) rings += std::abs(p.samples[i]) > 50;
    CHECK(rings > 1000);                             // and it rings on after it
    // Held to a ceiling: whole frames, no more than asked.
    snd::Pcm cut = was;
    CHECK(snd::apply_reverb(cut, late_only(20), 1, 60001));
    CHECK_EQ(cut.samples.size(), size_t(60000));
    CHECK(snd::reverb_tail(late_only(20)) <= snd::kMaxReverbTail);
}

// ---- in the mixer ----

namespace {

snd::LoopVoice voice(uint64_t key, float send) {
    snd::LoopVoice v;
    v.key = key;
    auto p = std::make_shared<snd::Pcm>(clip(kRate / 3));
    v.takes = {{p, 1, 1}};
    v.gain = 0.7f;
    v.pan = 0.4f;
    v.send = send;
    return v;
}

std::vector<int16_t> render(snd::LoopMix& m, double seconds) {
    std::vector<int16_t> out(static_cast<size_t>(seconds * kRate) * 2);
    m.render(out.data(), out.size() / 2);
    return out;
}

} // namespace

CM_TEST(media_reverb, the_mixer_without_echo_plays_every_sample_as_before) {
    // `send` alone changes nothing, and after off nothing is left of an echo that was on.
    snd::LoopMix plain(kRate, 3), sends(kRate, 3), was_on(kRate, 3);
    plain.set({voice(1, 0)});
    sends.set({voice(1, 1)});
    was_on.set({voice(1, 1)});
    was_on.set_reverb(late_only(4));
    const auto a = render(plain, 1), b = render(sends, 1), c = render(was_on, 1);
    CHECK(a == b);
    CHECK_FALSE(a == c);
    was_on.set_reverb(std::nullopt);
    render(plain, 1.5);
    render(was_on, 1.5);
    CHECK(render(plain, 1) == render(was_on, 1));
}

CM_TEST(media_reverb, the_mixers_echo_rings_on_when_a_voice_leaves) {
    snd::LoopMix m(kRate, 3);
    m.set_reverb(late_only(3));
    m.set({voice(1, 0.5f)});
    render(m, 1);
    m.set({});
    render(m, 0.5);
    const auto tail = render(m, 0.2);
    CHECK_EQ(m.voices(), size_t(0));
    int most = 0;
    for (int16_t s : tail) most = std::max(most, std::abs(static_cast<int>(s)));
    CHECK(most > 100);
    // Asked again with the same echo: nothing starts over.
    m.set_reverb(late_only(3));
    most = 0;
    for (int16_t s : render(m, 0.1)) most = std::max(most, std::abs(static_cast<int>(s)));
    CHECK(most > 50);
}
