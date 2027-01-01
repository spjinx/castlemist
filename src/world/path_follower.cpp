/// @file
/// @brief PathFollower (castlemist/world/path_follower.h).

#include "castlemist/world/path_follower.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {

namespace {

constexpr float kStep = static_cast<float>(kFootStep);
constexpr float kDegrees = 57.29578f;
// Ours, all of these.
constexpr float kPiece = 8.0f;         // the ground is looked at this often along the way
constexpr float kNear = 0.01f;         // this near to a point it is there
constexpr float kDeepest = 1e6f;       // how far down ground is looked for
constexpr float kEvens = 20.0f;        // share a second of a stair's edge that the picture still has to follow
constexpr float kMark = 48.0f;         // a corner of the line on the map each so many inches
constexpr float kLost = 1.0f;          // seconds over no ground
constexpr int kStill = 10;             // steps on ground too steep to stand on, without sliding down
constexpr float kMiddle = 60.0f;       // walls are felt at no more than this over the feet: branches are no walls

float turned(float a) { return a - 360.0f * std::round(a / 360.0f); }
float apart(const float a[3], const PathPoint& b) { return std::hypot(b[0] - a[0], b[1] - a[1]); }

}  // namespace

const char* path_trouble_words(PathTrouble trouble) {
    switch (trouble) {
    case PathTrouble::NoGround: return "there is no ground";
    case PathTrouble::Wall: return "a wall is in the way";
    case PathTrouble::Steep: return "it is too steep";
    case PathTrouble::Height: return "the point is over or under the ground it comes to";
    default: return "";
    }
}

std::optional<PathFollower::Floor> PathFollower::floor(float x, float y, float from) const {
    if (!index_) return std::nullopt;
    const float eye[3] = {x, y, from}, down[3] = {0, 0, 1};
    const auto hit = index_->raycast(eye, down, kDeepest);
    Floor f;
    f.z = from + kDeepest;
    if (hit) {
        f.z = hit->point[2];
        std::copy(hit->normal, hit->normal + 3, f.normal);
        f.holds = -f.normal[2] >= std::cos(kOthersSteepest / kDegrees);
    }
    if (water_ && !water_->empty()) {
        const float p[3] = {x, y, f.z};
        const float top = water_->surface(p);
        if (top < WaterBody::kNone && f.z - top > kWades) {
            f = {};
            f.z = top + kFloatsHigh;
            f.water = true;
            return f;
        }
    }
    return hit ? std::optional(f) : std::nullopt;
}

/// Onto the ground of a point. False when that is not there: then it is at the height of the point.
bool PathFollower::put(const PathPoint& p, Body& b) const {
    b = {};
    std::copy(p.begin(), p.end(), b.at);
    b.held = p[2];
    const auto f = floor(p[0], p[1], p[2] - rules_.step - 1);
    if (!f || (!f->water && std::fabs(f->z - p[2]) > kLooksForGround)) return false;
    b.at[2] = b.held = f->z;
    b.swims = f->water;
    std::copy(f->normal, f->normal + 3, b.normal);
    return true;
}

