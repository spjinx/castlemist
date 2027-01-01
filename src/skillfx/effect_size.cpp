#include "castlemist/skillfx/skill_book.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace castlemist::skillfx {

namespace {

// Where an effect names no limit, the game takes these.
constexpr float kNoSmallest = 0.001f, kNoLargest = 100.f;

std::string number(float v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.3g", static_cast<double>(v));
    return text;
}

}  // namespace

float EffectSize::within(float size) const {
    const float low = smallest > 0 ? smallest : kNoSmallest, high = largest > 0 ? largest : kNoLargest;
    return std::min(std::max(size, low), high);   // the two may be the wrong way round
}

float EffectSize::at(float body) const { return within(own) * (with_body ? within(body) : 1.f); }

std::array<float, 2> EffectSize::range(float body) const {
    const float times = with_body ? within(body) : 1.f;
    return {within(dice[0]) * times, within(dice[1]) * times};
}

std::string EffectSize::text() const {
    const std::array<float, 2> r = range();
    const std::string low = number(r[0]), high = number(r[1]);
    return low == high ? low : low + " to " + high;
}

EffectSize effect_size(const SkillPart& p) {
    EffectSize s;
    s.own = p.scale;
    s.dice = p.dice;
    s.smallest = p.smallest, s.largest = p.largest;
    s.with_body = !p.same_size && p.kind != 10;
    s.by_distance = p.by_distance;
    return s;
}

float size_by_distance(float away) { return std::isfinite(away) ? std::clamp(away / 350.f, 0.5f, 2.f) : 1.f; }

}  // namespace castlemist::skillfx
