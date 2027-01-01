#include "castlemist/skillfx/body_look.h"

#include <algorithm>
#include <cmath>

namespace castlemist::skillfx {

namespace {

constexpr double kStep = 1.0 / 60;       // of a push, at most
constexpr double kLongestPush = 3.0;
constexpr float kFarthestCamera = 600;   // inches: zoomed out all the way

float dice(uint32_t seed, uint32_t n) {  // 0..1, the same for the same two numbers
    uint32_t x = seed * 0x9E3779B1u ^ (n + 1) * 0x85EBCA77u;
    x ^= x >> 15, x *= 0x2C1B3C6Du, x ^= x >> 12, x *= 0x297A2D39u, x ^= x >> 15;
    return float(x >> 8) / float(1u << 24);
}

/// A value on its way to a goal, as the game eases it: it gets there in about @p time, without going past.
struct Eased {
    double at = 0, speed = 0;
    void go(double goal, double time, double dt) {
        if (time <= 0) {
            at = goal, speed = 0;
            return;
        }
        const double w = 2 / time, d = at - goal, k = speed + w * d, e = std::exp(-w * dt);
        at = goal + (d + k * dt) * e;
        speed = (speed - w * k * dt) * e;
    }
};

float push_at(const CameraShake& s, double age, double* over = nullptr) {
    double x = 0, v = s.speed, t = 0;
    while (t < age && t < kLongestPush) {
        const double dt = std::min(kStep, age - t);
        v += (-double(s.stiffness) * x - double(s.damping) * v) * dt;
        x += v * dt;
        t += dt;
        if (std::abs(x) < 1 && std::abs(v) < 10) {
            if (over) *over = t;
            return 0;
        }
    }
    if (over) *over = std::min(age, kLongestPush);
    return t >= kLongestPush ? 0.f : float(x);
}

}  // namespace

float glow_strength(const BodyGlow& g, double age, double stop) {
    if (age < 0) return 0;
    const auto rising = [&](double t) { return g.in_ms ? std::clamp(t * 1000 / g.in_ms, 0.0, 1.0) : 1.0; };
    double state = rising(age);
    if (stop >= 0 && age >= stop) state = g.out_ms ? rising(stop) - (age - stop) * 1000 / g.out_ms : 0.0;
    if (stop >= 0 && age >= stop && state <= 0) return 0;
    return std::clamp(1.f - (g.from + (g.to - g.from) * float(std::clamp(state, 0.0, 1.0))), 0.f, 1.f);
}

std::array<float, 4> glow_color(const BodyGlow& g, float s) {
    std::array<float, 4> c = g.color;
    for (size_t k = 0; k < 3; ++k) {
        if (g.way == GlowWay::Add) c[k] *= s;
        if (g.way == GlowWay::Twice) c[k] = 0.5f + (c[k] - 0.5f) * s;   // half of it twice changes nothing
    }
    c[3] = g.way == GlowWay::Blend ? c[3] * s : 1.f;
    return c;
}

float rattle_strength(const CameraShake& s, double age, double stop) {
    if (age < 0) return 0;
    const double rise = s.rise_ms / 1000.0, fall = s.fall_ms / 1000.0, hold = s.hold_ms / 1000.0, out = s.out_ms / 1000.0;
    if (stop < 0) stop = rise + fall + hold;
    Eased e;
    const auto part = [&](double from, double to, double goal, double time) {
        const double end = std::min({to, age, stop});
        if (end >= from) e.go(goal, time, end - from);
    };
    part(0, rise, s.peak, rise);
    part(rise, rise + fall, s.level, fall);
    part(rise + fall, stop, s.level, fall);
    if (age > stop) e.go(0, out, age - stop);
    return e.at > 0.01 ? float(e.at) : 0.f;
}

double push_length(const CameraShake& s) {
    double over = 0;
    push_at(s, kLongestPush, &over);
    return over;
}

std::array<float, 2> rattle_offset(float strength, double seconds) {
    if (!(strength > 0) || seconds < 0) return {};
    const auto n = uint32_t(seconds * 60);
    return {(dice(7, n * 2) - 0.5f) * strength, (dice(7, n * 2 + 1) - 0.5f) * strength};
}

std::array<float, 2> push_offset(const CameraShake& s, double age, float away, uint32_t seed) {
    if (age < 0 || away > s.reach) return {};
    std::array<float, 2> way = s.way;
    if (s.any_way)
        for (size_t k = 0; k < 2; ++k) {
            const float r = dice(seed, uint32_t(1000 + k)) * 2 - 1;
            way[k] = std::copysign(0.1f + 0.9f * std::abs(r), r);
        }
    const float length = std::hypot(way[0], way[1]);
    if (length < 1e-4f) return {};
    float x = push_at(s, age) / length;
    if (s.weaker && s.reach > 0) x *= 1 - away * away / (s.reach * s.reach);
    return {way[0] * x, way[1] * x};
}

void ShakeSum::add(const CameraShake& s, double age, float far_off, uint32_t seed, double stop) {
    if (age < 0 || far_off > s.reach) return;
    if (!s.push) {
        rattle_ += rattle_strength(s, age, stop);
        return;
    }
    const std::array<float, 2> by = push_offset(s, age, far_off, seed);
    push_[0] += by[0], push_[1] += by[1];
}

std::array<float, 2> ShakeSum::at(double seconds, float away) const {
    const std::array<float, 2> by = rattle_offset(rattle_, seconds);
    const float share = shake_share(away);
    return {push_[0] + by[0] * share, push_[1] + by[1] * share};
}

float shake_share(float distance) { return 1.2f * std::clamp(distance, 0.f, kFarthestCamera) / kFarthestCamera; }

}  // namespace castlemist::skillfx
