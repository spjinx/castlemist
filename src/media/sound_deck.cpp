/// @file
/// @brief castlemist/media/sound_deck.h.

#include "castlemist/media/sound_deck.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace castlemist::snd {

// A new round of all files. The one that comes first is not the one that played last.
void SoundDeck::shuffle(bool without_first, std::minstd_rand& random) {
    left_.clear();
    for (int i = without_first ? 1 : 0; i < static_cast<int>(files_); ++i) left_.push_back(i);
    std::shuffle(left_.begin(), left_.end(), random);
    if (left_.size() > 1 && left_.back() == last_)
        std::swap(left_.back(), left_[std::uniform_int_distribution<size_t>(0, left_.size() - 2)(random)]);
}

int SoundDeck::next(const std::vector<double>& weights, int mode, std::minstd_rand& random) {
    if (weights.empty()) return -1;
    if (files_ != weights.size()) {
        *this = SoundDeck{};
        files_ = weights.size();
    }
    int pick = 0;
    if (files_ > 1) switch (mode) {
        case 1: pick = (last_ + 1) % static_cast<int>(files_); break;
        case 2:
        case 3:
        case 4: {
            if (!begun_ && mode != 2) {
                if (mode == 3) shuffle(true, random);   // the first round: file 1, then the others
                break;
            }
            if (left_.empty()) shuffle(mode == 4, random);
            pick = left_.back();
            left_.pop_back();
            break;
        }
        default: {
            std::vector<double> w = weights;
            for (double& x : w)
                if (!(std::isfinite(x) && x > 0.0)) x = 1e-3;
            if (last_ >= 0) w[static_cast<size_t>(last_)] = 0.0;
            pick = static_cast<int>(std::discrete_distribution<size_t>(w.begin(), w.end())(random));
        }
    }
    begun_ = true;
    last_ = pick;
    return pick;
}

void SoundDeck::move(const std::vector<int>& to, size_t files) {
    const auto now = [&](int i) { return i >= 0 && static_cast<size_t>(i) < to.size() && to[static_cast<size_t>(i)] < static_cast<int>(files) ? to[static_cast<size_t>(i)] : -1; };
    files_ = files;
    last_ = now(last_);
    std::vector<int> left;
    for (const int i : left_)
        if (const int n = now(i); n >= 0) left.push_back(n);
    left_ = std::move(left);
}

float draw_between(float lo, float hi, int bias, const std::function<float()>& even) {
    const float r = even(), c = r * r * r, span = hi - lo;
    switch (bias) {
    case 1: return lo + span * c;
    case 2: return lo + span * 0.5f + span * 0.5f * (even() < 0.5f ? -c : c);
    case 3: return lo + span * (1.0f - c);
    case 4: return lo + span * (c < 0.02195f ? c : 1.0f - c);
    default: return lo + span * r;
    }
}

} // namespace castlemist::snd
