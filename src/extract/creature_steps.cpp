/// @file
/// @brief Footsteps for a creature whose files name none (castlemist/extract/creature_steps.h).

#include "castlemist/extract/creature_steps.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace castlemist::extract {

bool is_step_word(std::string_view label) {
    const std::initializer_list<std::string_view> words = {"foot", "step", "heel", "toe", "hoof", "paw", "stomp", "slith"};
    return std::any_of(words.begin(), words.end(), [&](std::string_view word) { return label.find(word) != label.npos; });
}

const char* step_cue(float speed) { return speed >= 0.6f ? "hcrtfootmd" : "hcrtfootsm"; }

// One creature in ten is smaller than the first bound, one in five larger than the second.
const char* step_weight(float radius) { return radius > 1.0f && radius < 45.0f ? "l" : radius < 110.0f ? "m" : "h"; }

std::vector<float> step_times(std::vector<float> marks) {
    constexpr float kTogether = 0.05f;
    std::erase_if(marks, [](float t) { return !std::isfinite(t) || t < 0.0f; });
    std::sort(marks.begin(), marks.end());
    std::vector<float> out;
    for (const float t : marks)
        if (out.empty() || t - out.back() >= kTogether) out.push_back(t);
    return out;
}

} // namespace castlemist::extract
