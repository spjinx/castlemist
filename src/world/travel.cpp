/// @file
/// @brief The traveler of castlemist/world/travel.h.
///
/// Every 0.04 s, the step of the game's movers: a mount's move looks at the keys and says which
/// modifiers are on, how it is pushed and which way the nose goes (act_*). Then the mover runs in
/// ten short steps, and MapWalker takes the way it asks for along the ground and off the walls.

#include "castlemist/world/travel.h"

#include "travel_numbers.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace castlemist::world {

namespace {

constexpr float kStep = static_cast<float>(kFootStep);
constexpr int kPieces = 10;            // ours: steps of the mover in one of these
constexpr float kRadians = 0.017453293f;
constexpr float kForever = 1e9f, kHair = 1e-3f;

/// -180..180
float turned(float degrees) { return std::remainder(degrees, 360.0f); }
float close_to(float from, float to, float rate) { return from + (to - from) * std::min(1.0f, rate * kStep); }
float direction(const float look[2]) { return std::atan2(look[1], look[0]) / kRadians; }

}  // namespace

const char* ride_name(Ride ride) {
    static constexpr const char* kNames[kRides] = {"On foot", "Raptor", "Springer", "Skimmer", "Jackal", "Griffon",
                                                   "Roller beetle", "Warclaw", "Skyscale", "Siege turtle", "Skiff"};
    return kNames[std::min(static_cast<int>(ride), kRides - 1)];
}

const char* doing_name(Doing doing) {
    static constexpr const char* kNames[] = {"standing", "moving", "jumping", "falling", "swimming", "gliding", "leaping",
                                             "charging", "high jump", "hovering", "diving", "blinking", "flying", "flapping",
                                             "swooping", "drifting", "boosting", "dodging", "pouncing", "climbing", "dashing"};
    return kNames[static_cast<size_t>(doing)];
}

struct Traveler::State {
    State(const CollisionIndex* index, const WaterBody* water) : walker(index) { walker.water(water); }

    MapWalker walker;
    std::shared_ptr<const TravelKit> kit;
    StepClock clock{kFootStep};

    // The keys of this step. A press waits here until a step has seen it.
    TravelInput in;
    bool jumpPressed = false, downPressed = false, movePressed = false;

    Ride ride = Ride::Foot;
    Doing doing = Doing::Standing;
    std::unique_ptr<MountMover> mover;
    MountPlace place = MountPlace::Ground;
    float heading = 0, headingBefore = 0;
    float lift = 0, liftBefore = 0;      // a skimmer floats this far over what carries it
    float speed = 0, up = 0;
    bool grounded = false;               // the ground carries it, or it climbs a step
    float slope = 0;                     // degrees, along the way it goes
    float left = 0;                      // the height it left the ground at

    // Gliding.
    bool glides = false;
    float glide = 0;
    GliderWind wind;

    // A move in progress: where in it, since when, and what it asks for in this step.
    int phase = 0;
    float t = 0;
    int second = 0;                      // a move beside the first
    float t2 = 0;
    bool wall = false;
    float side[3] = {0, 0, 0};
    float force[3] = {0, 0, 0};
    bool ownForward = false;             // it goes on without the key
    float noseAsked = 0;
    bool leaves = false;                 // off the ground in this step
    bool under = false;                  // the skimmer is under water
    bool deep = false;                   // the turtle is in deep water
    uint32_t shakes = 0;                 // of the view, by the turtle
    float used = 0;                      // energy when it began to charge
    float base = 0;                      // height the skyscale's limit counts from
    int gear = 0;
    float energy[2] = {travel::kFull, travel::kFull};
    float rate[2] = {0, 0};              // of this step

    struct Worn {
        const MountModifier* modifier;
        float left;
    };
    std::vector<Worn> worn;

    // --- modifiers and energy ---
    void on(const char* name, float seconds = kForever) {
        const auto m = kit->modifiers.find(name);
        if (m == kit->modifiers.end()) return;
        for (Worn& w : worn)
            if (w.modifier == &m->second) {
                w.left = seconds;
                return;
            }
        worn.push_back({&m->second, seconds});
    }
    void off(const char* name) {
        const auto m = kit->modifiers.find(name);
        if (m != kit->modifiers.end()) std::erase_if(worn, [&m](const Worn& w) { return w.modifier == &m->second; });
    }
    float refill() const {
        const float r = kit->mounts[static_cast<size_t>(ride)].refill;
        return r > 0.0f ? r : travel::kDefaultRefill;
    }
    void spend(float amount) { energy[0] = std::max(0.0f, energy[0] - amount); }
    bool enough(float amount) const { return energy[0] >= amount - kHair; }
    /// It costs @p amount a second beside what comes back.
    void drain(float amount) { rate[0] = refill() - amount; }

