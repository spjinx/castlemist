/// @file
/// @brief The movers of castlemist/world/mover.h.

#include "castlemist/world/mover.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {

namespace {

constexpr float kRadians = 0.017453293f;
constexpr float kStill = 0.01f;    // ours: less than this is no speed

float toward(float from, float to, float most) { return to > from ? std::min(to, from + most) : std::max(to, from - most); }
float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

}  // namespace

int StepClock::add(double seconds) {
    left_ += std::clamp(seconds, 0.0, kLongest);
    // A hair early counts: frames of 1/60 s add up to 0.0399999.
    const int due = static_cast<int>(std::floor(left_ / step_ + 1e-6));
    left_ = std::max(0.0, left_ - due * step_);
    return due;
}

// ---------------------------------------------------------------- on foot --

float jump_speed(float gravity, float height) { return std::sqrt(std::max(0.0f, 2.0f * gravity * height)); }

bool walkable(float normal_up) { return normal_up >= std::cos(kSteepest * kRadians) - 1e-4f; }

FootWish foot_wish(bool forward, bool back, bool left, bool right, float run_speed) {
    const int f = int(forward) - int(back), l = int(left) - int(right);
    FootWish w;
    if (!f && !l) return w;
    w.any = true;
    if (f > 0) w.angle = static_cast<float>(l) * kFootTwoKeys;
    else if (f < 0) w.angle = l ? static_cast<float>(l) * (180.0f - kFootTwoKeys) : 180.0f;
    else w.angle = static_cast<float>(l) * 90.0f;
    // Fixed in the program: under 60 degrees is forward, over 112.5 is backward.
    const float off = std::fabs(w.angle);
    w.speed = off < 60.0f ? run_speed : std::min(run_speed, off <= 112.5f ? kFootSideways : kFootBackward);
    return w;
}

void FootMover::step(const FootInput& in, Footing footing, const float normal[3]) {
    constexpr float dt = static_cast<float>(kFootStep);
    const float boost = std::max(1.0f, in.boost);
    const FootWish wish = foot_wish(in.forward, in.back, in.left, in.right, in.speed);
    const float a = wish.angle * kRadians, c = std::cos(a), s = std::sin(a);
    const float to[2] = {in.look[0] * c - in.look[1] * s, in.look[1] * c + in.look[0] * s};
    const float want = wish.any ? wish.speed * boost : 0.0f;

    // Fixed in the program: one rule for ground and air. Each step most of what is missing.
    const auto nearer = [&](const float way[3], int axes) {
        float gap[3] = {0, 0, 0};
        for (int k = 0; k < axes; ++k) gap[k] = way[k] * want - speed[k];
        const float missing = std::sqrt(dot(gap, gap));
        const float change = std::min(missing * kFootGap, kFootQuicker * boost * dt);
        for (int k = 0; k < axes; ++k) speed[k] = missing <= kStill ? way[k] * want : speed[k] + gap[k] * change / missing;
    };

    float along[3] = {to[0], to[1], 0.0f};
    if (footing == Footing::Ground) {
        // The speed counts along the slope: uphill it covers less of the map.
        along[2] = -(normal[0] * to[0] + normal[1] * to[1]) / std::max(normal[2], 0.05f);
        const float l = std::sqrt(dot(along, along));
        for (float& v : along) v /= l;
        const float into = dot(speed, normal);   // what points into it or off it is gone
        for (int k = 0; k < 3; ++k) speed[k] -= into * normal[k];
        nearer(along, 3);
        for (int k = 0; k < 3; ++k) moved[k] = speed[k] * dt;
        return;
    }

    nearer(along, 2);
    moved[0] = speed[0] * dt;
    moved[1] = speed[1] * dt;
    // The middle of the speeds before and after is exact until the fall is at its fastest.
    const float pull = footing == Footing::Edge ? kGravity * kFootEdgePull : kGravity;
    const float before = speed[2], after = before - pull * dt;
    if (after >= -kFastestFall) {
        moved[2] = 0.5f * (before + after) * dt;
        speed[2] = after;
    } else {
        const float until = std::max(0.0f, (before + kFastestFall) / pull);
        moved[2] = 0.5f * (before - kFastestFall) * until - kFastestFall * (dt - until);
        speed[2] = -kFastestFall;
    }
}