/// @p way inches on towards @p to. @p jolt gets what stairs moved it up or down at once.
PathTrouble PathFollower::along(Body& b, const PathPoint& to, float way, float* jolt) const {
    while (way > 1e-4f) {
        const float left = apart(b.at, to);
        if (left <= kNear) break;
        const float d[3] = {(to[0] - b.at[0]) / left, (to[1] - b.at[1]) / left, 0};
        // The speed counts along the ground.
        const float grade = b.air || b.swims || b.normal[2] > -0.1f ? 0.0f : -(b.normal[0] * d[0] + b.normal[1] * d[1]) / b.normal[2];
        const float longer = std::sqrt(1 + grade * grade), piece = std::min({kPiece, left, way / longer});
        const bool last = piece >= left;
        const float x = last ? to[0] : b.at[0] + d[0] * piece, y = last ? to[1] : b.at[1] + d[1] * piece;

        const float low = rules_.step + 1, middle = std::max(low, std::min(rules_.height / 2, kMiddle));
        for (const float high : {low, middle}) {
            const float from[3] = {b.at[0], b.at[1], b.at[2] - high};
            if (index_->raycast(from, d, piece + kNear)) return PathTrouble::Wall;
        }
        const auto f = floor(x, y, b.at[2] - low);
        if (!f && !b.air) return PathTrouble::NoGround;
        if (!b.air) {
            const float sinks = f->z - b.at[2];   // up is -z
            if (!f->holds && sinks < 0 && b.held - f->z > rules_.step) return PathTrouble::Steep;
            if (sinks > rules_.step || (!f->holds && sinks > 0)) {
                b.air = true;
                b.fall = 0;
                b.still = 0;
                if (b.landed >= kSameFall) b.top = b.at[2], b.falls = false;
                b.normal[0] = b.normal[1] = 0, b.normal[2] = -1;
            } else {
                if (jolt && !b.swims && !f->water) *jolt += b.at[2] + grade * piece - f->z;
                b.at[2] = f->z;
                b.swims = f->water;
                std::copy(f->normal, f->normal + 3, b.normal);
                if (f->holds) b.held = f->z;
            }
        }
        b.at[0] = x, b.at[1] = y;
        way -= piece * longer;
    }
    return PathTrouble::None;
}

PathTrouble PathFollower::drop(Body& b, float dt, PathStep* out) const {
    if (!b.air) {
        b.landed += dt;
        return PathTrouble::None;
    }
    const float was = b.fall, from = b.at[2];
    b.fall = std::min(was + kGravity * dt, kFastestFall);
    b.at[2] += (was + b.fall) / 2 * dt;
    const auto f = floor(b.at[0], b.at[1], from - rules_.step - 1);
    b.over = f ? 0.0f : b.over + dt;
    if (b.over > kLost) return PathTrouble::NoGround;
    const bool down = f && b.at[2] >= f->z;
    // On the ground within the step: only as fast as it was there.
    const float fast = down ? std::sqrt(was * was + 2 * kGravity * std::max(f->z - from, 0.0f)) : b.fall;
    b.falls = b.falls || std::min(fast, b.fall) >= kFallCounts;
    if (!down) return PathTrouble::None;
    b.at[2] = f->z;
    if (f->holds) {
        if (out && b.falls) out->landed = !f->water, out->fell = f->z - b.top;
        b.air = false;
        b.swims = f->water;
        b.fall = 0;
        b.landed = 0;
        b.held = f->z;
        std::copy(f->normal, f->normal + 3, b.normal);
        return PathTrouble::None;
    }
    // Too steep to stand on: it goes down along it, no faster than the ground does.
    b.fall = std::clamp((b.at[2] - from) / dt, 0.0f, b.fall);
    b.still = b.at[2] - from < 0.05f ? b.still + 1 : 0;
    return b.still > kStill ? PathTrouble::Steep : PathTrouble::None;
}

/// It is over or under that point, on ground.
bool PathFollower::there(const Body& b, const PathPoint& to) const { return !b.air && apart(b.at, to) <= kNear; }

