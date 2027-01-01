/// @file
/// @brief Reverb and apply_reverb (castlemist/media/reverb.h).
///
/// The parts, in order: the room level with its low and high part; one long delay line that the
/// first reflections (six per ear) and the late echo read; two all-pass filters that smear the late
/// part; and eight delay lines that feed each other through a Householder matrix (a feedback delay
/// network, Jot and Chaigne 1991). Each line loses what the decay time asks over its own length,
/// and more of the high part. The late part is scaled so that a steady sound comes out as loud as
/// its level says, however long it rings.

#include "castlemist/media/reverb.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace castlemist::snd {

namespace {

using castlemist::audio::ReverbNumbers;

constexpr size_t kLines = 8;
constexpr std::array<double, kLines> kLineMs = {17.9, 21.3, 25.7, 30.1, 34.9, 40.3, 47.1, 53.3};
constexpr std::array<double, 2> kSmearMs = {4.7, 11.3};
constexpr size_t kTaps = 6;
constexpr double kTapMs[2][kTaps] = {{0.0, 7.1, 13.3, 19.7, 28.9, 37.1}, {0.9, 5.3, 11.9, 17.3, 25.1, 34.3}};
constexpr float kTapGain[kTaps] = {1.0f, -0.8f, 0.65f, -0.5f, 0.4f, -0.3f};
constexpr float kIn[kLines] = {1, -1, 1, 1, -1, 1, -1, -1};
constexpr float kLeft[kLines] = {1, 1, -1, 1, -1, -1, 1, -1}, kRight[kLines] = {1, -1, 1, 1, 1, -1, -1, -1};
constexpr size_t kStep = 64;              ///< frames between two looks at the gliding numbers
constexpr double kGlide = 0.08;           ///< the time constant of a change, seconds
constexpr double kFade = 0.2;             ///< a changed delay: from the old place to the new one, seconds
constexpr double kPi = 3.14159265358979323846;
/// Keeps the lines out of the denormal numbers, which are slow; far below one step of 16 bits.
constexpr float kFloor = 1e-9f;

size_t prime_from(double n) {
    size_t p = std::max<size_t>(3, static_cast<size_t>(std::lround(n))) | 1;
    for (;; p += 2) {
        bool prime = true;
        for (size_t d = 3; d * d <= p && prime; d += 2) prime = p % d != 0;
        if (prime) return p;
    }
}

/// The one-pole low pass (1 - p) / (1 - p z^-1) that is @p gain at @p hz: its p.
float pole_for(double gain, double hz, double rate) {
    gain = std::clamp(gain, 0.001, 1.0);
    if (gain >= 0.9999) return 0.0f;
    const double c = std::cos(2.0 * kPi * std::min(hz, 0.45 * rate) / rate), k = gain * gain;
    const double a = 1.0 - k, b = 1.0 - k * c;
    return static_cast<float>(std::clamp((b - std::sqrt(std::max(0.0, b * b - a * a))) / a, 0.0, 0.9999));
}

struct Line {
    std::vector<float> v;
    size_t at = 0;
    explicit Line(size_t n) : v(n, 0.0f) {}
    float read() const { return v[at]; }
    void write(float x) {
        v[at] = x;
        if (++at == v.size()) at = 0;
    }
};

/// A place in the long line that moves by fading, never by sliding (which would bend the pitch).
struct Tap {
    size_t from = 0, to = 0;
    float share = 1;   ///< of `to`
    void aim(size_t want, bool now) {
        if (now) { from = to = want; share = 1; }
        else if (share >= 1 && want != to) { from = to; to = want; share = 0; }
    }
};

} // namespace

struct Reverb::Impl {
    /// What glides.
    enum { Room, High, Low, Decay, HighRatio, HighHz, LowHz, Early, Late, Smear, kGliding };
    double rate;
    std::array<float, kGliding> now{}, want{};
    bool ready = false;       ///< set() was called
    double wantEarly = 0, wantLate = 0;   ///< seconds

    std::vector<float> ring;
    size_t mask = 0, w = 0;
    Tap early, late;
    float fade;
    size_t tapAt[2][kTaps];
    float tapGain[kTaps];

    std::vector<Line> smear, lines;
    std::array<float, kLines> lose{}, pole{}, held{};
    float highPole = 0, high = 0, lowPole = 0, low = 0, lateScale = 0;

