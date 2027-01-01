/// @file
/// @brief Traveler: getting around on a map as in the game - on foot with a glider, or on one of
///        the ten mounts with their own moves.
/// @ingroup world
///
/// It joins three things: MapWalker (what is under, beside and over the body), MountMover (how a
/// mount speeds up, turns and falls, with the game's own settings) and the moves, which the game
/// writes as small programs in its archive (docs/research/gw2-movement-numbers.md, chapter 4).
/// All numbers of the moves are in one place, src/world/travel_numbers.h.
/// No window and no archive: keys and a look direction go in; now() says what is moving, how fast
/// and what it is doing. That answer is meant for a camera or an animation too.
/// Places are in map space, up = -z.

#pragma once

#include "castlemist/world/map_walker.h"
#include "castlemist/world/mover.h"
#include "castlemist/world/updrafts.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace castlemist::world {

enum class Ride : uint8_t { Foot, Raptor, Springer, Skimmer, Jackal, Griffon, Beetle, Warclaw, Skyscale, Turtle, Skiff };
constexpr int kRides = 11;
/// English, for example "Roller beetle".
const char* ride_name(Ride ride);

/// What the archive says about one mount.
struct MountKit {
    std::shared_ptr<const MountPackage> package;   ///< null: not there, it can't be ridden
    float refill = 0;                              ///< energy it gets back in a second; 0 = not written down
};
struct TravelKit {
    std::array<MountKit, kRides> mounts;
    std::map<std::string, MountModifier> modifiers;   ///< by code name
    bool has(Ride ride) const { return ride == Ride::Foot || mounts[static_cast<size_t>(ride)].package; }
};

enum class Doing : uint8_t {
    Standing, Moving, Jumping, Falling, Swimming, Gliding,
    Leaping, Charging, HighJump, Hovering, Diving, Blinking, Flying, Flapping, Swooping,
    Drifting, Boosting, Dodging, Pouncing, Climbing, Dashing,
};
/// One or two words for a status line, for example "high jump".
const char* doing_name(Doing doing);

struct TravelInput {
    FootInput foot;              ///< the four keys and the look; its speed is for the feet alone
    bool walk = false;           ///< slowly
    float pitch = 0;             ///< degrees up it looks
    bool jump = false;           ///< these three as long as the key is down: jump, or the first move
    bool down = false;           ///< down, dive, drift
    bool move = false;           ///< the second move: blink, dodge, dash, gear
};

/// What is moving, at which speed, doing what.
struct TravelNow {
    Ride ride = Ride::Foot;
    Doing doing = Doing::Standing;
    MountPlace place = MountPlace::Ground;
    bool grounded = false;
    float feet[3] = {0, 0, 0};   ///< map space; of the mount when it rides one
    float heading = 0;           ///< degrees in the plane, east is 0, north 90
    float nose = 0;              ///< degrees up, for one that flies
    float speed = 0;             ///< over the ground, inches a second
    float up = 0;                ///< inches a second
    float turn = 0;              ///< degrees a second, left is positive
    uint32_t shakes = 0;         ///< how often this mount has shaken the view since it was got on
    float bar[2] = {-1, -1};     ///< energy left, 0..1; less than 0: it has no such bar
};

class Traveler {
public:
    /// @p index and @p water (null = none) must live as long as this.
    Traveler(const CollisionIndex* index, const WaterBody* water);
    ~Traveler();
    Traveler(Traveler&&) noexcept;
    Traveler& operator=(Traveler&&) noexcept;

    /// The mounts; until then there are only feet and the glider. Keeps the place.
    void equip(std::shared_ptr<const TravelKit> kit);
    /// The map's box, map-space x and y: nobody gets out of it.
    void border(const float lo[2], const float hi[2]);
    /// The map's updrafts: they carry the glider up.
    void updrafts(std::vector<Updraft> all);
    /// On the ground below @p at, on foot (MapWalker::stand). False when there is none.
    bool stand(const float at[3]);
    /// Hangs in the air there, on foot.
    void hang(const float at[3]);
    /// Gets on (or off) on the spot. False when that mount is not there, or a skiff without water.
    bool ride(Ride ride);
    /// @p seconds pass. A press shorter than a step still counts. What it did is in the result.
    WalkResult step(const TravelInput& in, double seconds);

    TravelNow now() const;
    Ride riding() const;
    const MapWalker& walker() const;
    /// What moves the mount, for its animation; null on foot.
    const MountMover* mover() const;
    /// Degrees the ground goes up ahead of a mount that runs on it.
    float slope() const;

private:
    struct State;
    std::unique_ptr<State> s_;
};

}  // namespace castlemist::world