/// Walks to @p to in thought.
PathTrouble PathFollower::leg(Body& b, const PathPoint& to, std::vector<PathPoint>* trail) const {
    const float way = std::max(rules_.speed, 1.0f) * kStep;
    const auto most = static_cast<size_t>(apart(b.at, to) * 8 / way) + 5000;
    PathPoint mark{b.at[0], b.at[1], b.at[2]};
    for (size_t i = 0; i < most; ++i) {
        PathTrouble why = along(b, to, way, nullptr);
        if (why == PathTrouble::None) why = drop(b, kStep, nullptr);
        if (why != PathTrouble::None) return why;
        const bool done = there(b, to);
        const PathPoint at{b.at[0], b.at[1], b.at[2]};
        const float far = std::hypot(at[0] - mark[0], at[1] - mark[1], at[2] - mark[2]);
        if (trail && far > 0 && (done || far >= kMark || (b.air && far >= kMark / 4))) trail->push_back(mark = at);
        if (!done) continue;
        // A point set on the bottom of deep water is reached on its surface.
        const bool over = b.swims && b.at[2] < to[2];
        return over || std::fabs(b.at[2] - to[2]) <= rules_.step ? PathTrouble::None : PathTrouble::Height;
    }
    return PathTrouble::Wall;
}

void PathFollower::plan() {
    way_ = Way::Stands;
    reach_ = 0;
    length_ = 0;
    trail_.clear();
    problems_.clear();
    if (points_.empty()) return;
    Body b;
    if (!put(points_[0], b)) {
        const PathPoint& p = points_[0];
        problems_.push_back({0, floor(p[0], p[1], p[2] - rules_.step - 1) ? PathTrouble::Height : PathTrouble::NoGround, false});
        return;
    }
    reach_ = 1;
    trail_.push_back({b.at[0], b.at[1], b.at[2]});
    for (; reach_ < points_.size(); ++reach_) {
        const size_t kept = trail_.size();
        const PathTrouble why = leg(b, points_[reach_], &trail_);
        if (why == PathTrouble::None) continue;
        trail_.resize(kept);
        problems_.push_back({reach_, why, false});
        break;
    }
    if (reach_ >= 2) {
        way_ = Way::Again;
        const Body end = b;
        if (rules_.end == PathEnd::Round && reach_ > 2 && problems_.empty()) {
            const size_t kept = trail_.size();
            const PathTrouble why = leg(b, points_[0], &trail_);
            if (why == PathTrouble::None) way_ = Way::Round;
            else trail_.resize(kept), problems_.push_back({0, why, false}), b = end;
        }
        if (way_ != Way::Round) {
            way_ = Way::Back;
            for (size_t i = reach_ - 1; i-- > 0;) {
                const PathTrouble why = leg(b, points_[i], nullptr);
                if (why == PathTrouble::None) continue;
                way_ = Way::Again;
                problems_.push_back({i, why, true});
                break;
            }
        }
    }
    for (size_t i = 1; i < trail_.size(); ++i)
        length_ += std::hypot(trail_[i][0] - trail_[i - 1][0], trail_[i][1] - trail_[i - 1][1], trail_[i][2] - trail_[i - 1][2]);
}

/// Onto the path anew. @p stay: it may walk there from where it is.
void PathFollower::begin(bool stay) {
    stuck_ = false;
    back_ = false;
    rest_ = 0;
    phase_ = Phase::Goes;
    target_ = 1;
    if (points_.empty()) {
        begun_ = false;
        return;
    }
    if (stay && begun_ && !body_.air && std::hypot(points_[0][0] - body_.at[0], points_[0][1] - body_.at[1], points_[0][2] - body_.at[2]) <= kJumpsToPath) {
        target_ = 0;
        return;
    }
    put(points_[0], body_);
    if (points_.size() > 1) heading_ = std::atan2(points_[1][1] - points_[0][1], points_[1][0] - points_[0][0]) * kDegrees;
    headed_ = heading_;
    turned_ = jolt_ = 0;
    std::copy(body_.at, body_.at + 3, before_);
    begun_ = true;
}

void PathFollower::set(std::vector<PathPoint> points, const PathRules& rules) {
    const bool longer = begun_ && !points_.empty() && points.size() >= points_.size() && std::equal(points_.begin(), points_.end(), points.begin());
    const bool stood = way_ == Way::Stands, was_back = back_;
    points_ = std::move(points);
    rules_ = rules;
    plan();
    if (!longer || stood || stuck_ || target_ >= reach_) return begin(!stood);
    if (was_back && way_ != Way::Back) back_ = false, target_ = way_ == Way::Round ? (target_ + 1) % reach_ : std::min(target_ + 1, reach_ - 1);
}

