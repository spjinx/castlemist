/// @file
/// @brief TravelFigure (castlemist/ripper/travel_figure.h).

#include "castlemist/ripper/travel_figure.h"

#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <cmath>

namespace castlemist::ripper {

namespace cm = castlemist::model;
namespace cw = castlemist::world;
using cw::Doing;
using cw::Ride;

namespace {

// The game's (gw2-engine-riding-and-gear.md, "How the body moves").
constexpr float kTurns = 15.0f;                               // share a second the facing goes
constexpr float kGlideRoll = 4.0f, kGlideRollMost = 40.0f, kGlideRollRate = 5.0f, kGlidePitchRate = 2.5f;
// The program's limits for a mount's nose in the air.
constexpr float kNoseUp = 40.0f, kNoseDown = -10.0f;
// Ours.
constexpr float kGlidePitch = 12.0f;                          // nose down with the key ahead, up with the one back
constexpr float kSwims = 15.0f;                               // slower than this it floats
constexpr float kSteep = 0.5f;                                // more of its way than this goes up: it swims up
constexpr float kBlend = 0.2f;

float turned(float a) { return a - 360.0f * std::round(a / 360.0f); }

const char* way_name(MoveDir d) {
    static constexpr const char* kNames[] = {"Forward", "Forward Left", "Left", "Backward Left", "Backward", "Backward Right", "Right", "Forward Right"};
    return kNames[static_cast<size_t>(d)];
}

/// "ummability08" and "ummglide  f" as "ummability" and "ummglidef".
std::string bare(uint64_t token) {
    constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
    std::string out;
    for (const char c : cm::labelName64(token & kName))
        if (c != ' ') out += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return out;
}

struct OwnMove {
    Ride ride;
    Doing doing;
    bool once;                          // else it goes on as long as the move does
    std::vector<const char*> clips;     // the first the model has
};
const std::vector<OwnMove>& own_moves() {
    static const std::vector<OwnMove> all = {
        {Ride::Raptor, Doing::Leaping, true, {"umaleap"}},
        {Ride::Springer, Doing::Charging, false, {"ummability"}},
        {Ride::Skimmer, Doing::Hovering, false, {"ummability"}},
        {Ride::Jackal, Doing::Blinking, true, {"ummdash"}},
        {Ride::Griffon, Doing::Flying, false, {"ummglidef"}},
        {Ride::Griffon, Doing::Flapping, true, {"ummgflapf"}},
        {Ride::Griffon, Doing::Swooping, false, {"ummgdivef"}},
        // These two have no clips under the names their states ask for in the air: the ones they have.
        {Ride::Griffon, Doing::Jumping, true, {"ummjumpbf"}},
        {Ride::Griffon, Doing::Falling, false, {"ummfallbf"}},
        {Ride::Skyscale, Doing::Jumping, true, {"ummjumpbf"}},
        {Ride::Skyscale, Doing::Falling, false, {"ummfallbf"}},
        {Ride::Beetle, Doing::Boosting, false, {"ummability"}},
        {Ride::Beetle, Doing::Drifting, false, {"ummslide"}},
        {Ride::Warclaw, Doing::Dodging, true, {"ummevadef"}},
        {Ride::Warclaw, Doing::Pouncing, true, {"ummjumpbf"}},
        {Ride::Skyscale, Doing::Flying, false, {"ummglidef"}},
        {Ride::Skyscale, Doing::Flapping, true, {"ummgflapf"}},
        {Ride::Skyscale, Doing::Diving, false, {"ummgdivef"}},
        {Ride::Skyscale, Doing::Climbing, false, {"ummwall"}},
        {Ride::Skyscale, Doing::Dashing, true, {"ummgldrollr", "ummgflapf"}},
        {Ride::Turtle, Doing::Hovering, false, {"ugmhover", "ummhover"}},
        {Ride::Skiff, Doing::Boosting, false, {"ummsprintf"}},
    };
    return all;
}

std::string own_state(Doing doing) { return std::string("Own ") + cw::doing_name(doing); }

}  // namespace

std::vector<const char*> own_move_clips(Ride ride, Doing doing) {
    for (const OwnMove& m : own_moves())
        if (m.ride == ride && m.doing == doing) return m.clips;
    return {};
}

void add_own_moves(cm::AnimMachine& machine, Ride ride, const std::vector<uint64_t>& clips) {
    for (const OwnMove& m : own_moves()) {
        if (m.ride != ride) continue;
        uint64_t token = 0;
        for (const char* want : m.clips) {
            const auto hit = std::ranges::find_if(clips, [&](uint64_t t) { return bare(t) == want; });
            if (hit == clips.end()) continue;
            token = *hit & 0x0FFFFFFFFFFFFFFFull;
            break;
        }
        if (!token) continue;
        cm::AnimMachineAction play;
        play.kind = cm::AnimMachineAction::PlayAnimation;
        play.sequence = token;
        play.blendInTime = kBlend;
        play.blendOutTime = kBlend;
        play.flags = m.once ? 0x10u : 0u;
        cm::AnimMachineState s;
        s.name = own_state(m.doing);
        s.actions.push_back(play);
        // What the turtle's fall lays over its clip goes on as it hovers: it has the leans of a hover, and its jets hang on it.
        if (const cm::AnimMachineState* fall = ride == Ride::Turtle && m.doing == Doing::Hovering ? find_state(machine, "Mount Air Fall") : nullptr)
            for (const cm::AnimMachineAction& a : fall->actions)
                if (a.kind == cm::AnimMachineAction::PlayBlendTree) s.actions.push_back(a);
        machine.states.push_back(std::move(s));
    }
}

std::string travel_state(const cm::AnimMachine& machine, const GaitLimits& gaits, const cw::TravelNow& now, MoveDir way, bool moving) {
    const auto has = [&](const std::string& n) { return find_state(machine, n) != nullptr; };
    if (now.ride == Ride::Foot) {
        const std::string to = std::string(" ") + way_name(way);
        switch (now.doing) {
            case Doing::Standing: return "Ground Idle";
            case Doing::Jumping: return "Air Jump" + (now.speed > 1.0f ? to : std::string());
            case Doing::Falling: return "Air Fall" + (now.speed > 1.0f ? to : std::string());
            case Doing::Gliding: return "Air Glide" + (moving ? to : std::string());
            case Doing::Swimming: {
                const float all = std::hypot(now.speed, now.up);
                if (now.place == cw::MountPlace::OnWater) return now.speed > kSwims ? "Water Surface Swim" + to : "Water Surface Idle";
                if (all < kSwims) return "Water Idle";
                const float rise = now.up / all;
                std::string state = "Water Swim";
                if (std::fabs(rise) > kSteep) state += rise > 0 ? " Up" : " Down";
                return moving ? state + to : std::fabs(rise) > kSteep ? state : "Water Idle";
            }
            default: return gait_state(now.speed, way, gaits);
        }
    }
    if (const std::string own = own_state(now.doing); has(own)) return own;
    const bool runs = now.speed > 1.0f;
    switch (now.place) {
        case cw::MountPlace::OnWater:
        case cw::MountPlace::UnderWater: {
            const std::string water = std::string("Mount Water ") + (now.place == cw::MountPlace::OnWater ? "Surface " : "") + (runs ? "Moving" : "Idle");
            return has(water) ? water : runs ? "Mount Ground Moving" : "Mount Ground Idle";
        }
        case cw::MountPlace::Jumping: return "Mount Air Jump";
        case cw::MountPlace::Falling: {
            if (now.nose > kNoseUp && has("Mount Air Pitch Up")) return "Mount Air Pitch Up";
            if (now.nose < kNoseDown && has("Mount Air Pitch Down")) return "Mount Air Pitch Down";
            return "Mount Air Fall";
        }
        default: return runs ? "Mount Ground Moving" : "Mount Ground Idle";
    }
}

void TravelFigure::step(const cw::TravelNow& now, const cw::TravelInput& in, const cw::MountMover* mover, float slope, float dt) {
    if (!runner_.setup().machine) return;
    MoveInput keys;
    keys.forward = in.foot.forward, keys.back = in.foot.back, keys.left = in.foot.left, keys.right = in.foot.right;
    const bool moving = keys.moving();
    if (moving) way_ = keys.direction();

    // On foot it looks where the user looks while it goes; it stands as it stopped.
    const bool foot = now.ride == Ride::Foot, glides = foot && now.doing == Doing::Gliding;
    float to = facing_;
    if (!foot || glides) to = now.heading;
    else if (moving) to = std::atan2(in.foot.look[1], in.foot.look[0]) * 57.29578f;
    if (!foot) facing_ = to;
    else if (!started_) facing_ = to = std::atan2(in.foot.look[1], in.foot.look[0]) * 57.29578f;
    const float left = turned(to - facing_);
    facing_ = turned(facing_ + left * std::min(1.0f, kTurns * dt));
    const float roll = glides ? std::clamp(kGlideRoll * left, -kGlideRollMost, kGlideRollMost) : 0.0f;
    roll_ += (roll - roll_) * std::min(1.0f, kGlideRollRate * dt);
    float pitch = 0;
    if (glides) pitch = keys.forward == keys.back ? 0.0f : keys.forward ? -kGlidePitch : kGlidePitch;
    // One that flies goes where its nose points.
    if (!foot && !now.grounded && now.place != cw::MountPlace::OnWater) pitch = now.nose;
    pitch_ += (pitch - pitch_) * std::min(1.0f, (foot ? kGlidePitchRate : kGlideRollRate) * dt);

    // How deep it fell, for the way it lands.
    const float high = -now.feet[2];
    MoveDrive d;
    d.grounded = now.grounded || now.place == cw::MountPlace::OnWater || now.doing == Doing::Swimming;
    if (!d.grounded) {
        top_ = air_ ? std::max(top_, high) : high;
        air_ = true;
    } else if (air_) {
        air_ = false;
        d.landed = now.grounded;
        d.landing = landing_name(top_ - high);
    }
    d.state = travel_state(*runner_.setup().machine, runner_.setup().gaits, now, way_, moving);
    d.speed = now.speed;
    d.turn = now.turn;
    if (now.speed > 1.0f || !now.grounded) slope_ = now.grounded ? slope : 0.0f;
    d.slope = slope_;
    d.mover = mover;
    runner_.drive(d, dt);
    ride_ = now.ride;
    started_ = true;
}

}  // namespace castlemist::ripper
