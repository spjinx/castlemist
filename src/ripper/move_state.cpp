/// @file
/// @brief The state picker and the runner of an animation machine
///        (castlemist/ripper/move_state.h).

#include "castlemist/ripper/move_state.h"

#include "castlemist/ripper/animator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace castlemist::ripper {

namespace cm = castlemist::model;
namespace cw = castlemist::world;

namespace {

constexpr float kDegrees = 57.29578f;
constexpr float kNearSpeed = 1.0f;    // slower than this is standing
constexpr float kFidgetLeast = 5.0f, kFidgetMost = 20.0f;   // seconds of standing before a fidget, by chance

constexpr std::array<const char*, 8> kDirections = {"Forward",  "Forward Left",   "Left",  "Backward Left",
                                                    "Backward", "Backward Right", "Right", "Forward Right"};

bool starts_with(const std::string& s, const char* what) { return s.rfind(what, 0) == 0; }


/// @p angle as near to @p to as whole turns bring it.
float near_angle(float angle, float to) { return angle - 360.0f * std::round((angle - to) / 360.0f); }

std::string plain_name(uint64_t token) {
    std::string s = cm::labelName64(token);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

}  // namespace

// ------------------------------------------------------------------- rules --

GaitLimits creature_gaits(float walk_speed, float run_speed, float sprint_limit) {
    GaitLimits g;
    g.run = walk_speed + 20.0f;
    g.sprint = sprint_limit > 0.0f ? sprint_limit : run_speed * 0.6f;
    return g;
}

std::string gait_state(float speed, MoveDir dir, const GaitLimits& limits) {
    const bool back = dir == MoveDir::BackLeft || dir == MoveDir::Back || dir == MoveDir::BackRight;
    const bool side = dir == MoveDir::Left || dir == MoveDir::Right;
    const char* gait = back ? "Walk" : speed >= limits.sprint ? (side ? "Run" : "Sprint") : speed >= limits.run ? "Run" : "Walk";
    return std::string("Ground ") + gait + " " + kDirections[static_cast<size_t>(dir)];
}

std::string landing_name(float fall) { return fall < kFallNone ? "" : fall < kFallHard ? "Land" : "Land Hard"; }

const cm::AnimMachineState* find_state(const cm::AnimMachine& machine, const std::string& name) {
    for (const cm::AnimMachineState& s : machine.states)
        if (s.name == name) return &s;
    return nullptr;
}

const cm::AnimMachineTransition* find_transition(const cm::AnimMachineState& from, const std::string& target,
                                                 const std::string& name) {
    const auto named = [&](const std::string& n) -> const cm::AnimMachineTransition* {
        for (const cm::AnimMachineTransition& t : from.transitions)
            if (t.targetStateName == target && t.name == n) return &t;
        return nullptr;
    };
    if (const auto* t = named(name)) return t;
    if (name == "Land Hard")
        if (const auto* t = named("Land")) return t;
    return name.empty() ? nullptr : named("");
}

bool is_player_machine(const cm::AnimMachine& m) { return find_state(m, "Ground Downed") && find_state(m, "Air Glide"); }
bool is_mount_machine(const cm::AnimMachine& m) { return find_state(m, "Mount Ground Moving") && !find_state(m, "Ground Downed"); }

int move_clip(const MoveSetup& setup, uint64_t sequence, bool loops, bool* stand_in) {
    if (stand_in) *stand_in = false;
    if (!sequence) return -1;
    // The whole name has to be the same: an empty letter of a name stands for itself.
    constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
    const uint64_t want = fill_stance(sequence, setup.stance);
    // One name can have parts (4 an intro, 8 a loop, 12 an outro); the plain one goes first.
    const auto rank = [loops](uint64_t token) {
        const uint64_t part = token >> 60;
        return part == 0 ? 0 : part == (loops ? 8u : 4u) ? 1 : part == (loops ? 4u : 8u) ? 2 : 3;
    };
    int best = -1;
    for (size_t i = 0; i < setup.clips.size(); ++i) {
        const uint64_t token = setup.clips[i].token;
        if ((token & kName) != (want & kName)) continue;
        if (best < 0 || rank(token) < rank(setup.clips[static_cast<size_t>(best)].token)) best = static_cast<int>(i);
    }
    if (best >= 0) return best;
    for (const cm::AnimFallback& f : setup.fallbacks) {
        if (f.source != want) continue;
        for (const uint64_t target : f.targets)
            for (size_t i = 0; i < setup.clips.size(); ++i)
                if (setup.clips[i].token == target) {
                    if (stand_in) *stand_in = true;
                    return static_cast<int>(i);
                }
        break;
    }
    return -1;
}

std::vector<uint64_t> move_sequences(const cm::AnimMachine& machine, const std::vector<std::shared_ptr<const BlendTree>>& trees,
                                     char stance, bool travels) {
    std::vector<uint64_t> out;
    const auto add = [&](uint64_t sequence) {
        if (!sequence) return;
        const uint64_t t = fill_stance(sequence, stance);
        if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    };
    const uint64_t letter = static_cast<uint64_t>(stance - 'a' + 1);
    const auto of = [&](const std::vector<cm::AnimMachineAction>& plain, const std::vector<cm::AnimMachineActionVariant>* variants) {
        for (const cm::AnimMachineAction& a : plain)
            if (a.kind == cm::AnimMachineAction::PlayAnimation) add(a.sequence);
        if (!variants) return;
        for (const cm::AnimMachineActionVariant& v : *variants)
            if (v.token == letter)
                for (const cm::AnimMachineAction& a : v.actions)
                    if (a.kind == cm::AnimMachineAction::PlayAnimation) add(a.sequence);
    };
    const bool mount = is_mount_machine(machine);
    const auto reached = [mount, travels](const std::string& n) {
        if (travels && (starts_with(n, "Own ") || starts_with(n, "Mount Water"))) return true;
        if (mount) return starts_with(n, "Mount Ground") || starts_with(n, "Mount Air");
        if (travels && (n == "Water Idle" || n == "Water Surface Idle" || starts_with(n, "Water Swim") ||
                        starts_with(n, "Water Surface Swim") || (starts_with(n, "Air Glide") && !starts_with(n, "Air Glide Boost"))))
            return true;
        return n == "Ground Idle" || n == "Ground Alert" || n == "Ground Fidget" || starts_with(n, "Ground Turn") ||
               starts_with(n, "Ground Walk") || starts_with(n, "Ground Run") || starts_with(n, "Ground Sprint") ||
               (starts_with(n, "Air Jump") && !starts_with(n, "Air Jump Prepare")) ||
               (starts_with(n, "Air Fall") && n != "Air Fall Tumble");
    };
    for (const cm::AnimMachineState& s : machine.states) {
        if (!reached(s.name)) continue;
        of(s.actions, nullptr);
        for (const cm::AnimMachineStateVariant& v : s.variants)
            if (v.token == letter) of(v.actions, nullptr);
        for (const cm::AnimMachineTransition& t : s.transitions)
            if (reached(t.targetStateName)) of(t.actions, &t.variants);
    }
    for (const auto& t : trees)
        for (const TreeNode& n : t->nodes)
            if (n.kind <= 2) add(n.token);
    return out;
}

MoveDir MoveInput::direction() const {
    const int f = (forward ? 1 : 0) - (back ? 1 : 0), l = (left ? 1 : 0) - (right ? 1 : 0);
    if (f > 0) return l > 0 ? MoveDir::ForwardLeft : l < 0 ? MoveDir::ForwardRight : MoveDir::Forward;
    if (f < 0) return l > 0 ? MoveDir::BackLeft : l < 0 ? MoveDir::BackRight : MoveDir::Back;
    return l > 0 ? MoveDir::Left : l < 0 ? MoveDir::Right : MoveDir::Forward;
}

// ------------------------------------------------------------------ runner --

MoveRunner::MoveRunner(MoveSetup setup, uint32_t seed)
    : setup_(std::move(setup)), random_(seed), clock_(cw::kFootStep), seed_(seed) {
    mount_ = setup_.machine && is_mount_machine(*setup_.machine);
    input.speed = setup_.machine && is_player_machine(*setup_.machine) ? cw::kFootRun : setup_.gaits.run;
    if (!mount_) return;
    clock_ = cw::StepClock(cw::MountMover::kStep);
    ride_ = std::make_unique<cw::MountMover>(setup_.mount);
}

void MoveRunner::note(const std::string& text) {
    if (std::find(notes_.begin(), notes_.end(), text) == notes_.end()) notes_.push_back(text);
}

void MoveRunner::jump() {
    if (air_ != Air::Ground) return;
    if (mount_ && !ride_->jump()) return drop();
    if (!mount_) foot_.jump();
    air_ = Air::Up;
}
void MoveRunner::drop() {
    if (air_ == Air::Down) return;
    air_ = Air::Down;
    height_ = std::max(0.0f, input.fall);
    landing_ = landing_name(input.fall);
}

std::string MoveRunner::wanted() const {
    if (mount_) {
        if (air_ == Air::Up) return "Mount Air Jump";
        if (air_ == Air::Down)
            return input.slope > 40.0f ? "Mount Air Pitch Up" : input.slope < -10.0f ? "Mount Air Pitch Down" : "Mount Air Fall";
        return input.moving() ? "Mount Ground Moving" : "Mount Ground Idle";
    }
    const bool moving = input.moving() && input.speed > kNearSpeed;
    const std::string way = moving ? std::string(" ") + kDirections[static_cast<size_t>(input.direction())] : std::string();
    if (air_ == Air::Up) return "Air Jump" + way;
    if (air_ == Air::Down) return "Air Fall" + way;
    if (moving) return gait_state(input.speed, input.direction(), setup_.gaits);
    if (input.turnLeft != input.turnRight) return input.turnLeft ? "Ground Turn Left" : "Ground Turn Right";
    if (fidgetIn_ <= 0.0f && find_state(*setup_.machine, "Ground Fidget")) return "Ground Fidget";
    return input.alert ? "Ground Alert" : "Ground Idle";
}

// The state of that name, or the nearest the machine has. Only a run for a sprint is the game's own.
std::string MoveRunner::stand_in_state(const std::string& name) {
    const auto has = [&](const std::string& n) { return find_state(*setup_.machine, n) != nullptr; };
    if (has(name)) return name;
    std::vector<std::string> other;
    if (starts_with(name, "Water Surface")) other = {"Water Surface Swim Forward", "Water Swim Forward", "Water Idle"};
    else if (starts_with(name, "Water")) other = {"Water Swim Forward", "Water Idle"};
    else if (starts_with(name, "Air Glide")) other = {"Air Glide", "Air Fall"};
    if (starts_with(name, "Ground Sprint")) {
        const std::string run = "Ground Run" + name.substr(13);
        if (has(run)) return run;
        other = {run};
    }
    const auto gait = [&](const char* g) { return std::string("Ground ") + g + " Forward"; };
    if (starts_with(name, "Ground Sprint") || starts_with(name, "Ground Run"))
        other.insert(other.end(), {gait("Run"), gait("Walk")});
    else if (starts_with(name, "Ground Walk"))
        other.insert(other.end(), {name.find("Backward") != std::string::npos ? "Ground Walk Backward" : gait("Walk"),
                                   gait("Walk"), gait("Run")});
    else if (starts_with(name, "Air Jump")) other = {"Air Jump", "Air Fall"};
    else if (starts_with(name, "Air Fall")) other = {"Air Fall"};
    else if (starts_with(name, "Mount Air")) other = {"Mount Air Fall", "Mount Air Jump"};
    other.insert(other.end(), {mount_ ? "Mount Ground Idle" : "Ground Idle"});
    for (const std::string& n : other)
        if (has(n)) {
            note("This model has no \"" + name + "\". You see \"" + n + "\".");
            return n;
        }
    return state_;
}

const std::vector<cm::AnimMachineAction>& MoveRunner::for_stance(const std::vector<cm::AnimMachineAction>& plain,
                                                                 const std::vector<cm::AnimMachineActionVariant>& variants) const {
    const uint64_t letter = static_cast<uint64_t>(setup_.stance - 'a' + 1);
    for (const cm::AnimMachineActionVariant& v : variants)
        if (v.token == letter) return v.actions;
    return plain;
}

bool MoveRunner::play(const std::vector<cm::AnimMachineAction>& actions, bool change, Options& options) {
    bool any = false;
    for (const cm::AnimMachineAction& a : actions) {
        switch (a.kind) {
        case cm::AnimMachineAction::SetAnimationOptions:
            if (a.blendInTime >= 0.0f) options.in = a.blendInTime;
            if (a.blendOutTime >= 0.0f) options.out = a.blendOutTime;
            options.keepPlace = (a.flags & 1) != 0;
            break;
        case cm::AnimMachineAction::SetRotation:
            yawAsked_ = near_angle(2.0f * std::atan2(a.rotation[2], a.rotation[3]) * kDegrees, 0.0f);
            leanAsked_ = near_angle(2.0f * std::atan2(a.rotation[0], a.rotation[3]) * kDegrees, 0.0f);
            break;
        case cm::AnimMachineAction::PlayAnimation: {
            const bool once = (a.flags & 0x10) != 0;
            bool stand_in = false;
            const int clip = move_clip(setup_, a.sequence, !once, &stand_in);
            if (clip < 0) {
                note("The model has no clip for \"" + plain_name(fill_stance(a.sequence, setup_.stance)) + "\".");
                break;
            }
            const MoveClip& c = setup_.clips[static_cast<size_t>(clip)];
            Voice v;
            v.clip = clip;
            v.once = once;
            v.change = change;
            v.in = options.in >= 0.0f ? options.in : std::max(0.0f, a.blendInTime);
            v.yaw = yawAsked_;
            v.lean = leanAsked_;
            v.gait = !change && !once && c.speed > kNearSpeed && starts_with(state_, "Ground") && !starts_with(state_, "Ground Turn");
            if ((options.keepPlace || (a.flags & 8)) && !voices_.empty()) {
                const Voice& old = voices_.back();
                const float length = setup_.clips[static_cast<size_t>(old.clip)].duration;
                if (length > 0.0f) v.time = std::fmod(old.time, length) / length * c.duration;
            }
            if (voices_.empty() && trees_.empty()) v.in = 0.0f;
            status_.blendIn = v.in;
            status_.blendOut = options.out >= 0.0f ? options.out : std::max(0.0f, a.blendOutTime);
            voices_.push_back(v);
            options = {};
            yawAsked_ = leanAsked_ = 0.0f;
            any = true;
            break;
        }
        case cm::AnimMachineAction::PlayBlendTree: {
            const auto hit = std::find_if(setup_.trees.begin(), setup_.trees.end(), [&](const auto& t) {
                return std::memcmp(t->id.data(), a.blendTree, sizeof a.blendTree) == 0;
            });
            if (hit == setup_.trees.end()) {
                note("A blend tree of this state could not be read.");
                break;
            }
            // What lies over the rest goes on from one state to the next.
            const bool runs = (*hit)->layer == 4 && std::any_of(trees_.begin(), trees_.end(), [&](const Tree& t) {
                                  return t.tree == *hit && !t.run->ending();
                              });
            any = true;
            if (runs) break;
            Tree t;
            t.tree = *hit;
            t.change = change;
            t.run = std::make_unique<TreeRun>(**hit, setup_.clips, [this](uint64_t token) { return move_clip(setup_, token, false); },
                                              ++seed_);
            status_.blendIn = a.blendInTime >= 0.0f ? a.blendInTime : t.tree->blendIn;
            status_.blendOut = status_.blendIn;
            trees_.push_back(std::move(t));
            break;
        }
        default: note("A step of this state is not played: it belongs to a rider."); break;
        }
    }
    return any;
}

void MoveRunner::start_state() {
    waiting_ = false;
    const cm::AnimMachineState* s = find_state(*setup_.machine, state_);
    if (!s) return;
    const uint64_t letter = static_cast<uint64_t>(setup_.stance - 'a' + 1);
    const std::vector<cm::AnimMachineAction>* actions = &s->actions;
    for (const cm::AnimMachineStateVariant& v : s->variants)
        if (v.token == letter) actions = &v.actions;

    // What the last state laid over the rest and this one does not.
    const auto names = [&](const Tree& t) {
        return std::any_of(actions->begin(), actions->end(), [&](const cm::AnimMachineAction& a) {
            return a.kind == cm::AnimMachineAction::PlayBlendTree && std::memcmp(t.tree->id.data(), a.blendTree, 16) == 0;
        });
    };
    const bool plays_tree = std::any_of(actions->begin(), actions->end(), [](const cm::AnimMachineAction& a) {
        return a.kind == cm::AnimMachineAction::PlayBlendTree;
    });
    for (Tree& t : trees_)
        if (!t.change && (!plays_tree || t.tree->layer == 4) && !names(t)) t.run->end(t.tree->blendIn);
    const float in = status_.blendIn, out = status_.blendOut;
    const bool keep = !status_.transition.empty();
    play(*actions, false, next_);
    next_ = {};
    if (keep && status_.changing) {   // the figures on show are the transition's
        status_.blendIn = in;
        status_.blendOut = out;
    }
}

void MoveRunner::enter(const std::string& name, const std::string& asked) {
    const cm::AnimMachineState* from = find_state(*setup_.machine, state_);
    const cm::AnimMachineTransition* t = from ? find_transition(*from, name, asked) : nullptr;
    const std::string last = state_;
    state_ = name;
    stateAge_ = 0.0f;
    if (name == "Ground Idle" || name == "Ground Alert") fidgetIn_ = std::uniform_real_distribution<float>(kFidgetLeast, kFidgetMost)(random_);
    status_.state = name;
    status_.transition.clear();
    status_.transitionName.clear();
    status_.changing = false;
    notes_.clear();
    next_ = {};
    yawAsked_ = leanAsked_ = 0.0f;
    waiting_ = false;
    if (!t) return start_state();

    status_.transition = last + " to " + name;
    status_.transitionName = t->name;
    const size_t voices = voices_.size(), trees = trees_.size();
    play(for_stance(t->actions, t->variants), true, next_);
    if (voices_.size() > voices) {
        // Its clip first, then the state's own.
        waiting_ = status_.changing = true;
        handOver_ = status_.blendOut;
        next_ = {};
        if (handOver_ > 0.0f) next_.in = handOver_;
        return;
    }
    status_.changing = trees_.size() > trees;
    if (next_.in >= 0.0f) status_.blendIn = next_.in;
    start_state();
}

// One step up or down, @p moved inches with the speed @p up after it. At the top of a jump the
// ground is put MoveInput::fall inches under it.
void MoveRunner::rise(float moved, float up, float pull) {
    if (air_ == Air::Up) {
        if (up > 0.0f) return;
        drop();
        moved = pull > 0.0f ? -up * up / (2.0f * pull) : 0.0f;   // what it fell since the top
    }
    height_ += moved;
    if (height_ <= 0.0f) air_ = Air::Ground;
}

void MoveRunner::walk() {
    cw::FootInput in;
    in.forward = input.forward;
    in.back = input.back;
    in.left = input.left;
    in.right = input.right;
    in.speed = input.speed;
    footBefore_[0] = foot_.speed[0];
    footBefore_[1] = foot_.speed[1];
    constexpr float level[3] = {0.0f, 0.0f, 1.0f};
    const bool air = air_ != Air::Ground;
    foot_.step(in, air ? cw::Footing::Air : cw::Footing::Ground, level);
    if (!air) return;
    rise(foot_.moved[2], foot_.speed[2], cw::kGravity);
    if (air_ == Air::Ground) foot_.speed[2] = 0.0f;
}

// A mount can't speed up sideways on the ground: it turns to where the keys point and runs, or
// backs up with its tail that way.
float MoveRunner::mount_heading(float& forward, float& back) const {
    const cw::FootWish wish = cw::foot_wish(input.forward, input.back, input.left, input.right, 1.0f);
    forward = back = 0.0f;
    if (!wish.any || input.throttle <= 0.0f) return heading_;
    const bool backs = input.back && !input.forward;
    (backs ? back : forward) = 1.0f;
    return backs ? near_angle(wish.angle - 180.0f, 0.0f) : wish.angle;
}

void MoveRunner::ride() {
    const float dt = clock_.step();
    cw::MountInput in;
    const float to = mount_heading(in.forward, in.back);
    const float left = near_angle(to - heading_, 0.0f), most = ride_->value(param::kTurnTop) * dt;
    heading_ = near_angle(heading_ + std::clamp(left, -most, most), 0.0f);
    const float share = std::clamp(input.turnShare, 0.0f, 1.0f);
    if (input.turnLeft != input.turnRight) (input.turnLeft ? in.turnLeft : in.turnRight) = share;
    else if (std::fabs(left) > most) (left > 0.0f ? in.turnLeft : in.turnRight) = 1.0f;
    in.walk = input.walk;
    in.place = air_ == Air::Up ? cw::MountPlace::Jumping : air_ == Air::Down ? cw::MountPlace::Falling : cw::MountPlace::Ground;
    in.slope = input.slope * std::cos(heading_ / kDegrees);
    if (input.throttle < 1.0f) {
        const cw::MountNumbers& n = setup_.numbers;
        in.most = input.throttle * (in.back > 0.0f ? n.back : input.walk ? n.walk : n.forward);
    }
    const float before = ride_->up();
    ride_->step(in, dt);
    if (air_ == Air::Ground) return;
    rise(0.5f * (before + ride_->up()) * dt, ride_->up(), ride_->value(param::kPull));
    if (air_ == Air::Ground) ride_->land();
}

void MoveRunner::move(float dt) {
    if (state_ == "Ground Idle" || state_ == "Ground Alert" || state_ == "Ground Fidget") fidgetIn_ -= dt;
    else fidgetIn_ = kFidgetLeast;   // the next idle sets it by chance
    for (int due = clock_.add(dt); due > 0; --due) mount_ ? ride() : walk();
    if (!mount_) {
        const float t = clock_.part();
        status_.ahead = footBefore_[0] + (foot_.speed[0] - footBefore_[0]) * t;
        status_.aside = footBefore_[1] + (foot_.speed[1] - footBefore_[1]) * t;
        status_.speed = std::hypot(status_.ahead, status_.aside);
        return;
    }
    for (int id = 0; id < param::kCount; ++id) {
        const cw::MountRange r = ride_->range(id);
        params_.at[static_cast<size_t>(id)] = {r.low, r.top, r.value};
    }
    const float c = std::cos(heading_ / kDegrees), s = std::sin(heading_ / kDegrees);
    params_.wears = [this](const std::string& name) { return ride_->wears(name); };
    status_.ahead = ride_->forward() * c - ride_->left() * s;
    status_.aside = ride_->forward() * s + ride_->left() * c;
    status_.speed = std::hypot(status_.ahead, status_.aside);
    status_.turn = ride_->turn();
}

void MoveRunner::mix() {
    layers_.clear();
    still_.clear();
    float left = 1.0f, all = 0.0f, yaw = 0.0f, first_yaw = 0.0f, lean = 0.0f;
    bool first = true;
    const auto add = [&](const MoveLayer& whole, float weight) {
        const MoveLayer l = clip_part(setup_.clips, whole);
        if (weight <= 0.0005f) {
            if (l.additive) still_.push_back({l.clip, l.time, 0.0f, true});
            return;
        }
        for (MoveLayer& have : layers_)   // the same clip at the same place, from two steps
            if (have.clip == l.clip && have.additive == l.additive && std::fabs(have.time - l.time) < 1e-4f) {
                have.weight += weight;
                return;
            }
        layers_.push_back({l.clip, l.time, weight, l.additive});
    };
    float tilt_up = 0.0f, tilt_down = 0.0f, tilt_side = 0.0f;
    bool tilted = false;
    const auto trees = [&](bool change) {
        for (auto t = trees_.rbegin(); t != trees_.rend(); ++t) {
            if (t->change != change) continue;
            for (const MoveLayer& l : t->run->layers()) {
                add(l, l.additive ? l.weight : l.weight * left);
                if (!l.additive) all += l.weight * left;
            }
            for (const MoveLayer& l : t->run->still()) still_.push_back(clip_part(setup_.clips, l));
            if (!tilted && t->tree->layer != 4) {
                tilt_down = t->run->tilt_forward();
                tilt_up = t->run->tilt_back();
                tilt_side = t->run->tilt_side();
                if (t->run->tilt_stiffness() > 0.0f) tiltStiffness_ = t->run->tilt_stiffness();
                tilted = true;
            }
            left *= 1.0f - t->run->cover();
        }
    };
    trees(true);
    trees(false);
    for (auto v = voices_.rbegin(); v != voices_.rend(); ++v) {
        const float a = v->in > 0.0f ? std::min(1.0f, v->age / v->in) : 1.0f;
        const float w = a * left;
        if (first) first_yaw = v->yaw;
        first = false;
        add({v->clip, v->time, 0.0f, setup_.clips[static_cast<size_t>(v->clip)].additive}, w);
        all += w;
        yaw += w * near_angle(v->yaw, first_yaw);
        lean += w * v->lean;
        left *= 1.0f - a;
    }
    yaw_ = (all > 0.0f ? yaw / all : 0.0f) + heading_;
    leans_ = all > 0.0f ? lean / all : 0.0f;
    if (all > 0.0f)
        for (MoveLayer& l : layers_)
            if (!l.additive) l.weight /= all;
    std::stable_sort(layers_.begin(), layers_.end(), [](const MoveLayer& a, const MoveLayer& b) {
        return a.additive != b.additive ? !a.additive : a.weight > b.weight;
    });
    // The hill goes up ahead. A mount that turned to a side stands across it.
    const bool stands = mount_ && air_ == Air::Ground;
    pitch_.asked = stands ? std::clamp(input.slope * std::cos(heading_ / kDegrees), -tilt_down, tilt_up) : 0.0f;
    roll_.asked = stands ? std::clamp(input.slope * std::sin(heading_ / kDegrees), -tilt_side, tilt_side) : 0.0f;
}

void MoveRunner::Tilt::follow(float stiffness, float dt) {
    // The exact way of a spring with just enough drag, so the length of a picture changes nothing.
    const float quick = std::sqrt(stiffness), off = at - asked, push = speed + quick * off, left = std::exp(-quick * dt);
    at = asked + (off + push * dt) * left;
    speed = (speed - quick * push * dt) * left;
}

void MoveRunner::step(float dt) {
    if (!setup_.machine || setup_.machine->states.empty()) return;
    dt = std::max(0.0f, dt);
    const bool was_down = air_ == Air::Down;
    move(dt);
    const bool landed = was_down && air_ == Air::Ground;
    go_on(wanted(), landed ? &landing_ : nullptr, dt);
    if (landed) landing_.clear();
}

void MoveRunner::drive(const MoveDrive& d, float dt) {
    if (!setup_.machine || setup_.machine->states.empty()) return;
    dt = std::max(0.0f, dt);
    const bool idle = d.state == "Ground Idle";
    if (state_ == "Ground Idle" || state_ == "Ground Fidget") fidgetIn_ -= dt;
    else fidgetIn_ = kFidgetLeast;
    params_.wears = nullptr;
    if (d.mover) {
        for (int id = 0; id < param::kCount; ++id) {
            const cw::MountRange r = d.mover->range(id);
            params_.at[static_cast<size_t>(id)] = {r.low, r.top, r.value};
        }
        params_.wears = [mover = d.mover](const std::string& name) { return mover->wears(name); };
    }
    air_ = d.grounded ? Air::Ground : Air::Down;
    input.slope = d.grounded ? d.slope : 0.0f;
    status_.ahead = status_.speed = d.speed;
    status_.aside = 0.0f;
    status_.turn = d.turn;
    go_on(idle && fidgetIn_ <= 0.0f && find_state(*setup_.machine, "Ground Fidget") ? "Ground Fidget" : d.state,
          d.landed ? &d.landing : nullptr, dt);
}

void MoveRunner::go_on(const std::string& want, const std::string* landing, float dt) {
    stateAge_ += dt;
    if (want != asked_ || state_.empty()) {
        // Seconds since the last state started, before the notes of the new one are made.
        const std::string named = landing ? *landing : stateAge_ < kLightweightSeconds ? "Lightweight" : "";
        std::vector<std::string> notes = std::move(notes_);
        notes_.clear();
        const std::string next = stand_in_state(want);
        std::vector<std::string> why = std::move(notes_);
        notes_ = std::move(notes);
        asked_ = want;
        if (next != state_) {
            enter(next, named);
            for (const std::string& n : why) note(n);
        }
    }

    for (Voice& v : voices_) {
        const MoveClip& c = setup_.clips[static_cast<size_t>(v.clip)];
        v.rate = v.gait && status_.speed > kNearSpeed ? std::clamp(status_.speed / c.speed, 0.4f, 2.5f) : v.rate;
        v.age += dt;
        advance_clip(setup_.clips, v.clip, v.time, dt * v.rate, !v.once);
    }
    if (waiting_ && !voices_.empty()) {
        const Voice& v = voices_.back();
        const float length = setup_.clips[static_cast<size_t>(v.clip)].duration;
        const float over = length - std::min(handOver_, length * 0.9f);
        if (v.time >= over || v.age >= over) start_state();   // by its age too: one that goes round has no end
    }
    if (state_ == "Ground Fidget" && !waiting_ && !voices_.empty()) {
        const Voice& v = voices_.back();
        const float over = setup_.clips[static_cast<size_t>(v.clip)].duration - 0.25f;
        if (v.time >= over || v.age >= over)
            fidgetIn_ = 1.0f;   // over: the next step asks for the state it came from
    }
    bool waits = false;
    for (Tree& t : trees_) {
        t.run->step(dt, params_);
        for (const uint64_t m : t.run->missing()) note("The model has no clip for \"" + plain_name(m) + "\".");
        waits = waits || t.run->waits_on_skill();
    }
    if (status_.changing && !waiting_) {
        const bool tree = std::any_of(trees_.begin(), trees_.end(), [](const Tree& t) { return t.change && !t.run->gone(); });
        const bool clip = std::any_of(voices_.begin(), voices_.end(), [](const Voice& v) { return v.change; });
        status_.changing = tree || clip;
    }
    mix();
    // Some trees play nothing at all for some ways to move. The last pose with a clip goes on then:
    // a figure without one would stand as its rig was built.
    const bool empty = std::none_of(layers_.begin(), layers_.end(), [](const MoveLayer& l) { return !l.additive; });
    if (empty) {
        for (MoveLayer& l : last_) advance_clip(setup_.clips, l.clip, l.time, dt, true);
        layers_.insert(layers_.begin(), last_.begin(), last_.end());
        emptyFor_ += dt;
    } else {
        last_.assign(layers_.begin(), std::find_if(layers_.begin(), layers_.end(), [](const MoveLayer& l) { return l.additive; }));
        emptyFor_ = 0.0f;
    }

    // Let go of what lies wholly under something else.
    for (size_t i = voices_.size(); i-- > 0;) {
        const Voice& v = voices_[i];
        if (v.in <= 0.0f || v.age >= v.in) {
            voices_.erase(voices_.begin(), voices_.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    bool hidden = false;
    for (size_t i = trees_.size(); i-- > 0;) {
        Tree& t = trees_[i];
        const bool state_tree = !t.change && t.tree->layer != 4;
        if (t.run->gone() || (state_tree && hidden)) {
            trees_.erase(trees_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (state_tree && !t.run->ending() && t.run->cover() >= 0.999f) hidden = true;
    }
    if (hidden) voices_.clear();
    pitch_.follow(tiltStiffness_, dt);
    roll_.follow(tiltStiffness_, dt);
    status_.notes = notes_;
    if (waits) status_.notes.push_back("A part of this waits on a skill. Here it plays as if that skill is off.");
    if (emptyFor_ > 0.1f) status_.notes.push_back("The game's tree plays nothing here. You see the clip before it.");
    status_.trees.clear();
    for (const Tree& t : trees_) status_.trees.push_back(t.tree->name);
}

}  // namespace castlemist::ripper
