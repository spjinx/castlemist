#include "castlemist/extract/ground_pass.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace castlemist::extract {

namespace {

constexpr float kLeap = 120.f;   // inches in one picture: not a way, a new start
constexpr size_t kWord = 3, kWay = 10, kLetters = 12;

/// The way letter @p c stands for, toward the body's right and ahead.
std::array<float, 2> way_of(char c) {
    constexpr float k = 0.70710678f;
    switch (c) {
        case ' ': case 'f': return {0, 1};
        case 'b': return {0, -1};
        case 'l': return {-1, 0};
        case 'r': return {1, 0};
        case 'q': return {-k, k};
        case 'e': return {k, k};
        case 'z': return {-k, -k};
        case 'c': return {k, -k};
        default: return {};
    }
}

}  // namespace

std::array<float, 2> ground_under(std::string_view name, float speed) {
    if (!(speed > 1.f)) return {};
    char way = 0;
    if (name.starts_with("Bound")) {   // hands tied: "BoundWalk", "BoundRun", "BoundWalkB"
        const std::string_view does = name.substr(5);
        way = does == "Walk" || does == "Run" ? 'f' : does == "WalkB" ? 'b' : 0;
    } else if (name.size() > kWord && name.size() <= kLetters && name[2] == 'm') {
        std::string_view does = name.substr(kWord);
        if (does.starts_with("lean")) return {};   // a turn
        for (const std::string_view gait : {"walk", "run", "sprint", "limp", "swim"})
            if (does.starts_with(gait)) way = name.size() > kWay ? name[kWay] : ' ';
    }
    const std::array<float, 2> to = way_of(way);
    return {to[0] * speed, to[1] * speed};   // its right is -x and ahead is -y: the ground goes the other way
}

void GroundPass::set_model(const std::vector<castlemist::granny::Anim>& clips, const std::vector<float>& speeds) {
    ways_.clear();
    for (size_t i = 0; i < std::min(clips.size(), speeds.size()); ++i) ways_.push_back(ground_under(clips[i].name, speeds[i]));
    mix_ = clips_ = new_ = {};
}

void GroundPass::come(float x, float y) {
    const std::array<float, 2> by{x - mix_[0], y - mix_[1]};
    mix_ = {x, y};
    if ((x == 0 && y == 0) || !(std::hypot(by[0], by[1]) < kLeap)) return;
    new_[0] += by[0], new_[1] += by[1];
}

void GroundPass::play(int index, double seconds) {
    if (index < 0 || static_cast<size_t>(index) >= ways_.size() || !(seconds > 0)) return;
    for (size_t k = 0; k < 2; ++k) {
        const float by = ways_[static_cast<size_t>(index)][k] * static_cast<float>(std::min(seconds, 0.25));
        clips_[k] += by, new_[k] += by;
    }
}

std::array<float, 2> GroundPass::take() {
    const std::array<float, 2> out = new_;
    new_ = {};
    return out;
}

}  // namespace castlemist::extract