// ----------------------------------------------------------------- mounts --

float MountCurve::at(float share) const {
    const float s = share - shiftX;
    float r = 0.0f;
    switch (kind) {
    case 1: r = 1.0f / (1.0f + std::exp((6.0f - 12.0f * s) * steepness)); break;
    case 3: r = std::pow(s, steepness); break;
    case 5: r = std::exp(-(s - 0.5f) * (s - 0.5f) / (0.05f * steepness)); break;
    default: r = s; break;
    }
    return r * scale + shiftY;
}

bool MountMover::holds(const MountCondition& c, const MountInput& in) const {
    bool is = false;
    switch (c.kind) {
    case MountCondition::Place: is = c.place == static_cast<uint32_t>(in.place); break;
    case MountCondition::Walking: is = in.walk; break;
    case MountCondition::Depth: is = in.depth > 0.0f && in.depth >= c.depth; break;
    case MountCondition::Mastery: is = masteries_; break;
    case MountCondition::Modifier:
        is = std::any_of(worn_.begin(), worn_.end(), [&c](const MountModifier* m) { return m->name == c.modifier; });
        break;
    case MountCondition::And:
        is = !c.of.empty() && std::all_of(c.of.begin(), c.of.end(), [&](const MountCondition& k) { return holds(k, in); });
        break;
    case MountCondition::Or:
        is = std::any_of(c.of.begin(), c.of.end(), [&](const MountCondition& k) { return holds(k, in); });
        break;
    default: break;
    }
    return is != c.negated;
}

MountMover::MountMover(std::shared_ptr<const MountPackage> package) : package_(std::move(package)) {
    if (!package_) package_ = std::make_shared<const MountPackage>();
    pick({});
    ranges();
    evaluate();
    ranges();
}

float MountMover::value(int id) const {
    const Now& n = now_[static_cast<size_t>(id)];
    const float bare = n.curves && n.weight > 1e-4f ? n.sum / n.weight : n.r.value;
    return std::clamp((bare + n.added) * n.before, n.r.low, std::max(n.r.low, n.r.top)) * n.after;
}

MountRange MountMover::range(int id) const {
    MountRange r = now_[static_cast<size_t>(id)].r;
    r.value = value(id);
    return r;
}

bool MountMover::wears(std::string_view name) const {
    return std::any_of(modifiers_->begin(), modifiers_->end(), [name](const MountModifier& m) { return m.name == name; }) ||
           std::any_of(worn_.begin(), worn_.end(), [name](const MountModifier* m) { return m->name == name; });
}

void MountMover::pick(const MountInput& in) {
    const MountSettings* settings = &package_->settings;
    const std::vector<MountModifier>* modifiers = &package_->always;
    for (const MountVariant& v : package_->variants) {
        if (!std::all_of(v.when.begin(), v.when.end(), [&](const MountCondition& c) { return holds(c, in); })) continue;
        settings = &v.settings;
        modifiers = &v.modifiers;
        break;
    }
    modifiers_ = modifiers;
    if (settings == settings_) return;
    settings_ = settings;
    // The speeds of now stay; every other value is the new settings'.
    for (int id = 0; id < param::kCount; ++id) {
        const MountRange& s = (*settings)[id];
        Now& n = now(id);
        n.r = s;
        n.plainLow = s.low;
        n.plainTop = s.top;
    }
}

