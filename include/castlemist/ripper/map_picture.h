#ifndef CASTLEMIST_RIPPER_MAP_PICTURE_H
#define CASTLEMIST_RIPPER_MAP_PICTURE_H

// A small picture of a whole map, seen from above and from the south, for a list: its ground in
// the ground's own colours, its water and its larger props, drawn by the renderer of thumbnail.h.
// No plants, no sky, no effects: the Map Window has those.

#include <cstdint>
#include <functional>
#include <memory>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/world/world_scene.h"

namespace castlemist::ripper {

/// Where the picture's models and textures come from.
struct MapPictureSource {
    /// A placed model, its materials' textures named but not read; null: left out. Several threads ask.
    std::function<std::shared_ptr<const ModelPreview>(const castlemist::world::PropModel&)> model;
    /// A texture no larger than @p side; null: none. Several threads ask.
    std::function<std::shared_ptr<const CappedTexture>(uint32_t file, int side)> texture;
};

/// The scene as one model, ready to be drawn: ground first, then the props. What is too small to
/// see at @p size pixels is left out. @p stop is asked now and then; true gives up.
ModelPreview map_model(const castlemist::world::WorldScene& scene, const MapPictureSource& from, int size,
                       const std::function<bool()>& stop = {});

/// That model as a picture, @p size pixels wide and as high as it needs to be. Empty without ground and props.
ImageRgba render_map_model(const ModelPreview& map, int size);

/// The picture of map file @p map_file; empty when it is no map or does not read. A second or two on
/// a few threads for most maps, so call it on a worker. @p tpl: the struct template (format/struct_template.h).
ImageRgba render_map_picture(Gw2Dat& dat, uint32_t map_file, const nlohmann::json& tpl, int size,
                             const std::function<bool()>& stop = {});

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_MAP_PICTURE_H