    // --- small words of the moves ---
    void go(int to) { phase = to, t = 0; }
    bool past(float seconds) const { return t >= seconds - kHair; }
    bool air() const { return !grounded && place != MountPlace::OnWater; }
    bool ahead_key() const { return in.foot.forward && !in.foot.back; }
    bool jump() {
        leaves = mover->jump();
        return leaves;
    }
    void kick(float forward, float upward) {
        mover->add(forward, 0.0f, upward);
        if (upward > 0.0f) leaves = true;
    }
    void push(float forward, float upward) { force[0] = forward, force[2] = upward; }
    float height() const {   // of the feet
        float p[3];
        walker.feet(p, 1.0f);
        return -p[2];
    }
    void reset(Ride to);

    void act_raptor();
    void act_springer();
    void act_skimmer();
    void act_under_water();
    void act_jackal();
    void act_griffon();
    void act_beetle();
    void act_warclaw();
    void act_skyscale();
    void act_turtle();
    void act_skiff();
    void act();
    void foot_step(WalkResult& result);
    void glide_step(WalkResult& result);
    void ride_step(WalkResult& result);
    void run(MountInput& m, float want, bool steers, Push& p);
    void one(WalkResult& result);
};

/// On @p to with a full bar and nothing going on. Place and heading stay.
void Traveler::State::reset(Ride to) {
    ride = to;
    mover.reset();
    if (to != Ride::Foot) {
        mover = std::make_unique<MountMover>(kit->mounts[static_cast<size_t>(to)].package);
        mover->master();
    }
    worn.clear();
    phase = second = 0;
    t = t2 = 0;
    glides = under = wall = leaves = false;
    lift = liftBefore = 0;
    slope = speed = up = 0;
    gear = 1;
    deep = walker.depth() > travel::turtle::kShallow;
    shakes = 0;
    energy[0] = energy[1] = travel::kFull;
    left = height();
    doing = Doing::Standing;
}

// ---------------------------------------------------------------- the moves --

void Traveler::State::act_raptor() {
    namespace n = travel::raptor;
    if (phase == 0) {
        if (!jumpPressed || !grounded) return;
        if (!ahead_key() || in.walk || !enough(n::kCost)) {
            jump();
            return;
        }
        const float fast = std::min(1.0f, std::fabs(mover->forward()) / n::kFast);
        on(n::kRises);
        spend(n::kCost);
        kick(n::kAhead * (1.0f + fast * (n::kAheadFast - 1.0f)), n::kUp);
        go(1);
    }
    doing = Doing::Leaping;
    if (phase == 3) {
        if (!grounded) return;
        off(n::kFalls);
        go(0);
        return;
    }
    if (phase == 1 && past(n::kFirst)) go(2);
    if (in.jump && energy[0] > 0.0f && !past(phase == 1 ? n::kFirst : n::kSecond) && (phase == 1 || !grounded)) {
        push(n::kPush[0], n::kPush[2]);
        drain(n::kDrain);
        if (phase == 1) leaves = true;   // it can't land in this part
        return;
    }
    on(n::kFalls);
    off(n::kRises);
    go(3);
}

void Traveler::State::act_springer() {
    namespace n = travel::springer;
    if (phase == 0) {
        if (!grounded || !(jumpPressed || movePressed)) return;
        second = movePressed && !jumpPressed;   // which key it was
        if (!second && (in.foot.forward || in.foot.back)) {
            jump();
            return;
        }
        on(n::kCharges);
        used = energy[0];
        go(1);
    }
    if (phase == 1) {
        doing = Doing::Charging;
        if ((second ? in.move : in.jump) && energy[0] > 0.0f) {
            drain(n::kDrain);
            return;
        }
        kick(ahead_key() ? n::kAhead : 0.0f, n::kUp + n::kUpEach * (used - energy[0]));
        off(n::kCharges);
        on(n::kFlies);
        go(2);
        return;
    }
    doing = Doing::HighJump;
    if (!grounded && !past(n::kLongest)) return;
    off(n::kFlies);
    go(0);
}

void Traveler::State::act_under_water() {
    namespace n = travel::skimmer;
    const float deep = walker.depth();
    const auto out = [&](int to) {
        off(n::kUnder);
        under = false;
        go(to);
    };
    doing = Doing::Diving;
    if (phase == 1) {   // on its way down
        if (deep < kFloats && !grounded && !past(n::kPlunge)) return;
        off(n::kPlunges);
        off(n::kDives);
        if (deep < kFloats) return out(0);
        on(n::kDives, n::kDive);
        on(n::kSlows, n::kSlow);
        go(2);
        return;
    }
    if (phase == 3) {   // up and out with speed
        if (deep >= n::kOut && !past(n::kBurst)) return;
        off(n::kBursts);
        return out(4);
    }
    off(n::kUp);
    off(n::kDown);
    if (in.jump && deep < n::kNear) {
        on(n::kBreaches);
        on(n::kBursts);
        go(3);
    } else if (in.jump) {
        on(n::kUp);
    } else if (in.down) {
        on(n::kDown);
    } else if (deep < n::kOut) {   // ours: who swims up to the surface is out
        out(0);
    }
}