void MountMover::evaluate() {
    for (Now& n : now_) {
        n.sum = n.weight = 0.0f;
        n.curves = n.alone = false;
        n.before = n.after = 1.0f;
    }
    // The curve's result for the input as it is now; false = the curve says nothing.
    const auto result = [this](const MountCurve& c, float& out) {
        const Now& in = now(c.input);
        const float low = c.plainRange ? in.plainLow : in.r.low, top = c.plainRange ? in.plainTop : in.r.top;
        if (top - low < 1e-4f) return false;
        const float share = (std::clamp(in.r.value, low, top) - low) / (top - low);
        if (share < c.from || share > c.to) return false;
        out = c.at(share);
        return std::isfinite(out);
    };
    const auto apply = [&](const MountModifier& m) {
        for (const MountCurve& c : m.sets) {
            float r = 0.0f;
            if (!result(c, r)) continue;
            Now& n = now(c.output);
            if (c.weight > 0.0f && n.alone) continue;
            if (c.weight < 0.0f) {   // it counts alone
                n.sum = n.weight = 0.0f;
                n.alone = true;
            }
            n.sum += (n.r.low + (n.r.top - n.r.low) * r) * std::fabs(c.weight);
            n.weight += std::fabs(c.weight);
            n.curves = true;
        }
        for (const MountCurve& c : m.multiplies) {
            float r = 0.0f;
            if (result(c, r)) now(c.output).after *= r;
        }
        for (const MountFactor& f : m.factors) (f.beforeCut ? now(f.param).before : now(f.param).after) *= f.factor;
    };
    for (const MountModifier& m : *modifiers_) apply(m);
    for (const MountModifier* m : worn_) apply(*m);
}

// The ranges that hang on another parameter (0x141441800).
void MountMover::ranges() {
    using namespace param;
    const auto top = [this](std::initializer_list<int> ids, float t) {
        for (const int id : ids) {
            now(id).r.low = 0.0f;
            now(id).r.top = t;
        }
    };
    top({kSpeed, kSpeedAsked}, value(kTopSpeed));
    top({kForward, kAskForward}, value(kForwardTop));
    top({kBack, kAskBack}, value(kBackTop));
    top({kSide, kLeft, kRight, kAskLeft, kAskRight}, value(kSideTop));
    top({kUp}, value(kUpTop));
    top({kDown}, value(kDownTop));
    top({kVertical}, std::max(value(kUpTop), value(kDownTop)));
    top({kTurnAny, kTurnLeft, kTurnRight}, value(kTurnTop));
    top({kPitchUp}, value(kPitchUpTop));
    top({kPitchDown}, value(kPitchDownTop));
}

bool MountMover::jump() {
    const float v = jump_speed(value(param::kPull), value(param::kJumpHeight));
    if (!(v > 0.0f)) return false;
    up_ = v;
    return true;
}

