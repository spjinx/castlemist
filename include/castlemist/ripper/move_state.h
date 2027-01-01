/// @file
/// @brief What a model does when it moves, as the game picks it: the state from the way it
///        moves and its speed, the named transition into it, and the clips that play.
/// @ingroup ripper
///
/// The rules are read in the game's program (docs/research/gw2-proofs-movement.md). A
/// MoveRunner holds one animation machine and plays it: on foot by its states' clips, on a
/// mount by its blend trees (castlemist/ripper/move_tree.h). No window, no archive, no clock.
///
/// How fast it goes, turns, jumps and falls comes from the game's numbers too: the movers of
/// castlemist/world/mover.h (docs/research/gw2-movement-numbers.md).
///
/// Ours, not the game's:
///   - on foot a clip plays as fast as the ground passes;
///   - when a clip on the way to a state hands over to the state's own clip;
///   - a mount with a key to the side turns that way and runs (likely the game's too);
///   - which state stands in when a machine lacks one (MoveStatus::notes says so).

#pragma once

#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ripper/move_tree.h"
#include "castlemist/world/mover.h"

#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::ripper {

/// Speeds on the ground in inches a second: under `run` it walks, from `sprint` on it sprints.
struct GaitLimits {
    float run = 105.0f;
    float sprint = 280.0f;
};
/// A creature's limits: it runs from its walking speed + 20 on, and sprints from a limit of its
/// own on, or from 0.6 of its running speed when it has none (@p sprint_limit 0).
GaitLimits creature_gaits(float walk_speed, float run_speed, float sprint_limit = 0.0f);

/// The eight directions, in the order of the program's tables.
enum class MoveDir { Forward, ForwardLeft, Left, BackLeft, Back, BackRight, Right, ForwardRight };

/// The state a gait and a direction ask for: backward always walks, sideways never sprints.
/// @p speed 0 is not standing still: that is ground_state()'s to say.
std::string gait_state(float speed, MoveDir dir, const GaitLimits& limits);

/// "Land" for a fall of 32 to 400 inches, "Land Hard" from 400 on, "" under 32.
std::string landing_name(float fall_inches);
constexpr float kFallNone = 32.0f, kFallHard = 400.0f;
/// A state that starts this soon after the last one asks for the "Lightweight" transition.
constexpr float kLightweightSeconds = 2.0f;

const castlemist::model::AnimMachineState* find_state(const castlemist::model::AnimMachine& machine, const std::string& name);
/// @brief The transition of @p from into @p target named @p name. Failing that "Land" for a
///        "Land Hard", then the one without a name. Null = none.
const castlemist::model::AnimMachineTransition* find_transition(const castlemist::model::AnimMachineState& from,
                                                                const std::string& target, const std::string& name);

/// A machine of the player's own body: it can be downed.
bool is_player_machine(const castlemist::model::AnimMachine& machine);
/// A mount's: it has mount states and is no player's (whose are the rider's).
bool is_mount_machine(const castlemist::model::AnimMachine& machine);

/// What a MoveRunner is made of.
struct MoveSetup {
    std::shared_ptr<const castlemist::model::AnimMachine> machine;
    std::vector<MoveClip> clips;
    std::vector<castlemist::model::AnimFallback> fallbacks;   ///< the game's stand-in list
    std::vector<std::shared_ptr<const BlendTree>> trees;      ///< the ones the machine names
    /// A mount's, and what it comes to on level ground (world::mount_numbers).
    std::shared_ptr<const castlemist::world::MountPackage> mount;
    castlemist::world::MountNumbers numbers;
    GaitLimits gaits;
    char stance = 'u';
};

/// The clip the setup plays for a name: the exact one, else the game's stand-ins, in the list's
/// order. -1 = none. @p stand_in gets whether it is one of those.
int move_clip(const MoveSetup& setup, uint64_t sequence, bool loops, bool* stand_in = nullptr);
/// Every name of @p machine that a MoveRunner may play, its trees' too, stance filled in.
/// @p travels: also the ones for water, gliding and a mount's own moves (castlemist/ripper/travel_figure.h).
std::vector<uint64_t> move_sequences(const castlemist::model::AnimMachine& machine,
                                     const std::vector<std::shared_ptr<const BlendTree>>& trees, char stance, bool travels = false);

/// What the person at the keys asks for.
struct MoveInput {
    bool forward = false, back = false, left = false, right = false;
    bool turnLeft = false, turnRight = false;
    bool walk = false;           ///< a mount: walk is switched on
    bool alert = false;          ///< in combat
    float speed = 0.0f;          ///< on foot: inches a second while a direction is held
    float throttle = 1.0f;       ///< a mount: share of its top speed, 0..1 (ours; a key is down or up)
    float turnShare = 1.0f;      ///< a mount: share of its top turning speed, 0..1
    float slope = 0.0f;          ///< degrees, up is positive
    float fall = 200.0f;         ///< inches the next landing falls

    bool moving() const { return (forward != back) || (left != right); }
    MoveDir direction() const;
};

/// What plays, in words.
struct MoveStatus {
    std::string state;            ///< "Ground Run Forward"
    std::string transition;       ///< the last one, "Ground Idle to Ground Run Forward"; "" = the machine has none
    bool changing = false;        ///< its clip or tree plays now
    std::string transitionName;   ///< "Land", "Lightweight"; "" = it has no name
    float blendIn = 0, blendOut = 0;  ///< seconds, of the transition or else of the state
    float speed = 0;              ///< inches a second over the ground
    float ahead = 0, aside = 0;   ///< its parts: forward and to the left are positive
    float turn = 0;               ///< degrees a second, left is positive
    std::vector<std::string> trees;   ///< the blend trees that run
    std::vector<std::string> notes;   ///< what differs from the game, in plain words
};