void Traveler::State::act_skimmer() {
    namespace n = travel::skimmer;
    if (under) return act_under_water();
    if (phase == 4 && (past(n::kLeave) || !air())) {
        off(n::kBreaches);
        go(0);
    }
    if (downPressed && place == MountPlace::OnWater) {
        off(n::kHovers);
        on(n::kDives);
        on(n::kUnder);
        on(n::kPlunges);
        under = true;
        doing = Doing::Diving;
        go(1);
        return;
    }
    if (jumpPressed) second = 1;
    if (!in.jump || energy[0] < 1.0f) second = 0;   // empty: only a new press lifts it again
    if (second) {
        on(n::kHovers);
        drain(n::kDrain);
        doing = Doing::Hovering;
    } else {
        off(n::kHovers);
    }
}

void Traveler::State::act_jackal() {
    namespace n = travel::jackal;
    if (phase == 0) {
        if (!(movePressed || (jumpPressed && air())) || !enough(n::kCost)) {
            if (jumpPressed && grounded) jump();
            return;
        }
        go(1);
        spend(n::kCost);
        heading = direction(in.foot.look);
        on(n::kBlinks);
    }
    doing = Doing::Blinking;
    if (phase == 1) {
        if (!past(n::kBlink)) {
            ownForward = true;
            return;
        }
        off(n::kBlinks);
        go(2);
    }
    if (phase == 2 && past(n::kWait)) {
        on(n::kHangs, n::kHang);
        go(3);
    }
    if (phase == 3 && past(n::kHang + n::kAfter)) go(in.move && enough(n::kCost) ? 4 : 0);
    if (phase == 4) {   // held: again
        go(0);
        movePressed = true;
        act_jackal();
    }
}

void Traveler::State::act_griffon() {
    namespace n = travel::griffon;
    if (!air()) {
        for (const char* m : {n::kWings, n::kFlaps, n::kSwoops, n::kPlunges}) off(m);
        if (phase) go(0);
        second = 0;
        t2 = 0;
        if (jumpPressed && jump()) go(1);
        return;
    }
    // A plain jump keeps them folded. They open with a key, or when it falls for a while.
    if (phase != 1 && (jumpPressed || in.jump || in.down)) second = 1;
    t2 = mover->up() < 0.0f ? t2 + kStep : 0.0f;
    if (t2 >= n::kOpensAfter) second = 1;
    if (!second && phase == 0) {
        noseAsked = 0.0f;
        return;
    }
    if (second) on(n::kWings);
    rate[0] = n::kRefillAir;
    doing = Doing::Flying;
    const float nose = mover->nose(), fast = mover->forward();
    if (in.down) {   // as steeply down as its speed lets it
        noseAsked = -90.0f;
        rate[0] = n::kRefillDive;
        doing = Doing::Swooping;
    }
    if (nose <= -n::kFlapDownBelow) on(n::kSwoops);
    else if (nose > -n::kSwoopEnds) off(n::kSwoops);

    const auto flap = [&] {
        on(n::kFlaps);
        const float jumps = jump_speed(mover->value(param::kPull), mover->value(param::kJumpHeight) * energy[0] / travel::kFull);
        mover->set(fast, mover->left(), std::max(mover->up(), jumps));
        if (ahead_key() || fast >= n::kFlapFast) kick(n::kFlapAhead, 0.0f);
        spend(travel::kFull);
        go(3);
    };
    switch (phase) {
    case 1:   // the jump from the ground; held on, the first flap follows
        doing = Doing::Jumping;
        if (past(travel::kNormalJumpWait) && (!in.jump || past(travel::kNormalJumpWait + n::kUntilFlap))) go(0);
        return;
    case 2:
        doing = Doing::Flapping;
        if (past(n::kBefore)) flap();
        return;
    case 3:   // shown for a moment
        doing = Doing::Flapping;
        if (past(n::kNoseUpFor)) go(0);
        return;
    case 4:
        doing = Doing::Swooping;
        noseAsked = -90.0f;
        if (!past(n::kSwoopFor)) return;
        off(n::kPlunges);
        go(0);
        return;
    case 5:
        doing = Doing::Flapping;
        noseAsked = 90.0f;
        if (past(n::kNoseUpFor)) go(0);
        return;
    default: break;
    }
    if (!in.jump || !enough(jumpPressed ? n::kNeedsInAir : n::kFlapNeeds)) return;
    if (nose < n::kFlapUpBelow && nose > -n::kFlapDownBelow) {
        if (jumpPressed) flap();
        else go(2);
    } else if (nose < 0.0f) {
        if (fast <= n::kSwoopFast) return;
        kick(n::kSwoopEach * energy[0], 0.0f);
        spend(travel::kFull);
        on(n::kSwoops);
        on(n::kPlunges);
        go(4);
    } else {
        const int k = fast > n::kFast ? 1 : 0;
        const auto less = [](float v, float at, float within, float to) { return 1.0f + std::min(1.0f, std::fabs(v - at) / within) * (to - 1.0f); };
        const float push = energy[0] * n::kPushEach[k] * less(fast, n::kAt[k], n::kWithin, n::kLess[k]) *
                           less(nose, n::kSteepAt, n::kSteepWithin, n::kSteepLess);
        kick(push * std::cos(nose * kRadians), push * std::sin(nose * kRadians));
        spend(travel::kFull);
        go(5);
    }
}

