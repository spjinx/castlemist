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

#include <cstddef>
#include <cstdint>
#include <filesystem>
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
    size_t broken = 0;         ///< `<prop>` entries left out: no id, or a place, turn or size that is no number
};

/// What the reader takes at most (castlemist's limits: the largest layouts seen hold 2,000
/// decorations in under 1 MB).
inline constexpr size_t kHomesteadMaxBytes = 16u * 1024 * 1024;
inline constexpr size_t kHomesteadMaxProps = 10000;

/// Parse the XML text, in one pass. Returns false (and `err`, a plain sentence) for text that is no
/// decoration layout, is cut off or damaged, passes a limit above, or is of another kind than a whole
/// homestead (`type` other than 0: the client looks those ids up in another list). A `<prop>` without a
/// usable id, pos, rot or scl is skipped, counted in `broken` and named in `warnings`. A missing rot
/// is 0 and a missing scl 1, as in the client.
bool parse_homestead_xml(const std::string& xml, HomesteadLayout& out, std::string& err,
                         std::vector<std::string>* warnings = nullptr);

/// parse_homestead_xml over the file @p path; also false when it cannot be read or is too large (its
/// size is checked before a byte is read).
bool read_homestead_file(const std::filesystem::path& path, HomesteadLayout& out, std::string& err,
                         std::vector<std::string>* warnings = nullptr);

/// The PropInstance::group of a placed decoration.
inline constexpr const char* kHomesteadGroup = "homestead";

/// Append `layout`'s props to `scene` as group `group`, each placed with
/// client_world_matrix. `modelOf(decoration)` returns the model fileId (0 =
/// unknown: the prop is skipped and counted). Models are shared with what
/// `scene.models` already holds. Returns the number of props appended.
size_t append_homestead(const HomesteadLayout& layout, const std::function<uint32_t(uint32_t)>& modelOf,
                        WorldScene& scene, const std::string& group = kHomesteadGroup,
                        std::vector<std::string>* warnings = nullptr);

/// How a layout went on the map.
struct HomesteadReport {
    struct Missing { uint32_t decoration = 0; std::string name; size_t count = 0; };
    size_t total = 0;                ///< entries in the file, the broken ones too
    size_t placed = 0;
    size_t broken = 0;               ///< HomesteadLayout::broken
    std::vector<Missing> missing;    ///< kinds without a model, the most used first
};
/// `modelOf` as for append_homestead.
HomesteadReport homestead_report(const HomesteadLayout& layout, const std::function<uint32_t(uint32_t)>& modelOf);
/// It in plain words: "All 1,997 decorations are placed.", or how many are and which are not.
std::string homestead_summary(const HomesteadReport& r);

/// The middle of a layout's decorations and how far most of them reach from it, for a camera. The
/// outermost twentieth on each side does not count: one lamp far away must not push the view back.
/// False without a decoration.
bool homestead_sphere(const WorldScene& scene, float centre[3], float& radius);

/// Strip everything the base map already carries (terrain, props, models,
/// collision, water, zone scatter, animated props, map lights), keeping the map
/// fileId and bounds, so a following append_homestead leaves a layer-only scene.
void clear_for_layer(WorldScene& scene);

} // namespace castlemist::world