void MountMover::step(const MountInput& in, float dt) {
    using namespace param;
    const auto part = [](float v) { return std::max(0.0f, v); };
    pick(in);
    const auto key = [this](int id, float v) {
        now(id).added = std::clamp(v, 0.0f, 1.0f);
        now(id).r.low = 0.0f;
        now(id).r.top = 1.0f;
    };
    key(kKeyForward, in.forward);
    key(kKeyBack, in.back);
    key(kKeyLeft, in.left);
    key(kKeyRight, in.right);
    key(kKeyTurnLeft, in.turnLeft);
    key(kKeyTurnRight, in.turnRight);
    key(kKeyTurn, std::max(in.turnLeft, in.turnRight));
    // These two are inputs of curves, so they are the value itself.
    const float held = float(in.forward > 0) + float(in.back > 0) + float(in.left > 0) + float(in.right > 0);
    now(kKeys).r = {0.0f, 1.0f, held};
    now(kWalk).r = {0.0f, 1.0f, in.walk ? 1.0f : 0.0f};
    const bool ground = in.place == MountPlace::Ground || in.carried;
    const float tilt = ground ? in.slope : nose_;
    now(kPitchUp).r.value = part(tilt);
    now(kPitchDown).r.value = part(-tilt);
    now(kRise).r.value = in.rise;
    now(kDepth).r.value = in.depth;
    now(kSlip).r = {0.0f, 180.0f, std::hypot(ahead_, aside_) > 1.0f ? std::fabs(std::atan2(aside_, ahead_)) / kRadians : 0.0f};
    evaluate();

    // Turning.
    const float asked = value(kTurnTop) * (value(kKeyTurnLeft) - value(kKeyTurnRight));
    turn_ = toward(turn_, asked, value(asked != 0.0f ? kTurnQuicker : kTurnSlower) * dt);
    if (in.slides && turn_ != 0.0f) {
        const float a = turn_ * dt * kRadians, c = std::cos(a), s = std::sin(a), before = ahead_;
        ahead_ = before * c + aside_ * s;
        aside_ = aside_ * c - before * s;
        if (before > 0.0f && before >= value(kKept)) ahead_ = std::max(ahead_, before);
    }
    // One that flies looks up and down, and its own "forward" and "up" turn with it.
    const bool flies = !ground && value(kPitchControl) > 0.5f;
    const float wasAlong = ahead_ * std::cos(nose_ * kRadians) + up_ * std::sin(nose_ * kRadians);
    nose_ = flies ? toward(nose_, std::clamp(in.nose, -value(kPitchDownTop), value(kPitchUpTop)), value(kTurnTop) * dt) : 0.0f;
    const float nc = std::cos(nose_ * kRadians), ns = std::sin(nose_ * kRadians);
    if (flies) {
        const float flat = ahead_;
        ahead_ = flat * nc + up_ * ns;
        up_ = up_ * nc - flat * ns;
        if (in.slides && wasAlong >= value(kKept)) ahead_ = std::max(ahead_, wasAlong);   // as in any turn
    }

    const float had = ahead_;

    // Speeding up. Two opposite keys cancel out.
    const float forward = value(kKeyForward), back = value(kKeyBack), left = value(kKeyLeft), right = value(kKeyRight);
    const float quick = value(kQuickerForward), quickBack = value(kQuickerBack), quickSide = value(kQuickerSide);
    const float push[2] = {forward * quick - back * quickBack, (left - right) * quickSide};
    const float forces = dt / 0.04f;
    float ahead = ahead_ + push[0] * dt + in.force[0] * forces;
    float aside = aside_ + push[1] * dt + in.force[1] * forces;
    const float stop = value(kStopping) * dt;
    const float asks[4] = {forward * quick, back * quickBack, left * quickSide, right * quickSide};
    for (int k = 0; k < 4; ++k) ask_[k] = asks[k] > 0.0f ? ask_[k] + asks[k] * dt : part(ask_[k] - stop);

    // Friction. How far a slope pulls a mount down or slows its climb is not worked out: ours does neither.
    const float gravity = value(kPull);
    const bool loose = !ground || (package_->flags & 4);
    const float rub = (loose ? value(kAirFriction) : gravity * std::cos(in.slope * kRadians)) * dt;
    if (rub > 0.0f) {
        // "Forward" is here the way the keys push (0x141439bf0): "backward" friction brakes what goes against them.
        const float pushes = std::hypot(push[0], push[1]);
        const float to[2] = {pushes > 1e-6f ? push[0] / pushes : 1.0f, pushes > 1e-6f ? push[1] / pushes : 0.0f};
        float with = ahead * to[0] + aside * to[1], across = aside * to[0] - ahead * to[1];
        with = toward(with, 0.0f, rub * value(with > 0.0f ? kFrictionForward : kFrictionBack));
        across = toward(across, 0.0f, rub * value(kFrictionSide));
        ahead = with * to[0] - across * to[1];
        aside = with * to[1] + across * to[0];
    }
    // Some have a speed the keys can't push them over, though they may be faster (0x1414440e0).
    if (const float limit = value(kPushTop); value(kPushLimited) > 0.5f && ahead > limit)
        ahead = ahead_ <= limit ? limit : std::max(limit, ahead - asks[0] * dt);
    const float forwardTop = value(kForwardTop), backTop = value(kBackTop), sideTop = value(kSideTop);
    const bool pushed = (asks[0] > 0.0f && forwardTop > 0.0f) || (asks[1] > 0.0f && backTop > 0.0f) ||
                        (asks[2] + asks[3] > 0.0f && sideTop > 0.0f);
    if (!pushed) {
        ahead = toward(ahead, 0.0f, stop);
        aside = toward(aside, 0.0f, stop);
    }

    // The limits. A fast one keeps the speed it has (0x1414440e0), and so does one a thrust took over them.
    const float most = std::max({forwardTop, allowed_, had >= value(kKept) ? std::min(had, now(kForwardTop).r.top) : 0.0f});
    ahead = std::clamp(ahead, -backTop, most);
    aside = std::clamp(aside, -std::max(sideTop, allowed_), std::max(sideTop, allowed_));
    const float limits[4] = {forwardTop, backTop, sideTop, sideTop};
    for (int k = 0; k < 4; ++k) ask_[k] = std::min(ask_[k], limits[k]);
    if (in.most > 0.0f) ahead = std::clamp(ahead, -in.most, in.most);
    if (ground) {
        up_ = 0.0f;
    } else {
        up_ -= gravity * nc * (flies ? value(kPullAcross) : 1.0f) * dt;
        up_ += in.force[2] * forces;
        ahead -= gravity * ns * value(kPullAlong) * dt;
        if (rub > 0.0f) up_ = toward(up_, 0.0f, rub * value(up_ > 0.0f ? kFrictionUp : kFrictionDown));
        if (!flies) {
            up_ = std::clamp(up_, -std::min(value(kDownTop), value(kFallTop)), value(kUpTop));
        } else {
            // What it sinks: no faster than its fastest fall, or than its own way down the nose.
            up_ = std::clamp(up_, -value(kDownTop), value(kUpTop));
            ahead = std::clamp(ahead, -backTop, most);
            const float down = -(ahead * ns + up_ * nc), fall = std::max(value(kFallTop), ahead >= value(kKept) ? -ahead * ns : 0.0f);
            if (down > fall) up_ += (down - fall) / std::max(nc, 0.1f);
        }
    }
    const float all = std::sqrt(ahead * ahead + aside * aside + up_ * up_), top = std::max(value(kTopSpeed), allowed_);
    if (all > top && all > 0.0f) {
        ahead *= top / all;
        aside *= top / all;
        up_ *= top / all;
    }
    if (allowed_ > 0.0f) {
        // It shrinks with the friction, however hard the keys push. Ours: on the ground as quickly as it stops.
        allowed_ -= ground ? value(kStopping) * dt : rub * value(kFrictionForward);
        allowed_ = std::min(allowed_, std::hypot(ahead, aside));
        if (allowed_ <= forwardTop) allowed_ = 0.0f;
    }
    ahead_ = ahead;
    aside_ = aside;

    const auto set = [this](int id, float v) { now(id).r.value = v; };
    set(kSpeed, std::hypot(ahead_, aside_));
    set(kSpeedAsked, std::hypot(ask_[0] - ask_[1], ask_[2] - ask_[3]));
    set(kForward, part(ahead_));
    set(kBack, part(-ahead_));
    set(kSide, std::fabs(aside_));
    set(kLeft, part(aside_));
    set(kRight, part(-aside_));
    set(kVertical, std::fabs(up_));
    set(kUp, part(up_));
    set(kDown, part(-up_));
    set(kTurnAny, std::fabs(turn_));
    set(kTurnLeft, part(turn_));
    set(kTurnRight, part(-turn_));
    for (int k = 0; k < 4; ++k) set(kAskForward + k, ask_[k]);
    ranges();
    if (flies) {   // back to level
        const float along = ahead_;
        ahead_ = along * nc - up_ * ns;
        up_ = up_ * nc + along * ns;
    }
}