void Traveler::State::act_beetle() {
    namespace n = travel::beetle;
    const float fast = std::hypot(mover->forward(), mover->left());
    if (!phase && jumpPressed && grounded) {
        if (enough(n::kCost) && !in.walk && ahead_key()) {
            on(n::kBurns, n::kBurn);
            on(n::kBoosting, n::kBoost);
            go(1);
        } else {
            jump();
        }
    }
    if (phase) {
        if (past(n::kBoost)) {
            off(n::kBoosts);
            go(0);
        } else {
            doing = Doing::Boosting;
            ownForward = true;
            rate[0] = past(n::kBurn) ? 0.0f : -n::kDrain;
            if (grounded) on(n::kBoosts);
            else off(n::kBoosts);
        }
    }
    const bool turns = std::fabs(mover->turn()) > 0.0f;
    if (!second) {
        if (phase || !in.down || !turns || fast < n::kDriftFrom) return;
        off(n::kStraightens);
        second = 1;
        t2 = 0;
    }
    t2 += kStep;
    if (second == 1 && t2 >= n::kDriftFirst) second = 2, t2 = 0;
    if (in.down && !phase && fast >= n::kDriftUntil && (second == 1 || (t2 < n::kDriftSecond && turns))) {
        doing = Doing::Drifting;
        if (grounded) on(n::kDrifts);
        else off(n::kDrifts);
        return;
    }
    second = 0;
    off(n::kDrifts);
    if (fast > n::kDriftUntil && std::fabs(mover->left()) > n::kSlips) on(n::kStraightens, n::kStraighten);
}

void Traveler::State::act_warclaw() {
    namespace n = travel::warclaw;
    if (phase == 1) {
        doing = Doing::Pouncing;
        rate[0] = 0;
        if (past(n::kPause)) go(4);
        return;
    }
    if (phase == 2 || phase == 3) {
        doing = Doing::Dodging;
        if (phase == 2) {
            if (!past(n::kDodge) && !(grounded && past(kStep))) return;
            on(n::kLands);
            off(n::kDodges);
            go(3);
        } else if (grounded || past(n::kLand)) {
            off(n::kLands);
            go(0);
        }
        return;
    }
    if (phase == 4) {
        doing = Doing::Pouncing;
        if (grounded) go(0);
    }
    if (movePressed && enough(n::kCost)) {
        spend(n::kCost);
        on(n::kDodges);
        mover->set(n::kDodgeSpeed, 0.0f, mover->up());
        mover->allow(n::kDodgeSpeed);
        if (grounded) kick(0.0f, n::kDodgeUp);
        go(2);
        doing = Doing::Dodging;
    } else if (jumpPressed && grounded) {
        jump();
    } else if (jumpPressed && air() && enough(n::kCost)) {
        spend(n::kCost);
        const float to = std::clamp(mover->forward(), 0.0f, n::kPounceFast) + n::kPounceAdd;
        mover->set(to, 0.0f, std::max(mover->up(), n::kPounceUp));
        mover->allow(to);
        go(1);
        doing = Doing::Pouncing;
    }
}

