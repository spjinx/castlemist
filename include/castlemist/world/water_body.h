/// @file
/// @brief Where a map has water, as the game sees it: the sea, the pools and the dry rooms below the sea's height
///        (docs/research/gw2-day-night.md, "Under water").
/// @ingroup world

#pragma once

#include "castlemist/world/world_scene.h"

#include <cstddef>
#include <vector>

namespace castlemist::world {

/// @brief The water of one map, as its `havk` chunk has it: the sea, the pools, and the dry rooms below the sea's height.
class WaterBody {
public:
    /// The height surface() gives where there is no water. Heights grow downward, so nothing is below it.
    static constexpr float kNone = 1e9f;

    void set(const Water& water);
    /// The height of the water at map-space point @p p: the surface above it when it is in water, else the next one below.
    float surface(const float p[3]) const;
    /// True when @p p is in water.
    bool contains(const float p[3]) const { return surface(p) < p[2]; }
    /// True when the map has no water at all.
    bool empty() const { return bodies_.empty(); }

private:
    struct Body {
        bool sea = false;               ///< everywhere from `top` down
        bool dry = false;               ///< a room without water
        float top = 0, bottom = 0;      ///< map-space z, so top is the smaller number
        float lo[2] = {0, 0}, hi[2] = {0, 0};
        std::vector<float> outline;     ///< x, y pairs
        std::vector<size_t> touching;   ///< the bodies whose bounds touch this one's
        bool over(float x, float y) const;
        bool holds(const float p[3]) const;
    };
    /// True when height @p z of body @p b at (@p x, @p y) is a border between water and air.
    bool border(const Body& b, float x, float y, float z) const;

    std::vector<Body> bodies_;
};

}  // namespace castlemist::world
