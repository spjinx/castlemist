/// @file
/// @brief The bodies on a map that are not the map's: who walks there and what it rides
///        (WorldView::add_body, WorldView::show_bodies).
/// @ingroup render
#pragma once

#include <memory>
#include <vector>

#include "castlemist/render/cine_view.h"
#include "castlemist/render/world_prep.h"

namespace castlemist::render {

/// A body's model, made ready on any thread: prepare_world_model_shared(model, true), cut_actor_shared(model). Its
/// textures come through WorldView::add_textures.
struct WorldBodyModel {
    std::shared_ptr<const ModelPreview> model;
    std::shared_ptr<const PreparedModel> prep;
    std::shared_ptr<const std::vector<ActorPart>> parts;   ///< for the game's shaders; null: always as in Materials
};

/// The soft dark spot under a body.
struct WorldRoundShadow {
    float at[3] = {0, 0, 0};   ///< on the ground, map space
    float radius = 0;          ///< 0: none
    float strength = 0.5f;     ///< how dark its middle is, 0..1
};

}  // namespace castlemist::render