void PathFollower::look_again() {
    plan();
    if (stuck_ || target_ >= reach_) begin(false);
}

/// It is at its point: which one is next.
void PathFollower::next() {
    const size_t last = reach_ - 1;
    if (way_ == Way::Round) {
        target_ = (target_ + 1) % reach_;
        return;
    }
    if (way_ == Way::Again && target_ == last) {
        if (phase_ != Phase::Rests) phase_ = Phase::Rests, rest_ = rules_.rest;
        else begin(false);
        return;
    }
    const bool ends = target_ == (back_ ? size_t{0} : last);
    if (ends) back_ = !back_;
    target_ = back_ ? target_ - 1 : target_ + 1;
    if (ends) phase_ = Phase::Rests, rest_ = rules_.rest;
}

void PathFollower::one(PathStep& out) {
    std::copy(body_.at, body_.at + 3, before_);
    before_[2] += jolt_;
    jolt_ *= std::exp(-kEvens * kStep);
    headed_ = heading_;
    turned_ = 0;
    if (way_ == Way::Stands || stuck_) return;
    if (phase_ == Phase::Rests) {
        body_.landed += kStep;
        rest_ -= kStep;
        if (rest_ > 0) return;
        if (way_ == Way::Again) return next();
        phase_ = Phase::Turns;
    }
    const PathPoint& to = points_[target_];
    if (apart(body_.at, to) > kNear) {   // an even rate, the short way round, no soft start or end
        const float left = turned(std::atan2(to[1] - body_.at[1], to[0] - body_.at[0]) * kDegrees - heading_);
        const float by = std::clamp(left, -rules_.turn * kStep, rules_.turn * kStep);
        heading_ += by;
        turned_ = by / kStep;
        if (phase_ == Phase::Turns && std::fabs(left - by) > 0.01f) return;
    }
    phase_ = Phase::Goes;
    PathTrouble why = along(body_, to, rules_.speed * kStep, &jolt_);
    if (why == PathTrouble::None) why = drop(body_, kStep, &out);
    jolt_ = body_.air || body_.swims ? 0.0f : std::clamp(jolt_, -rules_.step, rules_.step);
    if (why != PathTrouble::None) stuck_ = true;   // the ground is another than when it set out: look_again()
    else if (there(body_, to)) next();
}

PathStep PathFollower::step(double seconds) {
    PathStep out;
    if (!begun_) return out;
    for (int due = clock_.add(seconds); due > 0; --due) one(out);
    return out;
}

PathNow PathFollower::now() const {
    PathNow n;
    const float part = clock_.part();
    const float to[3] = {body_.at[0], body_.at[1], body_.at[2] + jolt_};
    for (int k = 0; k < 3; ++k) n.feet[k] = before_[k] + (to[k] - before_[k]) * part;
    n.heading = turned(headed_ + (heading_ - headed_) * part);
    n.turn = turned_;
    n.down = body_.air ? body_.fall : 0.0f;
    n.swims = body_.swims;
    std::copy(body_.normal, body_.normal + 3, n.normal);
    // Only a real fall counts as one: over a small drop it goes on as it was.
    n.grounded = !(body_.air && body_.fall >= kFallCounts);
    const bool goes = way_ != Way::Stands && !stuck_ && phase_ == Phase::Goes;
    if (goes) n.speed = rules_.speed;
    if (!n.grounded) n.doing = PathDoing::Falls;
    else if (n.swims) n.doing = goes ? PathDoing::Swims : PathDoing::Floats;
    else if (goes) n.doing = PathDoing::Goes;
    else if (phase_ == Phase::Turns) n.doing = PathDoing::Turns;
    return n;
}

}  // namespace castlemist::world
