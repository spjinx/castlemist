/// @file
/// @brief PathFollower: a creature that goes along points on a map, as the game moves everybody but you.
/// @ingroup world
///
/// Even speed along straight lines, an even turning rate, no body that bumps into things (docs/research/
/// gw2-engine-legs-and-collision.md chapter 3, gw2-engine-agents.md chapter 2). In the game the server finds the way;
/// here the points are the user's, so each new path is walked once in thought first: what can not be reached is said
/// (troubles()) and left out. There is no search for a way around.
///
/// Places are in map space, up = -z.

#pragma once

#include "castlemist/world/mover.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/water_body.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace castlemist::world {

/// What 18,241 of the game's 23,692 creatures walk at, and their usual running speed.
constexpr float kCreatureWalk = 80.0f, kCreatureRun = 240.0f;
constexpr float kOthersSteepest = 55.0f;    ///< fixed in the program: steeper ground carries nobody but you (you: kSteepest)
constexpr float kFallCounts = 280.0f;       ///< fixed in the program (0x14103dd90): slower than this down is no fall
constexpr float kSameFall = 0.25f;          ///< fixed in the program: seconds between two falls that count as one
constexpr float kJumpsToPath = 64.0f;       ///< fixed in the program: a new path that starts farther off is jumped to
constexpr float kLooksForGround = 48.0f;    ///< fixed in the program: how far over and under a point its ground may be

using PathPoint = std::array<float, 3>;

/// What it does after the last point.
enum class PathEnd : uint8_t { Back, Round };

struct PathRules {
    float speed = kCreatureWalk;   ///< along the ground, inches a second
    float turn = 240.0f;           ///< degrees a second. Ours: the server says it in the game
    float rest = 2.0f;             ///< seconds it stands where it turns back. Ours
    PathEnd end = PathEnd::Back;
    float height = 70.0f;          ///< the body's
    float step = 24.0f;            ///< the highest step it takes
    bool operator==(const PathRules&) const = default;
};

/// Why a point can not be reached.
enum class PathTrouble : uint8_t { None, NoGround, Wall, Steep, Height };
/// "a wall is in the way".
const char* path_trouble_words(PathTrouble trouble);

/// What is wrong at point @p point (from 0): it can not be reached from the one before it, or with
/// @p back from the one after it.
struct PathProblem {
    size_t point = 0;
    PathTrouble why = PathTrouble::None;
    bool back = false;
};

enum class PathDoing : uint8_t { Stands, Turns, Goes, Falls, Floats, Swims };

struct PathNow {
    float feet[3] = {0, 0, 0};
    float heading = 0;                ///< degrees in the plane, 0 = +x, 90 = +y: where it looks
    float speed = 0;                  ///< inches a second along the ground
    float down = 0;                   ///< of a fall
    float turn = 0;                   ///< degrees a second, left is positive
    float normal[3] = {0, 0, -1};     ///< of the ground under it; straight up in water and in the air
    bool grounded = true, swims = false;
    PathDoing doing = PathDoing::Stands;
};

/// What came of some time.
struct PathStep {
    bool landed = false;   ///< a fall ended
    float fell = 0;        ///< that deep
};

class PathFollower {
public:
    /// @p index and @p water (null: none) must live as long as this.
    explicit PathFollower(const CollisionIndex* index, const WaterBody* water = nullptr) : index_(index), water_(water) {}

    /// A path. On the same one with more points or other rules it goes on from where it is.
    void set(std::vector<PathPoint> points, const PathRules& rules);
    /// The ground is another now: looks again what can be reached.
    void look_again();
    PathStep step(double seconds);
    PathNow now() const;

    const std::vector<PathPoint>& points() const { return points_; }
    const PathRules& rules() const { return rules_; }
    /// How many of the points, from the first on, it gets to. Under two it stands.
    size_t reached() const { return reach_; }
    /// It comes to the last of those, but not back: it starts again at the first one each time.
    bool starts_again() const { return way_ == Way::Again; }
    /// Goes round and round. False with PathEnd::Round when the last point has no way to the first.
    bool goes_round() const { return way_ == Way::Round; }
    const std::vector<PathProblem>& problems() const { return problems_; }
    /// The way over the ground through the points it gets to, for a line on the map.
    const std::vector<PathPoint>& trail() const { return trail_; }
    /// How long that is, along the ground.
    float length() const { return length_; }

private:
    enum class Way : uint8_t { Stands, Back, Round, Again };
    enum class Phase : uint8_t { Rests, Turns, Goes };
    struct Floor {
        float z = 0, normal[3] = {0, 0, -1};
        bool holds = true, water = false;
    };
    struct Body {
        float at[3] = {0, 0, 0}, normal[3] = {0, 0, -1};
        float held = 0;                  // the z of the last ground that carried it
        float fall = 0, top = 0;         // speed down; the z it fell from
        float landed = kSameFall;        // seconds since it landed
        float over = 0;                  // seconds over no ground
        int still = 0;                   // steps on ground that does not carry it, without going down
        bool air = false, swims = false, falls = false;
    };
    std::optional<Floor> floor(float x, float y, float from) const;
    bool put(const PathPoint& p, Body& b) const;
    PathTrouble along(Body& b, const PathPoint& to, float way, float* jolt) const;
    PathTrouble drop(Body& b, float dt, PathStep* out) const;
    bool there(const Body& b, const PathPoint& to) const;
    PathTrouble leg(Body& b, const PathPoint& to, std::vector<PathPoint>* trail) const;
    void plan();
    void begin(bool stay);
    void next();
    void one(PathStep& out);

    const CollisionIndex* index_;
    const WaterBody* water_;
    std::vector<PathPoint> points_, trail_;
    std::vector<PathProblem> problems_;
    PathRules rules_;
    Way way_ = Way::Stands;
    size_t reach_ = 0, target_ = 0;
    float length_ = 0;
    bool back_ = false, begun_ = false, stuck_ = false;
    Phase phase_ = Phase::Goes;
    float rest_ = 0;
    Body body_;
    float before_[3] = {0, 0, 0};        // the feet a step ago, as they are drawn
    float jolt_ = 0;                     // what a stair's edge moved it at once and the picture still has to follow
    float heading_ = 0, headed_ = 0, turned_ = 0;   // where it looks, a step ago, the speed of it
    StepClock clock_{kFootStep};
};

}  // namespace castlemist::world
