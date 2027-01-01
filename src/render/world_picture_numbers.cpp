/// @file
/// @brief The numbers of the last picture steps (see world_picture_numbers.h; addresses and proofs in
///        docs/research/gw2-engine-last-picture.md).

#include "world_picture_numbers.h"

#include <algorithm>
#include <cmath>

namespace castlemist::render {

namespace {

using Extractor = castlemist::model::Extractor;
using Effect = Extractor::MapEnvEffect;

constexpr double kEyeForgets = 10;   // seconds without a picture

void add(CornerNumbers& to, const Effect& e, float w) {
    const CornerNumbers own;
    const auto pick = [&](uint32_t bit, float v, float other, float lo, float hi) {
        return ((e.has & bit) && std::isfinite(v) ? std::clamp(v, lo, hi) : other) * w;
    };
    to.amount += pick(Effect::SsaoAmount, e.ssaoAmount, own.amount, 0, 5);
    to.brighten += pick(Effect::SsaoBrighten, e.ssaoBrighten, own.brighten, 0, 1);
    to.contrast += pick(Effect::SsaoContrast, e.ssaoContrast, own.contrast, 0.5f, 1.5f);
    to.sunScale += pick(Effect::SsaoSunScale, e.ssaoSunScale, own.sunScale, 0, 1);
}

} // namespace

CornerNumbers mix_corners(const Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day, bool underWater) {
    const std::array<float, 3> slots = filter_slot_weights(day, underWater);
    CornerNumbers mix{0, 0, 0, 0};
    float sum = 0;
    for (const EnvPart& q : parts) {
        const std::vector<Effect>& effects = q.zone && !q.zone->effect.empty() ? q.zone->effect : sky.effect;
        for (size_t k = 0; k < slots.size(); ++k) {
            const float w = slots[k] * q.w;
            if (!(w > 0)) continue;
            add(mix, effects.empty() ? Effect{} : effects[k < effects.size() ? k : 0], w);
            sum += w;
        }
    }
    if (!(sum > 0)) return {};
    for (float* v : {&mix.amount, &mix.brighten, &mix.contrast, &mix.sunScale}) *v /= sum;
    return mix;
}

EyeNumbers mix_eye(const Extractor::MapSky& sky, const std::vector<EnvPart>& parts) {
    constexpr float EyeNumbers::*kAll[] = {&EyeNumbers::brightTime, &EyeNumbers::dimTime, &EyeNumbers::darkCoeff, &EyeNumbers::darkExp,
                                           &EyeNumbers::darkMin, &EyeNumbers::darkMax, &EyeNumbers::brightMin, &EyeNumbers::brightMax,
                                           &EyeNumbers::brightScale, &EyeNumbers::darkScale};
    EyeNumbers mix;
    for (const auto v : kAll) mix.*v = 0;
    float sum = 0;
    for (const EnvPart& q : parts) {
        const EyeNumbers& n = q.zone && q.zone->eye.present ? q.zone->eye : sky.eye;   // not stored: the game's own
        for (const auto v : kAll) mix.*v += n.*v * q.w;
        mix.present = mix.present || n.present;
        sum += q.w;
    }
    if (!(sum > 0)) return {};
    for (const auto v : kAll) {
        mix.*v /= sum;
        if (!std::isfinite(mix.*v)) return {};
    }
    return mix;
}

float eye_after(float memory, float seen, const EyeNumbers& n, double dt) {
    seen = std::clamp(seen, 0.0f, 1.0f);
    if (memory < 0 || dt > kEyeForgets) return seen;
    const float time = seen > memory ? n.brightTime : n.dimTime;
    if (!(time > 0)) return seen;
    const float most = 0.5f / time * static_cast<float>(std::max(dt, 0.0));
    return memory + std::clamp(seen - memory, -most, most);
}

EyeShares eye_shares(float memory, const EyeNumbers& n) {
    const auto part = [](float a, float b) { return std::clamp(a / (std::fabs(b) > 1e-5f ? b : 1e-5f), 0.0f, 1.0f); };
    const float top = std::max(n.brightMax, 0.2f);
    EyeShares s;
    s.dark = part(n.darkMax - memory, n.darkMax - n.darkMin);
    s.bright = part(memory - top, top - n.brightMin);
    s.plain = std::max(0.0f, 1 - s.dark - s.bright);
    return s;
}

float eye_brightness(float y, const EyeShares& s, const EyeNumbers& n) {
    const float four = 4 * y;
    return std::clamp(s.plain * y + s.dark * n.darkCoeff * std::pow(std::max(y, 0.0f), std::max(n.darkExp, 1e-5f)) +
                          s.bright * std::min(y, four * four / 6), 0.0f, 1.0f);
}

uint32_t picture_steps(PictureLook look, uint32_t off) {
    constexpr uint32_t kMedium = kStepCorners | kStepLift | kStepShine | kStepEdges | kStepLive | kStepTouch | kStepLamps,
                       kHigh = kMedium | kStepRays | kStepEye;
    return (look == PictureLook::High ? kHigh : look == PictureLook::Medium ? kMedium : 0u) & ~off;
}

} // namespace castlemist::render