void Traveler::State::act_skyscale() {
    namespace n = travel::skyscale;
    enum { kNothing, kJumps, kPushesOff, kFlying, kDashing, kClinging, kCharging, kLeaping };
    if (!air()) {
        rate[0] = n::kRefillGround[0];
        rate[1] = n::kRefillGround[1];
        if (phase) {
            worn.clear();
            go(kNothing);
        }
        if (jumpPressed && jump()) go(kJumps);
        return;
    }
    rate[0] = n::kRefillAir[0];
    rate[1] = n::kRefillAir[1];
    const float now = height();
    // The bar of its height says how far it may still rise.
    const auto count = [&] { base = now - n::kHeight * (1.0f - energy[1] / travel::kFull); };
    const auto by = [&](float angle, float strength) { kick(strength * std::cos(angle * kRadians), strength * std::sin(angle * kRadians)); };
    switch (phase) {
    case kNothing:
        if (!jumpPressed) return;
        kick(0.0f, n::kUp);
        go(kPushesOff);
        doing = Doing::Flapping;
        return;
    case kJumps:
        doing = Doing::Jumping;
        if (!past(n::kWait) || (in.jump && !past(n::kWait + n::kHold))) return;
        go(kNothing);
        if (!in.jump) return;
        kick(0.0f, n::kUp);
        go(kPushesOff);
        return;
    case kPushesOff:
        doing = Doing::Flapping;
        if (!past(n::kOff)) return;
        on(n::kFlies);
        count();
        go(kFlying);
        return;
    case kClinging:
        doing = Doing::Climbing;
        rate[0] = 0;
        if (jumpPressed && enough(n::kLeapCost)) {
            go(kCharging);
        } else {
            if (ahead_key()) return;
            off(n::kClings), off(n::kAtWall);
            by(n::kLetGoAngle, n::kLetGo);
            t2 = n::kLetGoFor;
            go(kFlying);
            return;
        }
        [[fallthrough]];
    case kCharging:
        doing = Doing::Climbing;
        rate[0] = 0;
        if (!past(n::kCharge)) {
            rate[0] = n::kChargeRate[0];
            rate[1] = n::kChargeRate[1];
        }
        if (in.jump) return;
        off(n::kClings), off(n::kAtWall);
        on(n::kLeaps);
        by(n::kLeapAngle, n::kLeap);
        count();
        go(kLeaping);
        return;
    case kLeaping:
        doing = Doing::Climbing;
        if (!past(n::kLeapFor)) return;
        off(n::kLeaps);
        go(kFlying);
        return;
    case kDashing:
        doing = Doing::Dashing;
        ownForward = true;
        if (!past(n::kDash)) return;
        ownForward = false;
        off(n::kDashes);
        go(kFlying);
        break;
    default: break;
    }
    // It flies.
    doing = Doing::Flying;
    energy[1] = std::min(energy[1], travel::kFull * std::clamp(1.0f - (now - base) / n::kHeight, 0.0f, 1.0f));
    if (t2 > 0.0f) t2 -= kStep;
    if (wall && ahead_key() && t2 <= 0.0f && side[0] * in.foot.look[0] + side[1] * in.foot.look[1] < -0.5f) {
        off(n::kRises);
        off(n::kSinks);
        on(n::kClings), on(n::kAtWall);
        mover->set(0, 0, 0);
        go(kClinging);
        doing = Doing::Climbing;
        return;
    }
    if (movePressed && enough(n::kDashCost)) {
        spend(n::kDashCost);
        on(n::kDashes);
        go(kDashing);
        doing = Doing::Dashing;
        ownForward = true;
        return;
    }
    if (in.jump && energy[1] >= n::kLeft) {
        on(n::kRises);
        const float rest = energy[1] / travel::kFull * n::kHeight;
        push(0.0f, n::kRise * std::clamp(rest / n::kFade, n::kFadeTo, 1.0f));
    } else {
        off(n::kRises);
    }
    if (in.down) {
        on(n::kSinks);
        push(0.0f, n::kSink);
        doing = Doing::Diving;
    } else {
        off(n::kSinks);
    }
}

void Traveler::State::act_turtle() {
    namespace n = travel::turtle;
    const bool wet = walker.depth() > kWades;
    if (wet) on(n::kWet);
    else off(n::kWet);
    if (deep ? walker.depth() <= n::kShallow : walker.depth() > n::kDeep) {
        deep = !deep;
        ++shakes;
    }
    if (phase == 0) {
        if (!jumpPressed || !grounded || !enough(n::kNeeds)) return;
        on(n::kHops), on(n::kThrusts);
        if (wet) on(n::kWetHops);
        kick(0.0f, jump_speed(mover->value(param::kPull), n::kHeight));
        go(1);
        doing = Doing::Jumping;
    } else if (phase == 1) {
        doing = Doing::Jumping;
        if (!past(n::kWait)) return;
        if (!grounded && in.jump && energy[0] >= 1.0f) {
            push(0.0f, wet ? n::kPushWet : n::kPush);
            if (!wet) drain(n::kDrain);
            doing = Doing::Hovering;
            return;
        }
        off(n::kHops), off(n::kThrusts);
        off(n::kWetHops);
        go(2);
    } else {
        if (!grounded) return;
        on(n::kLands, n::kLand);
        ++shakes;
        go(0);
    }
}

void Traveler::State::act_skiff() {
    namespace n = travel::skiff;
    if (movePressed) gear = (gear + 1) % 3;
    for (int k = 0; k < 3; ++k) {
        if (k == gear) on(n::kGears[k]);
        else off(n::kGears[k]);
    }
    // LIKELY: in the game the server says so. Its blend tree has the clips ahead behind one and those backward behind the other.
    const float ahead = mover->forward();
    if (ahead > n::kGoes) on(n::kSails);
    else off(n::kSails);
    if (ahead < -n::kGoes) on(n::kBacks);
    else off(n::kBacks);
    if (jumpPressed && enough(n::kCost)) {
        spend(n::kCost);
        on(n::kBoosts, n::kBoost);
        go(1);
    }
    if (phase && past(n::kBoost)) go(0);
    if (phase) doing = Doing::Boosting;
}

