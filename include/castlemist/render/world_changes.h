/// @file
/// @brief Shapes in one see-through colour over the world view: what is another on a map since a game update.
/// @ingroup render
///
/// It knows shapes and colours, not what they mean: the Map window makes them (ui/detail/map_window_changes.h).
#pragma once

#include "castlemist/world/world_scene.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace castlemist::render {

struct PreparedModel;   // src/render/world_props.h (internal)

/// One thing to paint. The first of these that is there says its shape: a prop of the map, a model, a mesh; without
/// any, a box.
struct WorldChangeShape {
    std::array<float, 3> color{1, 1, 1};
    float solid = 0.35f;                 ///< how much of it shows, 0..1; its edges always show more
    int prop = -1;                       ///< a place in WorldScene::props: that prop, where it stands
    std::shared_ptr<const PreparedModel> model;                       ///< prepare_world_model_shared; shared by all of its places
    std::shared_ptr<const castlemist::world::CollisionMesh> mesh;     ///< in the space of `world`
    std::array<float, 16> world{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   ///< column-major, to map space; the box is 2 long there
};

} // namespace castlemist::render