    explicit Impl(unsigned r) : rate(std::clamp(r, 4000u, 384000u)), fade(static_cast<float>(1.0 / (kFade * rate))) {
        size_t n = 1;
        while (n < static_cast<size_t>(0.46 * rate) + 2) n <<= 1;
        ring.assign(n, 0.0f);
        mask = n - 1;
        double sum = 0;
        for (float g : kTapGain) sum += static_cast<double>(g) * g;
        for (size_t k = 0; k < kTaps; ++k) {
            tapGain[k] = static_cast<float>(kTapGain[k] / std::sqrt(sum));
            for (int e = 0; e < 2; ++e) tapAt[e][k] = static_cast<size_t>(std::lround(kTapMs[e][k] * 0.001 * rate));
        }
        for (double ms : kSmearMs) smear.emplace_back(prime_from(ms * 0.001 * rate));
        for (double ms : kLineMs) lines.emplace_back(prime_from(ms * 0.001 * rate));
    }

    void set(const ReverbNumbers& in) {
        const ReverbNumbers n = castlemist::audio::clamp_reverb(in);
        using castlemist::audio::mb_gain;
        want[Room] = mb_gain(n.room);
        want[High] = mb_gain(n.roomHF);
        want[Low] = mb_gain(n.roomLF);
        want[Decay] = n.decayTime;
        want[HighRatio] = n.decayHFRatio;
        want[HighHz] = n.referenceHF;
        want[LowHz] = n.referenceLF;
        want[Early] = mb_gain(n.reflections);
        want[Late] = mb_gain(n.reverb);
        want[Smear] = 0.62f * n.diffusion / 100.0f;
        wantEarly = n.reflectionsDelay;
        // The lines answer only after the shortest of them: start that much sooner where there is room.
        wantLate = std::max(0.0, static_cast<double>(n.reflectionsDelay) + n.reverbDelay - kLineMs[0] * 0.001);
        if (!ready) {
            now = want;
            tune();
        }
        aim(!ready);
        ready = true;
    }

    void aim(bool at_once) {
        early.aim(static_cast<size_t>(std::lround(wantEarly * rate)), at_once);
        late.aim(static_cast<size_t>(std::lround(wantLate * rate)), at_once);
    }

    /// The filters and losses of `now`.
    void tune() {
        highPole = pole_for(now[High], now[HighHz], rate);
        lowPole = static_cast<float>(std::exp(-2.0 * kPi * now[LowHz] / rate));
        double kept = 0;
        for (size_t i = 0; i < kLines; ++i) {
            const double s = static_cast<double>(lines[i].v.size()) / rate, decay = std::max(0.05f, now[Decay]);
            const double g = std::pow(10.0, -3.0 * s / decay);
            const double gHigh = std::pow(10.0, -3.0 * s / (decay * std::max(0.05f, now[HighRatio])));
            lose[i] = static_cast<float>(g);
            pole[i] = pole_for(gHigh / g, now[HighHz], rate);
            kept += g * g / kLines;
        }
        lateScale = static_cast<float>(std::sqrt(std::max(0.0, 1.0 - kept) / kLines));
    }

    void glide() {
        aim(false);
        if (now == want) return;
        const float k = static_cast<float>(1.0 - std::exp(-static_cast<double>(kStep) / (kGlide * rate)));
        for (size_t i = 0; i < now.size(); ++i) {
            now[i] += (want[i] - now[i]) * k;
            if (std::fabs(want[i] - now[i]) <= 1e-4f * std::max(1e-3f, std::fabs(want[i]))) now[i] = want[i];
        }
        tune();
    }

    float at(size_t back) const { return ring[(w - back) & mask]; }

