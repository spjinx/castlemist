/// @file
/// @brief A sky's star field (`starFile`, docs/research/gw2-sky.md §8.2-8.3):
///        the STAR packfile read with its bounds checked, its summary, and the
///        CSV and JSON forms the browser's export and `gw2dat_cli star-field` write.
///
/// The reading itself is model::Extractor::parseStars(); this header keeps the
/// result in plain types so the browser and the CLI need not include gw2model.hpp.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace castlemist::format {

/// @brief One star of a STAR chunk (§8.2): direction and atlas rectangle.
///
/// e0 is the azimuth in radians: 0 points east and it grows toward south
/// (clockwise seen from above). e1 is the elevation above the horizon in
/// radians. u0..u1 and v0..v1 are the star's own rectangle in the atlas
/// (v = 0 is the first row).
struct Star {
    float e0 = 0, e1 = 0, u0 = 0, u1 = 0, v0 = 0, v1 = 0;
};

/// @brief A STAR packfile as read.
struct StarField {
    bool present = false;       ///< the file has a STAR chunk
    float scale = 0;            ///< S, the size scale
    uint32_t atlas = 0;         ///< atlas texture fileId; 0 when the chunk names none
    std::vector<Star> stars;
    /// Why the file could not be read (not a packfile, a malformed STAR chunk);
    /// empty when it was. When set, @ref stars is empty.
    std::string error;

    bool ok() const { return present && error.empty(); }
};

/// @brief Read a STAR packfile. Never throws: a file that is not a packfile, has
///        no STAR chunk or whose chunk does not hold together comes back with
///        @ref StarField::error set.
///
/// Needs no struct template: the chunk layout is fixed (§8.2).
StarField read_star_field(const uint8_t* data, size_t size);

/// @brief The azimuth and elevation extremes of the finite stars.
struct StarFieldRange {
    bool any = false;           ///< at least one star has a finite e0 and e1
    float az_min = 0, az_max = 0, el_min = 0, el_max = 0;
    size_t non_finite = 0;      ///< stars skipped for a NaN or infinite e0 or e1
};
StarFieldRange star_field_range(const StarField& field);

/// @brief The radius of the star dome in map units when only the star file is at
///        hand: 0.5 x the sky distance of map 187611 (§8.5).
///
/// The star file does not say how big the dome is. The game takes half of the
/// map's own sky distance, so on a map with a shorter one the stars are larger.
inline constexpr float kStarDomeRadius = 18432.0f;

/// @brief A star's quad on the dome (§8.3), in map axes (+X east, +Y north, up = -Z).
///
/// Its corners are normalize(c +- au eL +- av eD) x radius: the u0 side is +eL,
/// the v1 side +eD. The file has no distance per star: all are on one dome.
struct StarQuad {
    float c[3] = {0, 0, 0};     ///< the star's direction
    float eL[3] = {0, 0, 0};    ///< toward the u0 side: the viewer's left, seen from inside
    float eD[3] = {0, 0, 0};    ///< toward the v1 side: down
    float au = 0, av = 0;       ///< tangents of the half-size along eL and eD; 0: nothing to draw
};
/// @p scale is StarField::scale, @p radius the dome's in map units.
StarQuad star_quad(const Star& star, float scale, float radius = kStarDomeRadius);

/// @brief The stars as CSV: a header `index,azimuth,elevation,u0,u1,v0,v1`, then
///        one row per star; angles in radians, every float with 9 significant
///        digits (it reads back to the same float). Lines end with "\n".
std::string star_field_csv(const StarField& field);

/// @brief The star field as JSON: `scale`, `count`, `atlasFileId` (null when
///        none), `azimuth` and `elevation` ({min, max} in radians, null without a
///        finite star) and `stars` ({index, azimuth, elevation, u0, u1, v0, v1}).
///        A non-finite value is null.
nlohmann::json star_field_json(const StarField& field);

} // namespace castlemist::format
