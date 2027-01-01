/// @file
/// @brief The map's ground under a body's feet (detail/map_window_feet.h).

#include "detail/map_window_feet.h"

#include <algorithm>

namespace castlemist::ui {

castlemist::extract::GroundRayFn ground_on_map(const castlemist::granny::PoseXform& at, const castlemist::world::CollisionIndex& hulls) {
    return [at, &hulls](float x, float y, float over, float under) {
        castlemist::extract::GroundAt g;
        if (!(over + under > 0)) return g;
        const float from[3] = {x, y, -over}, down[3] = {0, 0, 1};
        float start[3], way[3];
        castlemist::granny::detail::poseM3Vec(at.lin, from, start);
        castlemist::granny::detail::poseM3Vec(at.lin, down, way);
        for (int k = 0; k < 3; ++k) start[k] += at.pos[k];
        const auto hit = hulls.raycast(start, way, over + under);
        if (!hit) return g;
        g.there = true;
        g.height = over - hit->t;
        for (int k = 0; k < 3; ++k) g.normal[k] = at.lin[k] * hit->normal[0] + at.lin[3 + k] * hit->normal[1] + at.lin[6 + k] * hit->normal[2];
        return g;
    };
}

}   // namespace castlemist::ui
