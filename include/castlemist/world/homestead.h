/// @file
/// @brief Homestead decoration layouts: the game's own decoration export XML
///        (`<Decorations mapId=... mapName=...><prop id name pos rot scl/>`,
///        as Hearth's Glow's Decorations > Export writes it and gw2.homes shares
///        it) turned into WorldScene props, so a layout exports through the same
///        model and placement path as the map's own props.
///
/// A prop's `id` is the homestead decoration id (/v2/homestead/decorations);
/// the content datastore's contentType 30 maps it to its model and icon
/// (decoration 450 -> model 1769459, icon 1769460; verified 2026-11-10 against
/// the API's icon fileIds). `pos` is map space (up = -Z); `rot` is three
/// radians in 2*pi/256 steps; `scl` is uniform. They are read as a map prop's
/// pos/rot/scale and placed with client_world_matrix. The euler order was
/// checked 2026-11-10: Maer's "The Church" (gw2.homes) rendered in Unity with
/// its three-axis-tilted roof walls matching the in-game screenshots.
/// @ingroup world
#pragma once

#include "castlemist/world/world_scene.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::world {

/// One `<prop>` as stored.
struct HomesteadProp {
    uint32_t decoration = 0;   ///< `id`
    std::string name;          ///< `name` (the client's English name)
    float pos[3] = {0, 0, 0};
    float rot[3] = {0, 0, 0};
    float scale = 1;
    std::string payload;       ///< a `<payload>` child's text (sign / grave marker text), "" when none
};

/// A whole `<Decorations>` document.
struct HomesteadLayout {
    uint32_t mapId = 0;        ///< `mapId`: the API map id (1558 = Hearth's Glow), not a map fileId
    std::string mapName;
    int version = 0, type = 0;
    std::vector<HomesteadProp> props;
};

/// Parse the XML text. Returns false (and `err`) when there is no
/// `<Decorations>` element; a `<prop>` missing id or pos is skipped and named in
/// `warnings`.
bool parse_homestead_xml(const std::string& xml, HomesteadLayout& out, std::string& err,
                         std::vector<std::string>* warnings = nullptr);

/// Append `layout`'s props to `scene` as group `group`, each placed with
/// client_world_matrix. `modelOf(decoration)` returns the model fileId (0 =
/// unknown: the prop is skipped and counted). Models are shared with what
/// `scene.models` already holds. Returns the number of props appended.
size_t append_homestead(const HomesteadLayout& layout, const std::function<uint32_t(uint32_t)>& modelOf,
                        WorldScene& scene, const std::string& group = "homestead",
                        std::vector<std::string>* warnings = nullptr);

/// Strip everything the base map already carries (terrain, props, models,
/// collision, water, zone scatter, animated props, map lights), keeping the map
/// fileId and bounds, so a following append_homestead leaves a layer-only scene.
void clear_for_layer(WorldScene& scene);

} // namespace castlemist::world
