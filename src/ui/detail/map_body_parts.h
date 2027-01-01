/// @file
/// @brief The pieces of a body on a map: its model made ready for the view, and one picture of it. The walker's
///        body (detail/map_window_body.h) is built of them, and so is each creature on a path
///        (detail/map_window_paths.h). They live in map_window_body.cpp.
///
/// @warning Not a public header -- internal to `src/ui/`.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/render/world_bodies.h"
#include "castlemist/ripper/move_tree.h"

#include "model_textures.h"

struct Gw2Dat;

namespace castlemist::ui {

struct MapBodyReady {
    castlemist::render::WorldBodyModel body;
    ModelTextures textures;
    std::vector<castlemist::granny::PoseBone> bones;   ///< of body.model, which they point into
};
/// On any thread. @p next_texture: the first free number for textures made here. Stops when map @p gen is closed.
MapBodyReady map_body_ready(std::shared_ptr<Gw2Dat> dat, uint64_t gen, uint32_t& next_texture, const std::shared_ptr<ModelPreview>& model);

/// Where it stands: turned to @p heading, tilted about its feet; degrees.
castlemist::granny::PoseXform map_body_at(const float feet[3], float heading, float pitch, float roll);
castlemist::render::CineActorDraw map_body_drawn(int body, const castlemist::granny::PoseXform& at, const std::vector<castlemist::granny::PoseBone>& bones,
                                                 const std::vector<castlemist::granny::PoseXform>& pose);
std::vector<castlemist::granny::MixLayer> map_body_layers(const std::vector<castlemist::ripper::MoveLayer>& play);
/// The meshes the clips that play hide now.
std::vector<int> map_body_hidden(const castlemist::render::WorldBodyModel& body,
                                 const std::shared_ptr<const std::vector<castlemist::extract::ClipVisTracks>>& clip_parts,
                                 const std::vector<castlemist::granny::MixLayer>& layers);

}   // namespace castlemist::ui
