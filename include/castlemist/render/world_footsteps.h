/// @file
/// @brief What the walker's feet and a mount leave on a map, for WorldView::show_steps.
/// @ingroup render
#pragma once

#include <memory>
#include <vector>

#include "castlemist/extract/trail.h"
#include "castlemist/render/stage_fx.h"

namespace castlemist::render {

/// All of it in the map's space.
struct WorldFootsteps {
    std::vector<StageFxDraw> runs;                            ///< dust and splashes
    struct Prints {
        std::vector<castlemist::extract::Trail::Print> prints;
        std::shared_ptr<const ModelPreview> picture;          ///< extract::WornPrints::picture or RideLive::picture
    };
    std::vector<Prints> prints;
};

}  // namespace castlemist::render