MountNumbers mount_numbers(const std::shared_ptr<const MountPackage>& package) {
    constexpr float dt = static_cast<float>(MountMover::kStep);
    constexpr int kLong = 30 * 240;   // 30 s: long after the slowest one is at its top
    MountNumbers n;
    const auto top = [&](MountInput in, MountMover& m) {
        for (int i = 0; i < kLong; ++i) m.step(in, dt);
        return std::fabs(m.forward());
    };
    MountInput run, back, walk;
    run.forward = walk.forward = 1.0f;
    back.back = 1.0f;
    walk.walk = true;
    MountMover still(package), runs(package), backs(package), walks(package);
    n.turnStanding = still.value(param::kTurnTop);
    if (still.jump()) n.jump = still.up() * still.up() / (2.0f * still.value(param::kPull));
    n.forward = top(run, runs);
    n.turnRunning = runs.value(param::kTurnTop);
    n.back = top(back, backs);
    n.walk = top(walk, walks);
    MountMover again(package);
    int steps = 0;
    while (steps < kLong && again.forward() < 0.99f * n.forward) {
        again.step(run, dt);
        ++steps;
    }
    n.seconds = static_cast<float>(steps) * dt;
    for (steps = 0; steps < kLong && runs.forward() > 0.0f; ++steps) {
        runs.step({}, dt);
        n.stopWay += runs.forward() * dt;
    }
    n.stopSeconds = static_cast<float>(steps) * dt;
    return n;
}

}  // namespace castlemist::world