/// What the figure does when something else moves it: a walker on a map.
struct MoveDrive {
    std::string state;           ///< the state it asks for
    bool landed = false;         ///< it came down since the last step
    std::string landing;         ///< then: landing_name() of the fall
    float speed = 0;             ///< inches a second over the ground
    float turn = 0;              ///< degrees a second, left is positive
    float slope = 0;             ///< of the ground it stands on, degrees up ahead
    bool grounded = true;
    const castlemist::world::MountMover* mover = nullptr;   ///< a mount's: what its trees see
};

/// Plays a machine.
class MoveRunner {
public:
    explicit MoveRunner(MoveSetup setup, uint32_t seed = 1);

    MoveInput input;
    void jump();                 ///< up, then a fall of MoveInput::fall; the fall alone for a mount that can't jump
    void drop();                 ///< the fall alone
    bool in_air() const { return air_ != Air::Ground; }
    bool falling() const { return air_ == Air::Down; }

    void step(float dt);
    /// In place of step(): goes @p dt seconds on with what @p drive says.
    void drive(const MoveDrive& drive, float dt);

    bool mount() const { return mount_; }
    const MoveSetup& setup() const { return setup_; }
    const std::vector<MoveLayer>& layers() const { return layers_; }
    /// The additive ones that run with no weight (TreeRun::still()).
    const std::vector<MoveLayer>& still() const { return still_; }
    /// How far the whole figure is turned, degrees, left is positive (a state's SetRotation).
    float yaw() const { return yaw_; }
    /// How far it is tilted, degrees, nose up is positive.
    float pitch() const { return pitch_.at + leans_; }
    /// How far to a side, degrees, its left side down is positive.
    float roll() const { return roll_.at; }
    /// The parameters the trees see.
    const MoveParams& params() const { return params_; }
    const MoveStatus& status() const { return status_; }

private:
    enum class Air { Ground, Up, Down };
    struct Voice {               // one clip of a state or transition
        int clip = -1;
        float time = 0, rate = 1, in = 0, age = 0, yaw = 0, lean = 0;
        bool once = false, gait = false, change = false;
    };
    struct Tree {
        std::shared_ptr<const BlendTree> tree;
        std::unique_ptr<TreeRun> run;
        bool change = false;     // a transition's
    };
    struct Options {             // SetAnimationOptions: for the next clip only
        float in = -1, out = -1;
        bool keepPlace = false;
    };

    std::string wanted() const;
    std::string stand_in_state(const std::string& name);
    void enter(const std::string& name, const std::string& transition);
    void start_state();
    bool play(const std::vector<castlemist::model::AnimMachineAction>& actions, bool change, Options& options);
    const std::vector<castlemist::model::AnimMachineAction>& for_stance(
        const std::vector<castlemist::model::AnimMachineAction>& plain,
        const std::vector<castlemist::model::AnimMachineActionVariant>& variants) const;
    void move(float dt);
    /// Into the state @p want if it is not in it, then everything that plays goes on. @p landing: null = no landing.
    void go_on(const std::string& want, const std::string* landing, float dt);
    void walk();
    void ride();
    void rise(float moved, float up, float pull);
    float mount_heading(float& forward, float& back) const;
    void mix();
    void note(const std::string& text);

    MoveSetup setup_;
    std::minstd_rand random_;
    bool mount_ = false;
    std::string state_, asked_;
    std::deque<Voice> voices_;    // oldest first
    std::vector<Tree> trees_;     // oldest first
    MoveParams params_;
    Air air_ = Air::Ground;
    float height_ = 0;            // inches over the ground, of a fall
    castlemist::world::StepClock clock_;
    castlemist::world::FootMover foot_;
    float footBefore_[2] = {0, 0};   // its speed a step before: what shows is in between
    std::unique_ptr<castlemist::world::MountMover> ride_;
    float heading_ = 0;           // a mount's body, degrees from the way you look
    std::string landing_;         // the name the next landing asks for
    float stateAge_ = 100.0f;
    float fidgetIn_ = 1.0f;       // seconds; set anew with each idle
    bool waiting_ = false;        // a transition's clip plays; the state's own comes after it
    float handOver_ = 0;          // seconds before that clip's end
    Options next_;                // what the transition left for the state's clip
    float yawAsked_ = 0, leanAsked_ = 0;
    float leans_ = 0;             // nose up, of the states that say so (swimming up and down)
    /// A turn that follows as a spring and never swings past.
    struct Tilt {
        float at = 0, speed = 0, asked = 0;
        void follow(float stiffness, float dt);
    };
    float yaw_ = 0;
    Tilt pitch_, roll_;
    float tiltStiffness_ = 30.0f;
    std::vector<MoveLayer> still_;
    std::vector<MoveLayer> layers_, last_;   // last_: the ordinary ones, the last time there were any
    float emptyFor_ = 0;          // seconds without one
    MoveStatus status_;
    std::vector<std::string> notes_;   // of the state; the ones that come and go are added each step
    uint32_t seed_ = 1;
};

}  // namespace castlemist::ripper
