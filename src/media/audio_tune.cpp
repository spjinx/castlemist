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

} // namespace castlemist::snd
