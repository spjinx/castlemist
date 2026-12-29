/// @file
/// @brief A sky's star field as a 3D model, and as the files the Unity importer
///        builds its live star dome from.
/// @ingroup exportgltf
///
/// The game draws every star as a quad on one dome around the camera
/// (docs/research/gw2-sky.md §8.3). The star file gives directions and sizes, no
/// distances, so a model of it is a dome too.

#pragma once

#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/format/star_field.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::exportgltf {

/// The stars' picture, RGBA8, top row first. Empty: the stars come out plain white.
struct StarAtlas {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
    bool ok() const {
        return width > 0 && height > 0 && rgba.size() == static_cast<size_t>(width) * height * 4;
    }
};

/// The model's dome radius in metres: inside the default view distance of Blender
/// and Unity. The stars' angles do not depend on it.
inline constexpr float kStarModelRadius = 100.0f;

struct StarDomeReport {
    size_t stars = 0;     ///< quads written
    std::string error;    ///< empty: the file was written
};

/// @brief Write the stars as one mesh, `GW2 Stars`, to @p glbPathUtf8 (atomically).
///
/// Four vertices per star, in file order, at the game's size for a dome of
/// format::kStarDomeRadius. glTF axes as every map export: east +X, up +Y, north -Z,
/// so north is +Y in Blender. Normals point at the viewer in the middle.
///
/// The picture is the emissive colour. glTF has no additive blending, so the
/// picture is written as the light the game adds (2 T.rgb^2) with its brightness
/// moved to the alpha: on a dark sky the blended result is that light. Directions
/// that are not finite and quads without a size are left out.
StarDomeReport write_star_dome_glb(const castlemist::format::StarField& field, const StarAtlas& atlas,
                                   const std::string& glbPathUtf8);

/// The star picture @p atlasFileId (StarField::atlas) read from @p dat; not ok()
/// when it does not decode.
StarAtlas load_star_atlas(Gw2Dat& dat, uint32_t atlasFileId);

/// @brief Whether a world export can hand @p in's stars to Unity as a live dome:
///        they and their atlas were read, and the baked sky would show them.
bool can_export_live_stars(const sky::SkyInputs& in);

/// @brief Write `environment/stars_<starFile>.json` and `environment/stars_<atlas>.png`
///        under @p dirUtf8 and return the manifest's `environment.stars` block:
///        {starFileId, atlasFileId, file, texture, count, radius, density [day, night]}.
///        Null, with @p error set, when a file could not be written.
///
/// Only when can_export_live_stars(). The caller then bakes the sky without stars,
/// so they never show twice.
nlohmann::json write_live_stars(const sky::SkyInputs& in, const std::string& dirUtf8, std::string& error);

} // namespace castlemist::exportgltf
