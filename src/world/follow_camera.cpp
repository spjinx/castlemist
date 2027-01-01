/// @file
/// @brief FollowCamera (follow_camera.h).

#include "castlemist/world/follow_camera.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {
namespace {

// The game's numbers, gw2-engine-cameras.md 2.3 to 2.8.
constexpr float kLow = 40.0f, kOfHeight = 0.8f;       // the look-at point: at least so high; share of the body's height
constexpr float kNearLift = 18.0f, kFarLift = 75.0f;  // over it; and at the longest distance, with the third power
constexpr float kFollows = 20.0f;                     // share a second the point follows
constexpr float kGrows = 1.5f;                        // and the distance, when the way is free again
constexpr float kTeleport = 5000.0f;
constexpr float kOffTheWall = 0.0125f;
constexpr float kJumpHeight = 300.0f, kJumpHalf = 0.5f;
constexpr float kHardLanding = 500.0f, kDip = 0.07f, kDipSeconds = 1.2f, kDipDown = 0.2f;
constexpr float kLeadDown = 0.4f, kLeadUp = 0.25f, kLeadLeast = 50.0f, kLeadShareDown = 0.2f, kLeadShareUp = 0.25f;
constexpr float kGone = 10.0f, kFades = 35.0f;
constexpr float kWaterTurns = 5.0f;                   // over so much depth it changes sides
// Ours.
constexpr float kCrosses = 8.0f;    // share a second of the way through the water's surface
constexpr float kSaddle = 60.0f;    // how high a rider sits: the game takes it from the seat of each mount
constexpr float kPiece = 120.0f;    // a sweep looks for triangles piece by piece
constexpr float kClose = 0.02f;     // a ball this near to something touches it

/// How high over the seat a mount's camera looks, near and far away.
struct EyeHeight { float low, high; };
EyeHeight eye_height(Ride ride) {
    switch (ride) {
        case Ride::Griffon: case Ride::Skyscale: case Ride::Warclaw: return {10, 50};
        case Ride::Jackal: return {35, 75};
        case Ride::Beetle: return {30, 100};
        case Ride::Turtle: return {80, 80};
        default: return {20, 60};   // for the skiff that is ours: its camera is not in the archive's list
    }
}

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/// The distance of @p p to the triangle @p t (Ericson, Real-Time Collision Detection, 5.1.5).
float apart(const float p[3], const float* t) {
    float ab[3], ac[3], ap[3], q[3];
    for (int k = 0; k < 3; ++k) ab[k] = t[3 + k] - t[k], ac[k] = t[6 + k] - t[k], ap[k] = p[k] - t[k];
    const auto at = [&](float v, float w) {
        for (int k = 0; k < 3; ++k) q[k] = p[k] - (t[k] + ab[k] * v + ac[k] * w);
        return std::sqrt(dot(q, q));
    };
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return at(0, 0);
    float bp[3], cp[3];
    for (int k = 0; k < 3; ++k) bp[k] = p[k] - t[3 + k], cp[k] = p[k] - t[6 + k];
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return at(1, 0);
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return at(d1 - d3 > 0 ? d1 / (d1 - d3) : 0, 0);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return at(0, 1);
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return at(0, d2 - d6 > 0 ? d2 / (d2 - d6) : 0);
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        const float sum = (d4 - d3) + (d5 - d6), w = sum > 0 ? (d4 - d3) / sum : 0;
        return at(1 - w, w);
    }
    const float sum = va + vb + vc;
    return sum > 0 ? at(vb / sum, vc / sum) : at(0, 0);
}

float share(float rate, float dt) { return std::clamp(rate * dt, 0.0f, 1.0f); }

}  // namespace

