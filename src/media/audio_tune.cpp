/// @file
/// @brief Volume and pitch for a decoded clip (audio_tune.h).

#include "castlemist/media/audio_tune.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace castlemist::snd {
namespace {

double clamp_ratio(double ratio) {
    if (!(ratio > 0.0)) return 1.0;  // NaN or not positive: the file's own rate
    return std::clamp(ratio, kMinPitch, kMaxPitch);
}

} // namespace

void apply_gain(Pcm& pcm, float gain) {
    if (!(gain >= 0.0f)) gain = 0.0f;  // NaN and negatives silence it
    gain = std::min(gain, kMaxGain);
    if (gain == 1.0f) return;
    for (int16_t& s : pcm.samples) {
        const float v = std::round(static_cast<float>(s) * gain);
        s = static_cast<int16_t>(std::clamp(v, -32768.0f, 32767.0f));
    }
}

size_t pitched_frames(size_t frames, double ratio) {
    if (frames == 0) return 0;
    ratio = clamp_ratio(ratio);
    const double n = std::ceil(static_cast<double>(frames) / ratio);
    // frames / 0.25 cannot pass SIZE_MAX for a real clip, but say so plainly.
    if (n >= static_cast<double>(SIZE_MAX / 8)) return SIZE_MAX / 8;
    return std::max<size_t>(1, static_cast<size_t>(n));
}

size_t samples_before_pitch(size_t ceiling, double ratio) {
    ratio = clamp_ratio(ratio);
    if (ratio >= 1.0) return ceiling;
    return static_cast<size_t>(std::floor(static_cast<double>(ceiling) * ratio));
}

bool resample_pitch(Pcm& pcm, double ratio, size_t ceiling) {
    const unsigned ch = pcm.channels;
    if (ch == 0) return false;
    pcm.samples.resize(pcm.samples.size() - pcm.samples.size() % ch);
    const size_t inFrames = pcm.samples.size() / ch;
    if (inFrames == 0) return false;
    ceiling = std::min(ceiling, kMaxDecodedSamples);
    const size_t maxFrames = ceiling / ch;
    ratio = clamp_ratio(ratio);
    if (ratio == 1.0) {
        if (inFrames > maxFrames) pcm.samples.resize(maxFrames * ch);
        return maxFrames > 0;
    }
    const size_t outFrames = std::min(pitched_frames(inFrames, ratio), maxFrames);
    if (outFrames == 0) {
        pcm.samples.clear();
        return false;
    }
    // Output frame j reads the input at j * ratio, between two frames; the last one
    // holds the final input frame.
    std::vector<int16_t> out(outFrames * ch);
    const int16_t* in = pcm.samples.data();
    for (size_t j = 0; j < outFrames; ++j) {
        const double at = static_cast<double>(j) * ratio;
        size_t i0 = static_cast<size_t>(at);
        if (i0 >= inFrames) i0 = inFrames - 1;
        const size_t i1 = std::min(i0 + 1, inFrames - 1);
        const double t = std::clamp(at - static_cast<double>(i0), 0.0, 1.0);
        for (unsigned c = 0; c < ch; ++c) {
            const double a = in[i0 * ch + c], b = in[i1 * ch + c];
            const double v = std::round(a + (b - a) * t);
            out[j * ch + c] = static_cast<int16_t>(std::clamp(v, -32768.0, 32767.0));
        }
    }
    pcm.samples = std::move(out);
    return true;
}

void trim_start(Pcm& pcm, double seconds) {
    if (!pcm.channels || !pcm.sampleRate || !(seconds > 0.0)) return;
    const size_t frames = pcm.samples.size() / pcm.channels;
    if (frames < 2) return;
    const double want = seconds * static_cast<double>(pcm.sampleRate);
    // Past the end: around the clip again (a loop's start offset may be any place in it).
    const size_t skip = want >= static_cast<double>(frames)
                            ? static_cast<size_t>(std::fmod(want, static_cast<double>(frames)))
                            : static_cast<size_t>(want);
    if (!skip || skip >= frames) return;
    pcm.samples.erase(pcm.samples.begin(), pcm.samples.begin() + static_cast<std::ptrdiff_t>(skip * pcm.channels));
}

unsigned repeat(Pcm& pcm, unsigned times, size_t ceiling) {
    if (!pcm.channels) return 0;
    pcm.samples.resize(pcm.samples.size() - pcm.samples.size() % pcm.channels);
    const size_t one = pcm.samples.size();
    if (!one) return 0;
    ceiling = std::min(ceiling, kMaxDecodedSamples);
    const size_t fit = std::max<size_t>(1, ceiling / one);
    const unsigned n = static_cast<unsigned>(std::min<size_t>(std::max(1u, times), fit));
    if (n < 2) return 1;
    pcm.samples.reserve(one * n);
    for (unsigned k = 1; k < n; ++k) pcm.samples.insert(pcm.samples.end(), pcm.samples.begin(), pcm.samples.begin() + static_cast<std::ptrdiff_t>(one));
    return n;
}

void apply_fades(Pcm& pcm, double inSeconds, double outSeconds) {
    if (!pcm.channels || !pcm.sampleRate) return;
    const size_t frames = pcm.samples.size() / pcm.channels;
    if (!frames) return;
    const auto span = [&](double seconds) -> size_t {
        if (!(seconds > 0.0)) return 0;
        const double f = seconds * static_cast<double>(pcm.sampleRate);
        return f >= static_cast<double>(frames / 2) ? frames / 2 : static_cast<size_t>(f);
    };
    const size_t in = span(inSeconds), out = span(outSeconds);
    for (size_t f = 0; f < in; ++f) {
        const float g = static_cast<float>(f) / static_cast<float>(in);
        for (unsigned c = 0; c < pcm.channels; ++c) {
            int16_t& v = pcm.samples[f * pcm.channels + c];
            v = static_cast<int16_t>(static_cast<float>(v) * g);
        }
    }
    for (size_t f = 0; f < out; ++f) {
        const float g = static_cast<float>(f) / static_cast<float>(out);
        const size_t at = frames - 1 - f;
        for (unsigned c = 0; c < pcm.channels; ++c) {
            int16_t& v = pcm.samples[at * pcm.channels + c];
            v = static_cast<int16_t>(static_cast<float>(v) * g);
        }
    }
}

} // namespace castlemist::snd
