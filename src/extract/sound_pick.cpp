/// @file
/// @brief castlemist/extract/sound_pick.h.

#include "castlemist/extract/sound_pick.h"

#include "castlemist/extract/sound_code.h"

#include <cmath>

namespace castlemist::extract {

float SoundPicker::even() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(random_); }

float SoundPicker::draw(const ScriptParam& p, float otherwise) {
    if (p.type != 1 || !std::isfinite(p.lo) || !std::isfinite(p.hi) || !(p.hi > p.lo) || !(p.lo > 0.0f)) return otherwise;
    return sound_draw(p.lo, p.hi, p.bias, [this] { return even(); });
}

int SoundPicker::next(uint64_t sound, const std::vector<double>& weights, int mode) {
    return weights.empty() ? -1 : decks_[sound].next(weights, mode, random_);
}

} // namespace castlemist::extract
