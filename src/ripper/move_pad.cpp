/// @file
/// @brief The ground tree of the Unity export and its player (castlemist/ripper/move_pad.h).

#include "castlemist/ripper/move_pad.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace castlemist::ripper {
namespace {

constexpr float kPi = 3.14159265f, kRadians = kPi / 180.0f;
constexpr float kFollow = 0.06f;      // seconds: how quickly the velocity comes near the dot
constexpr float kReachOver = 1.1f;    // of the fastest clip
constexpr float kSamePlace = 1e-3f;   // metres a second

constexpr std::array<const char*, 3> kGaits = {"Walk", "Run", "Sprint"};

bool starts_with(const std::string& s, const std::string& head) { return s.compare(0, head.size(), head) == 0; }
bool ends_with(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}
bool goes(const std::string& state) {
    return std::any_of(kGaits.begin(), kGaits.end(), [&](const char* g) { return starts_with(state, std::string("Ground ") + g); });
}

/// The way a state goes, as long as 1. A name without a way goes ahead.
std::array<float, 2> way_of(const std::string& state) {
    float right = 0.0f, ahead = 0.0f;
    if (state.find("Forward") != std::string::npos) ahead += 1.0f;
    if (state.find("Backward") != std::string::npos) ahead -= 1.0f;
    if (ends_with(state, " Left")) right -= 1.0f;
    if (ends_with(state, " Right")) right += 1.0f;
    const float length = std::hypot(right, ahead);
    if (length == 0.0f) return {0.0f, 1.0f};
    return {right / length, ahead / length};
}

/// @p degrees within half a turn to each side.
float half_turn(float degrees) { return degrees - 360.0f * std::round(degrees / 360.0f); }

const AnimatorState* state_of(const AnimatorPlan& plan, const std::string& name) {
    for (const AnimatorState& s : plan.states)
        if (s.name == name) return &s;
    return nullptr;
}

/// The angle from one way to another, half a turn at most, to the right positive.
float angle(const MovePlace& from, float right, float ahead) {
    return std::atan2(right * from.ahead - ahead * from.right, right * from.right + ahead * from.ahead);
}

}  // namespace

float MovePlace::speed() const { return std::hypot(right, ahead); }

bool GroundTree::moves() const {
    return std::any_of(places.begin(), places.end(), [](const MovePlace& p) { return p.speed() > 0.0f; });
}

bool is_ground_tree_state(const std::string& name) { return name == "Ground Idle" || name == "Ground Alert" || goes(name); }

GroundTree ground_tree(const AnimatorPlan& plan, const std::vector<float>& speeds, const std::vector<float>& feet) {
    GroundTree out;
    out.stance = plan.stance;
    const auto place = [](const AnimatorState& s) {
        MovePlace p;
        p.state = s.name;
        p.clip = s.clip;
        p.yaw = half_turn(s.yawDegrees);
        p.from = s.from;
        return p;
    };
    // A weapon in hand stands ready.
    const AnimatorState* stand = plan.stance != 'u' ? state_of(plan, "Ground Alert") : nullptr;
    if (!stand || stand->clip < 0) stand = state_of(plan, "Ground Idle");
    if (stand && stand->clip >= 0) out.places.push_back(place(*stand));
    for (const AnimatorState& s : plan.states) {
        if (!goes(s.name) || s.clip < 0 || state_of(plan, s.name) != &s) continue;
        const size_t clip = static_cast<size_t>(s.clip);
        const auto metres = [clip](const std::vector<float>& by) {
            return clip < by.size() ? static_cast<float>(clip_ground_speed(by[clip], true)) : 0.0f;
        };
        float speed = metres(speeds);
        MovePlace p = place(s);
        p.ownSpeed = speed > 0.01f;
        if (!p.ownSpeed) {
            speed = metres(feet);
            p.byFeet = speed > 0.01f;
            if (!p.byFeet) speed = kNoClipSpeed;
        }
        const std::array<float, 2> way = way_of(s.name);
        p.right = way[0] * speed;
        p.ahead = way[1] * speed;
        out.places.push_back(std::move(p));
    }
    return out;
}

std::vector<char> ground_tree_stances(const castlemist::model::AnimMachine& machine, const std::vector<uint64_t>& tokens) {
    std::vector<uint64_t> open;   // the names whose first letter is the stance's to fill
    for (const castlemist::model::AnimMachineState& s : machine.states) {
        if (!is_ground_tree_state(s.name)) continue;
        for (const castlemist::model::AnimMachineAction& a : s.actions)
            if (a.kind == castlemist::model::AnimMachineAction::PlayAnimation && a.sequence &&
                fill_stance(a.sequence, 'a') != a.sequence)
                open.push_back(a.sequence);
    }
    std::vector<char> out;
    const auto add = [&](char stance) {
        if (std::any_of(open.begin(), open.end(), [&](uint64_t s) { return named_clip(fill_stance(s, stance), tokens) >= 0; }))
            out.push_back(stance);
    };
    add('u');
    for (char c = 'a'; c <= 'z'; ++c)
        if (c != 'u') add(c);
    return out;
}