void Traveler::State::act() {
    switch (ride) {
    case Ride::Raptor: return act_raptor();
    case Ride::Springer: return act_springer();
    case Ride::Skimmer: return act_skimmer();
    case Ride::Jackal: return act_jackal();
    case Ride::Griffon: return act_griffon();
    case Ride::Beetle: return act_beetle();
    case Ride::Warclaw: return act_warclaw();
    case Ride::Skyscale: return act_skyscale();
    case Ride::Turtle: return act_turtle();
    case Ride::Skiff: return act_skiff();
    default: return;
    }
}

// ------------------------------------------------------------------ on foot --

void Traveler::State::foot_step(WalkResult& result) {
    FootInput foot = in.foot;
    foot.pitch = in.pitch;
    foot.up = in.jump;
    foot.down = in.down;
    if (in.walk) foot.speed = kFootWalk;
    if (jumpPressed && !walker.swims()) {
        if (walker.grounded()) {
            walker.jump();
        } else {
            glides = true;
            wind.calm();
            glide = std::hypot(walker.mover().speed[0], walker.mover().speed[1]);
            if (glide < 1.0f) heading = direction(foot.look);
            glide_step(result);
            return;
        }
    }
    result = walker.once(foot);
    const float* v = walker.mover().speed;
    speed = std::hypot(v[0], v[1]);
    up = v[2];
    grounded = walker.grounded();
    place = grounded ? MountPlace::Ground : up > 0.0f ? MountPlace::Jumping : MountPlace::Falling;
    doing = grounded ? (speed > 1.0f ? Doing::Moving : Doing::Standing) : up > 0.0f ? Doing::Jumping : Doing::Falling;
    if (walker.swims()) {
        place = walker.depth() > kFloats ? MountPlace::UnderWater : MountPlace::OnWater;
        doing = Doing::Swimming;
    }
    if (speed > 1.0f) heading = std::atan2(v[1], v[0]) / kRadians;
}

void Traveler::State::glide_step(WalkResult& result) {
    namespace n = travel::glide;
    const int lean = int(in.foot.forward) - int(in.foot.back), aside = int(in.foot.left) - int(in.foot.right);
    const float to = direction(in.foot.look) + static_cast<float>(aside) * n::kAside;
    heading += std::clamp(turned(to - heading), -n::kTurn * kStep, n::kTurn * kStep);
    if (lean > 0) glide = close_to(glide, n::kForward, n::kToForward);
    else if (lean < 0) glide = close_to(glide, n::kBack, n::kToBack);
    else glide = close_to(glide, n::kLevel, n::kToLevel);
    const float before = walker.mover().speed[2], after = close_to(before, -n::kSink, n::kCatch);
    const float c = std::cos(heading * kRadians), s = std::sin(heading * kRadians);
    Push p;
    p.afloat = true;
    p.speed[0] = glide * c;
    p.speed[1] = glide * s;
    p.speed[2] = after;
    float middle[3];
    walker.feet(middle, 1.0f);
    middle[2] -= 0.5f * BodySize{}.height;
    wind.blow(middle, p.speed);
    for (int k = 0; k < 2; ++k) p.way[k] = p.speed[k] * kStep;
    p.way[2] = 0.5f * (before + p.speed[2]) * kStep;
    result = walker.push(p);
    const float* v = walker.mover().speed;
    glide = std::max(0.0f, (v[0] - wind.drift()[0]) * c + (v[1] - wind.drift()[1]) * s);   // the wind's part is not its own
    speed = std::hypot(v[0], v[1]);
    up = v[2];
    grounded = result.grounded;
    place = grounded ? MountPlace::Ground : MountPlace::Falling;
    doing = Doing::Gliding;
    if (grounded || result.recovered || result.gaveUp || walker.depth() > kFloatsHigh) {
        glides = false;
        doing = grounded ? Doing::Moving : Doing::Falling;
    }
}

// ------------------------------------------------------------------- riding --

/// One step of the mover, in short pieces, with the turning toward @p want.
void Traveler::State::run(MountInput& m, float want, bool steers, Push& p) {
    constexpr float dt = kStep / kPieces;
    for (int i = 0; i < kPieces; ++i) {
        const float off = steers ? turned(want - heading) : 0.0f, top = mover->value(param::kTurnTop);
        m.turnLeft = m.turnRight = 0.0f;
        if (std::fabs(off) > 0.05f && top > 0.0f) {
            // As quick as it can still stop at that way.
            const float stop = std::sqrt(2.0f * mover->value(param::kTurnSlower) * std::fabs(off));
            (off > 0.0f ? m.turnLeft : m.turnRight) = std::min({1.0f, stop / top, std::fabs(off) / (top * dt)});
        }
        const float before = mover->up();
        mover->step(m, dt);
        heading += mover->turn() * dt;
        const float c = std::cos(heading * kRadians), s = std::sin(heading * kRadians);
        p.speed[0] = mover->forward() * c - mover->left() * s;
        p.speed[1] = mover->forward() * s + mover->left() * c;
        p.speed[2] = mover->up();
        for (int k = 0; k < 2; ++k) p.way[k] += p.speed[k] * dt;
        p.way[2] += 0.5f * (before + p.speed[2]) * dt;
    }
    heading = turned(heading);
}

