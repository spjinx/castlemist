/// @file
/// @brief How a character on foot and a mount move: keys, a look direction and the ground go in,
///        speed and way come out, one fixed step at a time.
/// @ingroup world
///
/// The rules and numbers are the game's, read in its program and archive
/// (docs/research/gw2-movement-numbers.md, sections 1 and 4). What is ours is marked "ours".
/// No window, no archive, no collision: who uses it says what is under the feet
/// (castlemist/world/map_walker.h does so on a map, a MoveRunner for the "Movement" panel).
///
/// Lengths are inches, speeds inches a second, angles degrees (left is positive). The plane is
/// the map's, seen from above: x east, y north. "up" is positive upward, in a map that is -z.

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::world {

/// Cuts any time into steps of one length, so that the result is the same at every frame rate.
class StepClock {
public:
    explicit StepClock(double step) : step_(step) {}
    /// How many steps are due after @p seconds more. A long stop counts as kLongest.
    int add(double seconds);
    /// How far into the next step the time is, 0..1: what to draw between two steps.
    float part() const { return static_cast<float>(left_ / step_); }
    float step() const { return static_cast<float>(step_); }
    void reset() { left_ = 0; }

    static constexpr double kLongest = 0.25;   ///< ours: seconds

private:
    double step_, left_ = 0;
};

// ---------------------------------------------------------------- on foot --

constexpr double kFootStep = 0.04;             ///< fixed in the program: seconds a step
constexpr float kGravity = 1300.0f;            ///< fixed in the program (0x1410aabc0)
constexpr float kFastestFall = 1024.0f;        ///< fixed in the program (0x1410d5000)
constexpr float kFootJumpHeight = 56.0f;       ///< fixed in the program (0x1410d7fc0)
constexpr float kFootSideways = 180.0f;        ///< fixed in the program (0x1410d5750): the most to the side
constexpr float kFootBackward = 105.0f;        ///< fixed in the program (0x1410d5750): the most backward
constexpr float kFootQuicker = 1600.0f;        ///< fixed in the program (0x1410d81e0): the most the speed changes in a second
constexpr float kFootGap = 0.95f;              ///< fixed in the program (0x1410d81e0): share of the missing speed a step adds
constexpr float kFootTwoKeys = 40.0f;          ///< fixed in the program (0x14128d9f0): how far two keys turn the way
constexpr float kFootEdgePull = 3.0f;          ///< fixed in the program (state "ground"): x the pull while nothing carries it but it is not in the air yet
constexpr float kSteepest = 50.0f;             ///< fixed in the program (0x141034f10): steeper ground can't be walked
// In water, from the character's states (gw2-engine-legs-and-collision.md, chapter 1).
constexpr float kWades = 40.0f;                ///< fixed in the program: with the feet less far under the surface it walks
constexpr float kFloats = 46.4f;               ///< fixed in the program: deeper than this it is under water
constexpr float kFloatsHigh = 41.6f;           ///< fixed in the program: a swimmer's feet come no nearer to the surface
constexpr float kSplash = 0.35f;               ///< fixed in the program: share of the fall that is left in the water
constexpr float kSwimGap = 0.75f, kSwimQuicker = 640.0f;   ///< fixed in the program: as kFootGap and kFootQuicker
/// The server sends these three; players measured them.
constexpr float kFootRun = 294.0f, kFootRunInCombat = 210.0f, kFootWalk = 80.0f;

/// The speed a jump of @p height starts with.
float jump_speed(float gravity, float height);

/// Where the keys want to go, and how fast.
struct FootWish {
    bool any = false;
    float angle = 0;     ///< from the way it looks
    float speed = 0;     ///< after the limits for sideways and backward
};
/// Opposite keys cancel out.
FootWish foot_wish(bool forward, bool back, bool left, bool right, float run_speed);

enum class Footing : uint8_t {
    Ground,   ///< stands or walks
    Edge,     ///< nothing carries it, but only since a moment: a strong pull keeps it on the way down
    Air,
};
/// @p up is the upward part of the ground's unit normal.
bool walkable(float normal_up);

struct FootInput {
    bool forward = false, back = false, left = false, right = false;
    float look[2] = {1, 0};      ///< unit, in the plane
    float speed = kFootRun;      ///< forward, inches a second
    float boost = 1.0f;          ///< ours: x every speed over the ground, to get around quickly
    // In water alone.
    float pitch = 0;             ///< degrees up it looks: under water "forward" goes there
    bool up = false, down = false;
};

/// The speed of a body on foot.
struct FootMover {
    float speed[3] = {0, 0, 0};  ///< x, y, up
    float moved[3] = {0, 0, 0};  ///< the way of the last step, same axes

    /// One step of kFootStep. @p normal is the ground's (x, y, up), unit; used on the ground alone.
    /// The keys count the same everywhere: also in the air it turns and stops at once.
    void step(const FootInput& in, Footing footing, const float normal[3]);
    void jump() { speed[2] = jump_speed(kGravity, kFootJumpHeight); }
    void stop() { *this = {}; }
};

// ----------------------------------------------------------------- mounts --

/// The parameters of a mount's movement, by the number the archive and the program use.
namespace param {
constexpr int kSpeed = 0x00, kSpeedAsked = 0x01, kTopSpeed = 0x02;
constexpr int kQuickerForward = 0x05, kQuickerBack = 0x07, kQuickerSide = 0x0a;
constexpr int kFrictionForward = 0x0b, kFrictionBack = 0x0c, kFrictionSide = 0x0d, kFrictionUp = 0x0e, kFrictionDown = 0x0f;
constexpr int kAirFriction = 0x10;
constexpr int kTurnAny = 0x11, kTurnLeft = 0x12, kTurnRight = 0x13, kTurnTop = 0x14, kTurnQuicker = 0x17, kTurnSlower = 0x18;
constexpr int kPitchUp = 0x19, kPitchDown = 0x1a, kPitchUpTop = 0x1b, kPitchDownTop = 0x1c;
constexpr int kJumpHeight = 0x21;
constexpr int kKept = 0x23;   // from this forward speed on it keeps what it has, also over its limit
constexpr int kForwardTop = 0x22, kBackTop = 0x26, kSideTop = 0x27, kUpTop = 0x28, kDownTop = 0x29;
constexpr int kForward = 0x2a, kBack = 0x2b, kSide = 0x2c, kLeft = 0x2d, kRight = 0x2e;
constexpr int kVertical = 0x2f, kUp = 0x30, kDown = 0x31;
constexpr int kAskForward = 0x32, kAskBack = 0x33, kAskLeft = 0x34, kAskRight = 0x35, kStopping = 0x36;
constexpr int kKeyForward = 0x37, kKeyBack = 0x38, kKeyLeft = 0x39, kKeyRight = 0x3a, kKeys = 0x3b;
constexpr int kKeyTurnLeft = 0x3c, kKeyTurnRight = 0x3d, kKeyTurn = 0x3e;
constexpr int kFallTop = 0x47, kPull = 0x48;   // terminal velocity, gravity
constexpr int kPullAlong = 0x49, kPullAcross = 0x4a;   // shares of the pull along the nose and across it
constexpr int kPitchControl = 0x4b, kHoverHeight = 0x4e, kHoverAsked = 0x4f;
constexpr int kRise = 0x5c;   // height over the ground it left
constexpr int kWalk = 0x5d;
constexpr int kSlip = 0x6d;    // degrees between the nose and the way it goes
constexpr int kEnergy = 0x73;  // energy it gets in one step of 0.04 s
constexpr int kSkims = 0x74;   // likely: more than half = the water carries it
constexpr int kDepth = 0x7d;   // under the water's surface
constexpr int kPushLimited = 0x82, kPushTop = 0x83;   // the keys push it forward no faster than this
constexpr int kCount = 0x87;
}  // namespace param

/// A value and the range it is cut to and is a share of.
struct MountRange {
    float low = 0, top = 0, value = 0;
};
/// One "Movement Settings" object (content type 305): a range for each parameter.
struct MountSettings {
    std::string name;
    std::array<MountRange, param::kCount> at{};

    const MountRange& operator[](int id) const { return at[static_cast<size_t>(id)]; }
    MountRange& operator[](int id) { return at[static_cast<size_t>(id)]; }
};

/// A curve of a "Movement Modifier" (type 303): one parameter sets or multiplies another.
struct MountCurve {
    uint32_t kind = 0;           ///< 0 straight, 1 S-curve, 3 power, 5 bell
    int input = 0, output = 0;
    float from = 0, to = 1;      ///< shares of the input's range the curve holds for
    float scale = 1, shiftX = 0, shiftY = 0, steepness = 1, weight = 1;
    bool plainRange = false;     ///< the input's range is the settings' own, not the one of now

    float at(float share) const;
};
struct MountFactor {
    int param = 0;
    float factor = 1;
    bool beforeCut = false;      ///< else it multiplies what was cut to the range
};
struct MountModifier {
    std::string name;
    std::vector<MountCurve> sets, multiplies;
    std::vector<MountFactor> factors;
};

enum class MountPlace : uint32_t { Ground = 0, Jumping = 1, Falling = 2, OnWater = 3, UnderWater = 4 };

struct MountCondition {
    /// Any other asks for an effect: false here.
    enum Kind : uint32_t { Place = 0, Walking = 3, Depth = 4, Mastery = 8, Modifier = 9, And = 10, Or = 11 };
    uint32_t kind = 0;
    uint32_t place = 0;
    bool negated = false;
    float depth = 0;                  ///< Depth: at least this far under water
    std::string modifier;             ///< Modifier: the name of the one that has to be on
    std::vector<MountCondition> of;   ///< And, Or
};
struct MountVariant {
    std::vector<MountCondition> when;   ///< all of them
    MountSettings settings;
    std::vector<MountModifier> modifiers;
};
/// How a mount moves (type 304): the first variant that holds, else the plain settings.
struct MountPackage {
    std::string name;
    uint32_t flags = 0;          ///< 4: friction as in the air on the ground too
    MountSettings settings;
    std::vector<MountModifier> always;
    std::vector<MountVariant> variants;
};

struct MountInput {
    float forward = 0, back = 0, left = 0, right = 0;   ///< how far a key is down, 0..1
    float turnLeft = 0, turnRight = 0;
    bool walk = false;
    MountPlace place = MountPlace::Ground;
    float slope = 0;             ///< degrees the nose points up; on the ground the ground's slope
    float most = 0;              ///< ours: a speed over the ground it does not pass; 0 = its own top alone
    // Only a rider's moves use the rest (castlemist/world/travel.h).
    bool carried = false;        ///< something holds it up that is no ground: it stands on the water
    bool slides = false;         ///< when it turns it keeps its way, and only friction brings it round
    float nose = 0;              ///< degrees up it wants to look, for a mount that flies
    float rise = 0;              ///< inches over the ground it left
    float depth = 0;             ///< inches under the water's surface
    float force[3] = {0, 0, 0};  ///< forward, left, up: added to the speed every 0.04 s
};

/// The mover of a mount. All masteries off and no skill on, unless told; no effect on.
class MountMover {
public:
    /// Ours: seconds a step. The program takes the time of a picture; short steps come to the same.
    static constexpr double kStep = 1.0 / 240.0;

    explicit MountMover(std::shared_ptr<const MountPackage> package);

    /// One step of @p dt seconds.
    void step(const MountInput& in, float dt = static_cast<float>(kStep));
    /// Off the ground with the speed for its jump height. False when it has none.
    bool jump();
    void land() { up_ = 0; }

    /// What every mastery adds counts from now on.
    void master() { masteries_ = true; }
    /// Modifiers that are on beside the package's own, in this order. They are not copied.
    void wear(std::vector<const MountModifier*> modifiers) { worn_ = std::move(modifiers); }
    /// The modifier of this code name is on: the package's own as things are now, or one it wears.
    bool wears(std::string_view name) const;
    /// Speed added at once (0x141439e80).
    void add(float forward, float left, float up) { ahead_ += forward, aside_ += left, up_ += up; }
    void set(float forward, float left, float up) { ahead_ = forward, aside_ = left, up_ = up; }
    /// A thrust took it to @p speed over the ground: until it has slowed down by itself no lower limit holds it.
    void allow(float speed) { allowed_ = speed; }
    void nose(float degrees) { nose_ = degrees; }

    float forward() const { return ahead_; }   ///< back is negative
    float left() const { return aside_; }      ///< right is negative
    float up() const { return up_; }
    float turn() const { return turn_; }       ///< degrees a second, left is positive
    float nose() const { return nose_; }       ///< degrees up; 0 for one that does not fly
    /// A parameter as it counts now: with its curves and factors, cut to its range.
    float value(int id) const;
    /// The range it is a share of now.
    MountRange range(int id) const;

private:
    struct Now {
        MountRange r;            // the range of now and the bare value
        float plainLow = 0, plainTop = 0;
        float added = 0;         // by a key
        float sum = 0, weight = 0;
        bool curves = false, alone = false;
        float before = 1, after = 1;
    };
    void pick(const MountInput& in);
    bool holds(const MountCondition& c, const MountInput& in) const;
    void evaluate();
    void ranges();
    Now& now(int id) { return now_[static_cast<size_t>(id)]; }

    std::shared_ptr<const MountPackage> package_;
    const MountSettings* settings_ = nullptr;
    const std::vector<MountModifier>* modifiers_ = nullptr;
    std::array<Now, param::kCount> now_{};
    std::vector<const MountModifier*> worn_;
    bool masteries_ = false;
    float ahead_ = 0, aside_ = 0, up_ = 0, turn_ = 0, nose_ = 0, allowed_ = 0;
    float ask_[4] = {0, 0, 0, 0};   // the speeds the keys ask for: forward, back, left, right
};

/// What a mount comes to on level ground, found by letting it run.
struct MountNumbers {
    float forward = 0, back = 0, walk = 0;   ///< top speeds
    float seconds = 0;                       ///< from standing to 99 % of the top speed
    float stopSeconds = 0, stopWay = 0;      ///< from the top speed to standing
    float turnStanding = 0, turnRunning = 0; ///< degrees a second
    float jump = 0;                          ///< inches, standing
};
MountNumbers mount_numbers(const std::shared_ptr<const MountPackage>& package);

}  // namespace castlemist::world