std::vector<float> place_shares(const std::vector<MovePlace>& places, float right, float ahead) {
    // Every pair of clips i and j has a band between them: 1 at i, 0 at j. A clip counts as much as
    // the least of its bands. The bands lie in a space of (how fast, which way), where the way
    // counts twice as much.
    constexpr float kWayCounts = 2.0f;
    const float speed = std::hypot(right, ahead);
    const bool still = speed < 1e-6f;
    std::vector<float> out(places.size(), 0.0f);
    float all = 0.0f;
    for (size_t i = 0; i < places.size(); ++i) {
        const MovePlace& a = places[i];
        const float from = a.speed();
        float least = 1.0f;
        for (size_t j = 0; j < places.size() && least > 0.0f; ++j) {
            const MovePlace& b = places[j];
            if (i == j || std::hypot(b.right - a.right, b.ahead - a.ahead) < kSamePlace) continue;
            const float to = b.speed(), mean = (from + to) * 0.5f;
            float way_b = 0.0f, way_p = 0.0f;
            if (from == 0.0f) {            // the middle has no way of its own: the other one's counts
                way_b = still ? 0.0f : std::fabs(angle(b, right, ahead));
            } else if (to == 0.0f) {
                way_b = way_p = still ? 0.0f : std::fabs(angle(a, right, ahead));
            } else {
                way_b = kWayCounts * angle(a, b.right, b.ahead);
                way_p = still ? way_b : kWayCounts * angle(a, right, ahead);
                if (std::fabs(way_b) > kWayCounts * kPi * 0.99f) {   // right behind it: both sides are the same
                    way_b = std::fabs(way_b);
                    way_p = std::fabs(way_p);
                }
            }
            const float fast_b = (to - from) / mean, fast_p = (speed - from) / mean;
            const float size = fast_b * fast_b + way_b * way_b;
            if (size <= 0.0f) continue;
            least = std::min(least, 1.0f - (fast_p * fast_b + way_p * way_b) / size);
        }
        all += out[i] = std::max(0.0f, least);
    }
    if (all > 0.0f) {
        for (float& w : out) w /= all;
    } else if (!out.empty()) {   // a wide gap between two ways can leave nothing: the nearest one then
        size_t near = 0;
        float best = std::numeric_limits<float>::max();
        for (size_t i = 0; i < places.size(); ++i)
            if (const float d = std::hypot(places[i].right - right, places[i].ahead - ahead); d < best) near = i, best = d;
        out[near] = 1.0f;
    }
    return out;
}

std::vector<MoveRing> ground_rings(const GroundTree& tree) {
    std::vector<MoveRing> out;
    for (const char* gait : kGaits) {
        const std::string head = std::string("Ground ") + gait;
        const MovePlace* best = nullptr;
        for (const MovePlace& p : tree.places)
            if (starts_with(p.state, head) && (!best || p.state == head + " Forward")) best = &p;
        if (!best) continue;
        const float speed = best->speed();
        const auto same = std::find_if(out.begin(), out.end(), [&](const MoveRing& r) { return std::fabs(r.speed - speed) < 0.05f; });
        if (same == out.end()) {
            out.push_back({gait, speed});
        } else {
            std::string word = gait;
            word[0] = static_cast<char>(word[0] - 'A' + 'a');
            same->name += ", " + word;
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const MoveRing& a, const MoveRing& b) { return a.speed < b.speed; });
    return out;
}

// ------------------------------------------------------------------ player --

MovePad::MovePad(GroundTree tree, const std::vector<MoveClip>& clips) : tree_(std::move(tree)) {
    float top = 0.0f;
    for (const MovePlace& p : tree_.places) {
        const bool known = p.clip >= 0 && static_cast<size_t>(p.clip) < clips.size();
        lengths_.push_back(known ? std::max(0.0f, clips[static_cast<size_t>(p.clip)].duration) : 0.0f);
        top = std::max(top, p.speed());
    }
    if (top > 0.0f) reach_ = top * kReachOver;
    mix(0.0f);
}

void MovePad::ask(float right, float ahead) {
    if (!std::isfinite(right) || !std::isfinite(ahead)) return;
    const float out = std::hypot(right, ahead), keep = out > reach_ ? reach_ / out : 1.0f;
    asked_[0] = right * keep;
    asked_[1] = ahead * keep;
}

float MovePad::speed() const { return std::hypot(now_[0], now_[1]); }

void MovePad::step(float dt) {
    dt = std::max(0.0f, dt);
    const float near = 1.0f - std::exp(-dt / kFollow);
    for (int k = 0; k < 2; ++k) {
        now_[k] += (asked_[k] - now_[k]) * near;
        if (std::fabs(asked_[k] - now_[k]) < 0.005f) now_[k] = asked_[k];
    }
    mix(dt);
}

void MovePad::mix(float dt) {
    shares_ = place_shares(tree_.places, now_[0], now_[1]);
    float length = 0.0f;
    for (size_t i = 0; i < shares_.size(); ++i) length += shares_[i] * lengths_[i];
    if (length > 0.0f) phase_ = std::fmod(phase_ + dt / length, 1.0f);
    layers_.clear();
    for (size_t i = 0; i < shares_.size(); ++i) {
        if (shares_[i] <= 0.0005f) continue;
        MoveLayer l;
        l.clip = tree_.places[i].clip;
        l.time = phase_ * lengths_[i];
        l.weight = shares_[i];
        l.yaw = tree_.places[i].yaw;
        layers_.push_back(l);
    }
}

}  // namespace castlemist::ripper