void Traveler::State::ride_step(WalkResult& result) {
    // Where it is.
    const float deep = walker.depth();
    const bool floats = ride == Ride::Skimmer || ride == Ride::Skiff ||
                        (ride == Ride::Beetle && deep > 0.0f && mover->value(param::kSkims) > 0.5f);
    if (deep > kFloats && !floats && ride != Ride::Turtle) {   // it can't swim: off, and swim
        reset(Ride::Foot);
        foot_step(result);
        return;
    }
    const bool afloat = floats && !under && deep >= -1.0f && mover->up() <= 1.0f;
    if (afloat) {
        place = MountPlace::OnWater;
        grounded = false;
        mover->land();
    } else if (under) {
        place = deep > kFloats ? MountPlace::UnderWater : MountPlace::OnWater;
    } else {
        place = grounded ? MountPlace::Ground : mover->up() > 0.0f ? MountPlace::Jumping : MountPlace::Falling;
    }
    const float now = height();
    if (grounded || afloat) left = now;

    // What its move asks for.
    for (float& f : force) f = 0;
    ownForward = leaves = false;
    noseAsked = in.pitch;
    rate[0] = refill();
    rate[1] = 0;
    t += kStep;
    doing = afloat || grounded ? (std::hypot(mover->forward(), mover->left()) > 1.0f ? Doing::Moving : Doing::Standing)
            : mover->up() > 0.0f ? Doing::Jumping
                                 : Doing::Falling;
    act();
    if (ride == Ride::Beetle) energy[0] += mover->value(param::kEnergy);
    for (int k = 0; k < 2; ++k) energy[k] = std::clamp(energy[k] + rate[k] * kStep, 0.0f, travel::kFull);
    if (leaves) grounded = false;
    std::vector<const MountModifier*> list;
    for (const Worn& w : worn) list.push_back(w.modifier);
    mover->wear(std::move(list));

    // It turns to where it runs; backward it keeps looking ahead.
    const int f = ownForward ? 1 : int(in.foot.forward) - int(in.foot.back), l = int(in.foot.left) - int(in.foot.right);
    MountInput m;
    m.forward = f > 0 || (!f && l) ? 1.0f : 0.0f;
    m.back = f < 0 ? 1.0f : 0.0f;
    m.walk = in.walk;
    m.place = leaves ? MountPlace::Jumping : place;
    m.carried = afloat && !leaves;
    m.slides = true;
    m.slope = grounded ? slope : 0.0f;
    m.nose = noseAsked;
    m.rise = std::max(0.0f, now - left);
    // LIKELY: the skiff's depth counts from a point under its model's origin. The model has its bow, its rudder and the foam
    // of its wake at the height of the origin and its deck 30 inches over it: the origin is what floats on the water.
    m.depth = ride == Ride::Skiff ? std::max(0.0f, deep + travel::skiff::kFloats) : deep;
    std::copy(force, force + 3, m.force);
    const bool wings = mover->value(param::kPitchControl) > 0.5f && !grounded && !afloat;
    const float aside = f > 0 || (wings && !f) ? 45.0f : f < 0 ? -45.0f : 90.0f;
    Push p;
    run(m, direction(in.foot.look) + static_cast<float>(l) * aside, f || l || wings, p);
    p.grounded = grounded;
    if (m.carried) {   // up to the surface, or down to it
        p.way[2] = deep;
        p.speed[2] = 0.0f;
    }
    p.afloat = m.carried || under || wings;

    float from[3], to[3];
    walker.feet(from, 1.0f);
    result = walker.push(p);
    walker.feet(to, 1.0f);
    if (result.recovered || result.gaveUp) {
        reset(ride);
        grounded = walker.grounded();
        return;
    }
    // What a wall took, and what the water stops.
    const float* v = walker.mover().speed;
    const float c = std::cos(heading * kRadians), s = std::sin(heading * kRadians);
    result.splashed = floats && !under && !m.carried && walker.depth() >= 0.0f && v[2] < 0.0f;
    grounded = result.grounded;
    up = grounded || m.carried || result.splashed ? 0.0f : v[2];
    mover->set(v[0] * c + v[1] * s, v[1] * c - v[0] * s, up);
    speed = std::hypot(v[0], v[1]);
    wall = result.wall;
    std::copy(result.side, result.side + 3, side);
    const float flat = std::hypot(to[0] - from[0], to[1] - from[1]);
    slope = grounded && flat > 1.0f ? std::atan2(from[2] - to[2], flat) / kRadians : 0.0f;
    for (Worn& w : worn) w.left -= kStep;
    std::erase_if(worn, [](const Worn& w) { return w.left <= kHair; });

    // How high it floats: no higher than there is room.
    if (ride == Ride::Skimmer) {
        namespace n = travel::skimmer;
        const float asked = under ? 0.0f : mover->value(param::kHoverHeight);
        lift += std::clamp((asked - lift) * n::kHoverEase, -n::kHoverMost, n::kHoverMost) * kStep;
        lift = walker.headroom(std::max(lift, 0.0f));
    }
    if (ride == Ride::Skiff && grounded && walker.depth() < travel::skiff::kAshore) reset(Ride::Foot);   // ashore
}