float sweep_ball(const CollisionIndex& index, const float from[3], const float to[3], float radius) {
    float way[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const float length = std::sqrt(dot(way, way));
    if (!(length > 1e-4f)) return 1;
    for (float& w : way) w /= length;
    // Everything counts from `from`: a map is so wide that a float has only hundredths left there.
    const auto on = [&](float t, float out[3]) { for (int k = 0; k < 3; ++k) out[k] = way[k] * t; };
    static thread_local std::vector<uint32_t> found;
    float best = length;
    for (float start = 0; start < best; start += kPiece) {
        const float end = std::min(start + kPiece, length);
        float a[3], b[3], lo[3], hi[3];
        on(start, a), on(end, b);
        for (int k = 0; k < 3; ++k) lo[k] = from[k] + std::min(a[k], b[k]) - radius, hi[k] = from[k] + std::max(a[k], b[k]) + radius;
        index.triangles_in(lo, hi, found);
        for (const uint32_t i : found) {
            const float* map = index.triangle(i);
            float t[9];
            for (int k = 0; k < 9; ++k) t[k] = map[k] - from[k % 3];
            // The distance to a triangle first falls and then grows along a line, and by no more than the way itself:
            // a step of what is left can't go through it.
            float at = start, was = apart(a, t);
            const float room = start == 0 ? std::min(radius, was - kClose) : radius;
            for (int turn = 0; turn < 64 && at < std::min(best, end); ++turn) {
                if (was <= room + kClose) {
                    // Touching: only when it goes on towards it.
                    float next[3];
                    on(at + kClose, next);
                    if (apart(next, t) < was - kClose * 0.05f) best = at;
                    break;
                }
                at += was - room;
                float p[3];
                on(at, p);
                const float is = apart(p, t);
                if (is > was) break;   // past the nearest place
                was = is;
            }
        }
    }
    return std::clamp(best / length, 0.0f, 1.0f);
}

FollowRange follow_range(Ride ride) {
    if (ride == Ride::Foot) return {};
    FollowRange r;
    r.nearest = ride == Ride::Beetle ? 180.0f : 150.0f;
    r.farthest = 800;
    r.click = (r.farthest - r.nearest) * 0.1f;
    r.pitch = 70;
    return r;
}

FollowCamera::FollowCamera(const CollisionIndex* index, const WaterBody* water) : index_(index), water_(water) {}

void FollowCamera::wheel(float clicks) {
    if (clicks == 0 || !std::isfinite(clicks)) return;
    const FollowRange r = follow_range(ride_);
    if (first_) {
        if (clicks < 0) first_ = false, wanted_ = std::clamp(r.nearest - (clicks + 1) * r.click, r.nearest, r.farthest);
        return;
    }
    wanted_ = std::clamp(wanted_, r.nearest, r.farthest);
    if (clicks > 0 && wanted_ <= r.nearest + 0.5f) first_ = true;
    else wanted_ = std::clamp(wanted_ - clicks * r.click, r.nearest, r.farthest);
}

void FollowCamera::set_distance(float distance) {
    const FollowRange r = follow_range(ride_);
    first_ = distance < r.nearest;
    if (!first_) wanted_ = std::min(distance, r.farthest);
}

float FollowCamera::body_shows() const { return first_ ? 0.0f : std::clamp((now_ - kGone) / kFades, 0.0f, 1.0f); }

/// Keeps @p point two balls away from the water's surface, in the water or over it as @p in says.
void FollowCamera::water_side(float point[3], const float beside[3], bool in) const {
    if (!water_ || water_->empty()) return;
    const float room = 2 * kBall;
    if (in) {
        const float top = water_->surface(beside);
        if (top < beside[2]) point[2] = std::max(point[2], top + room);
        return;
    }
    const float top = water_->surface(point);
    if (top < WaterBody::kNone) point[2] = std::min(point[2], top - room);
}

void FollowCamera::step(const FollowBody& body, const float forward[3], double seconds) {
    const float dt = static_cast<float>(std::clamp(seconds, 0.0, 1.0));
    ride_ = body.ride;
    const FollowRange range = follow_range(ride_);
    const bool foot = ride_ == Ride::Foot;
    const BodySize size;
    if (!first_) wanted_ = std::clamp(wanted_, range.nearest, range.farthest);
    const float d = first_ ? kFirstPerson : wanted_;

    if (body.landed > kHardLanding && foot) dip_ = kDip * body.landed, dipAge_ = 0;
    dipAge_ += dt;

    // The point it looks at. `up` counts from the feet.
    const float base = foot ? std::max(kLow, kOfHeight * size.height) : kSaddle + eye_height(ride_).low;
    float up = base;
    float lead = 0;
    if (!first_) {
        const float far = d / range.farthest;
        float over;
        if (foot) over = kNearLift + kFarLift * far * far * far;
        else {
            const float zoom = (d - range.nearest) / (range.farthest - range.nearest);
            over = (eye_height(ride_).high - eye_height(ride_).low) * zoom * zoom;
        }
        up += over * (started_ ? part_ : 1.0f);
        const float limit = std::sin(range.pitch * 3.14159265f / 180.0f);
        const float pitch = std::asin(std::clamp(-forward[2], -limit, limit)) / (range.pitch * 3.14159265f / 180.0f);
        if (foot && pitch < -kLeadDown) {
            const float s = (-pitch - kLeadDown) / (1 - kLeadDown);
            lead = s * s * std::max(kLeadLeast, kLeadShareDown * d);
        } else if (foot && pitch > kLeadUp) {
            const float s = (pitch - kLeadUp) / (1 - kLeadUp);
            lead = -s * s * std::max(kLeadLeast, kLeadShareUp * d);
        }
        if (foot && body.height > 0 && body.height < kJumpHeight)
            up -= kJumpHalf * body.height * (1 - body.height / kJumpHeight);
    }
    if (dipAge_ < kDipSeconds) {
        const float t = dipAge_ / kDipSeconds;
        up -= dip_ * (t < kDipDown ? t / kDipDown : (1 - t) / (1 - kDipDown));
    }
    up = std::max(up, size.radius);

    const float flat = std::max(std::hypot(forward[0], forward[1]), 1e-4f);
    float want[3] = {body.feet[0] + forward[0] / flat * lead, body.feet[1] + forward[1] / flat * lead, body.feet[2] - up};
    // In the water or over it: the point decides, and changes sides softly.
    bool under = false;
    float aside = 0;
    if (water_ && !water_->empty() && !first_) {
        const float top = water_->contains(body.feet) ? water_->surface(body.feet) : water_->surface(want);
        if (top < WaterBody::kNone) {
            const float room = 2 * kBall, height = top - want[2];   // over the surface
            under = height < 0;
            const float side = std::clamp(height / kWaterTurns + 0.5f, 0.0f, 1.0f);
            if (std::fabs(height) < room) aside = top - (side * 2 - 1) * room - want[2];
        }
    }
    const float turns = share(kCrosses, dt);

    const float away = std::hypot(want[0] - look_[0], want[1] - look_[1], want[2] - look_[2]);
    const bool fresh = !started_ || body.moved || away > kTeleport;
    sink_ = fresh ? aside : sink_ + (aside - sink_) * turns;
    want[2] += sink_;
    if (fresh) {
        std::copy(want, want + 3, look_);
        eased_ = from_ >= 0 ? from_ : d;
        from_ = -1;
        part_ = 1;
        push_ = 0;
        started_ = true;
    } else {
        const float s = share(kFollows, dt);
        for (int k = 0; k < 3; ++k) look_[k] += (want[k] - look_[k]) * s;
        eased_ += (d - eased_) * s;
    }
    // From the middle of the body up, then to the side: that way it never gets behind something.
    if (index_ && !index_->empty()) {
        const float middle[3] = {body.feet[0], body.feet[1], body.feet[2] - (size.radius + size.gap)};
        float high[3] = {middle[0], middle[1], look_[2]};
        const float rise = sweep_ball(*index_, middle, high, kBall);
        high[2] = middle[2] + (high[2] - middle[2]) * rise;
        const float side[3] = {look_[0], look_[1], high[2]};
        const float part = sweep_ball(*index_, high, side, kBall);
        for (int k = 0; k < 3; ++k) look_[k] = high[k] + (side[k] - high[k]) * part;
    }

    // The eye: as far away as the wall behind lets it.
    part_ += (1 - part_) * share(kGrows, dt);
    if (part_ > 0.998f || first_) part_ = 1;
    now_ = eased_ * part_;
    for (int k = 0; k < 3; ++k) eye_[k] = look_[k] - forward[k] * now_;
    float dry[3] = {eye_[0], eye_[1], eye_[2]};
    if (!first_) water_side(dry, look_, under);
    push_ = fresh ? dry[2] - eye_[2] : push_ + (dry[2] - eye_[2] - push_) * turns;
    eye_[2] += push_;
    if (index_ && !index_->empty()) {
        const float part = sweep_ball(*index_, look_, eye_, kBall);
        if (part < 1) {
            const float whole = std::hypot(eye_[0] - look_[0], eye_[1] - look_[1], eye_[2] - look_[2]);
            const float left = std::max(whole * part - kOffTheWall, 0.0f) / std::max(whole, 1e-4f);
            for (int k = 0; k < 3; ++k) eye_[k] = look_[k] + (eye_[k] - look_[k]) * left;
            now_ = std::min(now_, whole * left);
            part_ = std::min(part_, now_ / std::max(eased_, 1e-4f));
        }
    }
}

}  // namespace castlemist::world
