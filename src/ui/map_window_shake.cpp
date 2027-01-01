#include "detail/map_window_shake.h"

#include <algorithm>
#include <cmath>

namespace castlemist::ui {

namespace fx = castlemist::skillfx;

namespace {

/// A rattle counts for how far the game's camera is from the one it follows. A walker here looks through its own
/// eyes, so this stands in: what the game's camera has in the middle of its way.
constexpr float kCameraAway = 375.f;

double length_of(const fx::CameraShake& s) {
    return s.push ? fx::push_length(s) : (s.rise_ms + s.fall_ms + s.hold_ms + s.out_ms) / 1000.0;
}

}  // namespace

fx::CameraShake turtle_shake() {
    fx::CameraShake s;
    s.push = s.everybody = s.weaker = true;
    s.damping = 20;
    s.stiffness = 800;
    s.speed = 400;
    s.reach = 200;
    s.way = {0, 1};
    return s;
}

void WalkShake::start(const fx::CameraShake& shake, const float at[3]) {
    if (on) going_.push_back({shake, {at[0], at[1], at[2]}, 0, count_++});
}

bool WalkShake::step(const castlemist::world::TravelNow& now, double seconds) {
    for (One& one : going_) one.age += seconds;
    time_ += seconds;
    std::erase_if(going_, [](const One& one) { return one.age > length_of(one.shake); });
    if (now.ride == ride_ && now.shakes > seen_) start(turtle_shake(), now.feet);
    ride_ = now.ride, seen_ = now.shakes;
    fx::ShakeSum sum;
    for (const One& one : going_)
        sum.add(one.shake, one.age, std::hypot(one.at[0] - now.feet[0], one.at[1] - now.feet[1], one.at[2] - now.feet[2]), one.seed);
    const std::array<float, 2> before = eye_;
    eye_ = sum.at(time_, kCameraAway);
    return eye_ != before;
}

void WalkShake::clear() {
    going_.clear();
    eye_ = {};
}

}  // namespace castlemist::ui