void Traveler::State::one(WalkResult& result) {
    headingBefore = heading;
    liftBefore = lift;
    if (ride != Ride::Foot) {
        ride_step(result);
    } else if (glides && !jumpPressed) {
        glide_step(result);
    } else {
        if (glides) jumpPressed = false;   // the key closes it
        glides = false;
        foot_step(result);
    }
    jumpPressed = downPressed = movePressed = false;
}

// ----------------------------------------------------------------- Traveler --

Traveler::Traveler(const CollisionIndex* index, const WaterBody* water) : s_(std::make_unique<State>(index, water)) {}
Traveler::~Traveler() = default;
Traveler::Traveler(Traveler&&) noexcept = default;
Traveler& Traveler::operator=(Traveler&&) noexcept = default;

void Traveler::equip(std::shared_ptr<const TravelKit> kit) {
    if (s_->ride != Ride::Foot) s_->reset(Ride::Foot);
    s_->kit = std::move(kit);
}

void Traveler::border(const float lo[2], const float hi[2]) { s_->walker.border(lo, hi); }

bool Traveler::stand(const float at[3]) {
    State& s = *s_;
    const bool stands = s.walker.stand(at);
    s.reset(Ride::Foot);
    s.clock.reset();
    s.grounded = s.walker.grounded();
    s.place = s.grounded ? MountPlace::Ground : MountPlace::Falling;
    return stands;
}

void Traveler::updrafts(std::vector<Updraft> all) { s_->wind.set(std::move(all)); }

void Traveler::hang(const float at[3]) {
    State& s = *s_;
    s.walker.hang(at);
    s.reset(Ride::Foot);
    s.clock.reset();
    s.grounded = false;
    s.place = MountPlace::Falling;
    s.doing = Doing::Falling;
}

bool Traveler::ride(Ride ride) {
    State& s = *s_;
    if (ride == s.ride) return true;
    if (ride != Ride::Foot && (!s.kit || !s.kit->has(ride))) return false;
    if (ride == Ride::Skiff && s.walker.depth() < travel::skiff::kNeeds) return false;
    const float falls = std::min(0.0f, s.walker.mover().speed[2]);
    s.reset(ride);
    if (ride == Ride::Foot) return true;
    s.heading = s.headingBefore = direction(s.in.foot.look);
    s.grounded = s.walker.grounded();
    if (!s.grounded) s.mover->set(0, 0, falls);
    return true;
}

WalkResult Traveler::step(const TravelInput& in, double seconds) {
    State& s = *s_;
    s.jumpPressed |= in.jump && !s.in.jump;
    s.downPressed |= in.down && !s.in.down;
    s.movePressed |= in.move && !s.in.move;
    s.in = in;
    WalkResult all;
    all.grounded = s.grounded;
    for (int due = s.clock.add(seconds); due > 0; --due) {
        WalkResult r;
        s.one(r);
        r.recovered |= all.recovered;
        r.gaveUp |= all.gaveUp;
        r.splashed |= all.splashed;
        r.landed = std::max(r.landed, all.landed);
        all = r;
    }
    return all;
}

TravelNow Traveler::now() const {
    const State& s = *s_;
    const float part = s.clock.part();
    TravelNow n;
    n.ride = s.ride;
    n.doing = s.doing;
    n.place = s.place;
    n.grounded = s.grounded;
    s.walker.feet(n.feet, part);
    n.feet[2] -= s.liftBefore + (s.lift - s.liftBefore) * part;
    n.heading = turned(s.headingBefore + turned(s.heading - s.headingBefore) * part);
    n.speed = s.speed;
    n.up = s.up;
    n.shakes = s.shakes;
    if (s.mover) {
        n.nose = s.mover->nose();
        n.turn = s.mover->turn();
        n.bar[0] = s.energy[0] / travel::kFull;
        if (s.ride == Ride::Skyscale) n.bar[1] = s.energy[1] / travel::kFull;
    }
    return n;
}

Ride Traveler::riding() const { return s_->ride; }
const MapWalker& Traveler::walker() const { return s_->walker; }
const MountMover* Traveler::mover() const { return s_->mover.get(); }
float Traveler::slope() const { return s_->slope; }

}  // namespace castlemist::world
