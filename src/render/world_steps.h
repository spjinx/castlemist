/// @file
/// @brief What the walker's feet leave on a map, in the picture: dust, splashes and prints (WorldView::show_steps).
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <map>
#include <memory>
#include <vector>

#include "castlemist/render/world_footsteps.h"
#include "sprite_painter.h"
#include "stage_fx_run.h"
#include "world_camera.h"

namespace castlemist::render {

class WorldSteps {
public:
    /// What the next picture shows. A run that is left out is over.
    /// @p wind: the map's there, as long as it is fast.
    void show(WorldFootsteps steps, fx::Vec3 wind);
    bool any() const { return fx_.any() || !prints_.empty(); }
    /// Over the picture as it is, the prints before the rest. @return the draw calls.
    int draw_prints(const SpritePainter::Target& target);
    int draw_dust(const SpritePainter::Target& target, const WorldCamera& camera) { return fx_.draw(target, camera); }
    /// The device is gone.
    void reset();

private:
    StageFx fx_;
    SpritePainter painter_;
    std::vector<WorldFootsteps::Prints> prints_;
    std::map<std::shared_ptr<const ModelPreview>, std::vector<FxMaterial>> materials_;   ///< of the pictures on show
};

}  // namespace castlemist::render