    void run(const float* in, float* out, size_t frames, float gain) {
        for (size_t f = 0; f < frames; ++f, out += 2) {
            float x = std::isfinite(in[f]) ? in[f] + kFloor : kFloor;
            // The room: the high part through a low pass, the low part on top or taken away.
            high += (x - high) * (1.0f - highPole);
            x = high;
            low += (x - low) * (1.0f - lowPole);
            x = (x + low * (now[Low] - 1.0f)) * now[Room];
            ring[w] = x;

            float l = 0, r = 0;
            for (size_t k = 0; k < kTaps; ++k) {
                float a = at(early.to + tapAt[0][k]), b = at(early.to + tapAt[1][k]);
                if (early.share < 1) {
                    a = a * early.share + at(early.from + tapAt[0][k]) * (1 - early.share);
                    b = b * early.share + at(early.from + tapAt[1][k]) * (1 - early.share);
                }
                l += a * tapGain[k];
                r += b * tapGain[k];
            }
            l *= now[Early];
            r *= now[Early];

            float t = at(late.to);
            if (late.share < 1) t = t * late.share + at(late.from) * (1 - late.share);
            for (Line& s : smear) {
                const float d = s.read(), y = d - now[Smear] * t;
                s.write(t + now[Smear] * y);
                t = y;
            }
            float sum = 0, a = 0, b = 0;
            for (size_t i = 0; i < kLines; ++i) {
                const float y = lines[i].read();
                a += y * kLeft[i];
                b += y * kRight[i];
                held[i] += (y * lose[i] - held[i]) * (1.0f - pole[i]);
                sum += held[i];
            }
            sum *= 2.0f / kLines;
            for (size_t i = 0; i < kLines; ++i) lines[i].write(t * kIn[i] + held[i] - sum);
            const float scale = lateScale * now[Late];
            out[0] += (l + a * scale) * gain;
            out[1] += (r + b * scale) * gain;

            w = (w + 1) & mask;
            early.share = std::min(1.0f, early.share + fade);
            late.share = std::min(1.0f, late.share + fade);
        }
    }
};

Reverb::Reverb(unsigned sampleRate) : impl_(std::make_unique<Impl>(sampleRate)) {}
Reverb::~Reverb() = default;
Reverb::Reverb(Reverb&&) noexcept = default;
Reverb& Reverb::operator=(Reverb&&) noexcept = default;

void Reverb::set(const ReverbNumbers& numbers) { impl_->set(numbers); }

void Reverb::process(const float* mono, float* stereo, size_t frames, float gain) {
    Impl& m = *impl_;
    if (!m.ready) return;
    for (size_t done = 0; done < frames; done += kStep) {
        m.glide();
        m.run(mono + done, stereo + done * 2, std::min(kStep, frames - done), gain);
    }
}

double reverb_tail(const ReverbNumbers& numbers) {
    const ReverbNumbers n = castlemist::audio::clamp_reverb(numbers);
    return std::min(kMaxReverbTail, static_cast<double>(n.reflectionsDelay) + n.reverbDelay + n.decayTime);
}

bool apply_reverb(Pcm& pcm, const ReverbNumbers& numbers, float send, size_t ceiling) {
    if (!(send > 0.0f) || !std::isfinite(send) || pcm.channels == 0 || pcm.sampleRate == 0) return false;
    const size_t frames = pcm.samples.size() / pcm.channels;
    const size_t most = std::min(ceiling, kMaxDecodedSamples) / 2;
    if (frames == 0 || most == 0) return false;
    const size_t tail = static_cast<size_t>(reverb_tail(numbers) * pcm.sampleRate);
    const size_t all = std::min(most, frames + tail);

    Reverb reverb(pcm.sampleRate);
    reverb.set(numbers);
    std::vector<int16_t> out(all * 2);
    std::array<float, 1024> mono;
    std::array<float, 2048> sum;
    const unsigned ch = pcm.channels;
    // The very end of the tail runs out to nothing.
    const size_t soft = std::min(all, std::max<size_t>(1, pcm.sampleRate / 10));
    for (size_t done = 0; done < all; done += mono.size()) {
        const size_t n = std::min(mono.size(), all - done);
        for (size_t i = 0; i < n; ++i) {
            const size_t f = done + i;
            const int16_t* s = f < frames ? pcm.samples.data() + f * ch : nullptr;
            const float a = s ? s[0] : 0.0f, b = s ? (ch > 1 ? s[1] : s[0]) : 0.0f;
            sum[i * 2] = a;
            sum[i * 2 + 1] = b;
            mono[i] = (a + b) * 0.5f * send;
        }
        reverb.process(mono.data(), sum.data(), n);
        for (size_t i = 0; i < n; ++i) {
            const size_t left = all - (done + i);
            const float k = all > frames && left <= soft ? static_cast<float>(left - 1) / static_cast<float>(soft) : 1.0f;
            for (size_t c = 0; c < 2; ++c)
                out[(done + i) * 2 + c] = static_cast<int16_t>(std::lround(std::clamp(sum[i * 2 + c] * k, -32768.0f, 32767.0f)));
        }
    }
    pcm.samples = std::move(out);
    pcm.channels = 2;
    return true;
}

} // namespace castlemist::snd
