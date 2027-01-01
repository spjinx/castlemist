/// @file
/// @brief What stands between the listener and a sound: walls and the water's surface make it dull
///        (docs/research/gw2-engine-sound.md, chapter 6, and gw2-proofs-sound.md, 4.2).
///
/// The rule is the game's: one ray at a time for each sound, each to a slightly other point. Four hits in a row
/// and the sound is behind a wall, one miss and it is not; the change takes 0.2 s. Ours are how far the points lie apart, that a thing
/// does not cover its own sound, and that walls nobody can see cover none. The game also counts a difference in
/// height, by an amount that is not known: left out here.
/// @ingroup world
#pragma once

#include "castlemist/world/sound_areas.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/water_body.h"
#include "castlemist/world/world_scene.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <random>
#include <unordered_map>
#include <vector>

namespace castlemist::world {

/// Rays go to sounds between these distances, in metres.
inline constexpr float kWallNearMetres = 3.0f, kWallFarMetres = 250.0f;
/// Hits in a row until a sound counts as behind a wall.
inline constexpr int kWallHits = 4;
/// The game looks every 20 ms, the window every tenth of a second: so many rays for a sound in one step ...
inline constexpr size_t kWallTurns = 5;
/// ... and so many at most for all of them.
inline constexpr size_t kWallRays = 64;
/// The window gives each step so long, in milliseconds.
inline constexpr double kWallMs = 10;

/// @brief How dull a wall makes a sound @p metres away. @p same_place: both are in the same room, or both outside.
float wall_loss(float metres, bool same_place);
/// @brief How dull the water's surface makes a sound on its other side, @p metres higher or lower than the ear.
float water_loss(float metres);

/// @brief A sound to look for.
struct WallTarget {
    uint64_t key = 0;
    float pos[3] = {0, 0, 0};       ///< map space
    uint32_t prop = UINT32_MAX;     ///< the thing it comes from, an index into WorldScene::props
    bool walls = true;              ///< false: only the water counts
};

/// @brief Which collision belongs to which prop.
class PropHulls {
public:
    PropHulls() = default;
    explicit PropHulls(const WorldScene& scene);
    size_t things() const { return things_; }
    const std::vector<uint32_t>& unseen() const { return unseen_; }        ///< the walls nobody can see
    const std::vector<uint32_t>* of(uint32_t prop) const;                  ///< null: it has none
private:
    size_t things_ = 0;
    std::vector<uint32_t> unseen_;
    std::vector<uint64_t> own_;                                            ///< by prop
    std::unordered_map<uint64_t, std::vector<uint32_t>> hulls_;            ///< by that number
};

/// @brief Follows the sounds from step to step. One thread at a time.
class SoundWalls {
public:
    using Areas = std::vector<castlemist::model::Extractor::MapAreas::Area>;
    explicit SoundWalls(PropHulls hulls = {}, uint32_t seed = 1);
    /// A tenth of a second: kWallTurns rays for each target that needs them, by turns, at most kWallRays in all.
    /// @param index null: there are no walls. @param water null or empty: there is no water.
    /// @param most_ms no new ray after so long: on a map with tens of millions of triangles one can take 20 ms. The rest get their turn in the next step.
    void step(const CollisionIndex* index, const Areas& rooms, const WaterBody* water, const float ear[3], const std::vector<WallTarget>& targets,
              double most_ms = 1e9);
    /// How dull each target is, 0 .. 1: for snd::LoopVoice::dull. Those that are clear are left out.
    const std::map<uint64_t, float>& dull() const { return dull_; }
    size_t rays() const { return rays_; }   ///< cast in the last step

private:
    PropHulls hulls_;
    std::vector<uint8_t> through_;
    std::minstd_rand random_;
    struct Seen { int hits = 0; float amount = 0; };
    std::map<uint64_t, Seen> seen_;
    std::map<uint64_t, float> dull_;
    uint64_t next_ = 0;       ///< the turn: the first key that was left out
    size_t pace_ = kWallRays; ///< rays there was time for in the last step
    size_t rays_ = 0;
};

} // namespace castlemist::world
