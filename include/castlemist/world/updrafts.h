/// @file
/// @brief Updrafts: the columns of rising air on a map, and what they do to a glider.
///
/// Which updrafts a map has is sent by the server; no map file lists them. But some maps have the
/// column one sees as a prop, and the game's own list of files calls those models "Updraft...".
/// Where such a column stands, there is an updraft here. How wide and high it is comes from the
/// model. How it moves a glider is the game's rule; how strong it is, is a guess
/// (docs/research/gw2-updrafts.md).

#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace castlemist::world {

struct WorldScene;

/// @brief One column, map space (up is -Z).
struct Updraft {
    float from[3] = {0, 0, 0};   ///< its lower end
    float to[3] = {0, 0, 0};     ///< its upper end: it blows this way
    float radius = 0;
    uint32_t prop = UINT32_MAX;  ///< its column's place in WorldScene::props
};

namespace updraft {
constexpr float kPush = 100;     ///< guess: inches a second it adds in one step of 0.04 s
constexpr float kTop = 500;      ///< guess: it makes nobody faster than this along its way
constexpr float kPull = 10;      ///< guess: the same as kPush, toward the middle, at the rim; a slow glider still gets out
constexpr float kInner = 0.5f;   ///< there is no pull in this part of the radius
}  // namespace updraft

/// @brief Whether the model is one of the game's updraft columns.
bool is_updraft_model(uint32_t fileId);

/// @brief The updrafts of @p scene, in the order of its props. A column that leans far or stands on
///        its head is not one: it is there for its looks.
std::vector<Updraft> updrafts_of(const WorldScene& scene);

/// @brief What the updrafts do at one place.
struct WindAt {
    bool inside = false;
    float push[3] = {0, 0, 0};   ///< map space, inches a second for one step; more than one adds up
};
WindAt wind_at(const std::vector<Updraft>& all, const float at[3]);

/// @brief The updrafts as one glider meets them.
class GliderWind {
public:
    void set(std::vector<Updraft> all) { all_ = std::move(all); }
    const std::vector<Updraft>& all() const { return all_; }
    /// The glider opens: nothing has blown it aside yet.
    void calm() { drift_[0] = drift_[1] = 0; }
    /// One step with the middle of the body at @p middle (map space). @p speed is the glider's own
    /// (x, y, and up, which is positive here); it leaves with the wind in it. False: no wind.
    bool blow(const float middle[3], float speed[3]);
    /// How fast the wind moves it over the ground, x and y. It dies down when the wind is gone.
    const float* drift() const { return drift_; }

private:
    std::vector<Updraft> all_;
    float drift_[2] = {0, 0};
};

}  // namespace castlemist::world
