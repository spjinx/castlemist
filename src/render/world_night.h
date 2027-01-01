/// @file
/// @brief The Map window at night and at dusk: the map's own night light,
///        haze and water, and the mix of day and night the game shows between
///        them (docs/research/gw2-day-night.md).
///
/// The env chunk stores three slots of each: 0 by day, 1 by night, 2 under
/// water. The client keeps one number for the time of day, the day weight
/// (1 day, 0 night), and mixes slot 0 and slot 1 with it; dusk and dawn have
/// no settings of their own. No Direct3D; the render tests check these
/// without a device.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_prep.h"

#include "detail/game_uniforms.h"

namespace castlemist::render {

/// The day weight of @p t: 1 by day (and with the sky off), 0 at night, 0.5 at dusk.
inline float world_day_weight(WorldSkyTime t) {
    return t == WorldSkyTime::Night ? 0.0f : t == WorldSkyTime::Dusk ? 0.5f : 1.0f;
}

/// The light between @p day and @p night at day weight @p w, as the client mixes it: per light its colour,
/// its intensity and the azimuth and height of its direction in degrees, each on its own and without a wrap
/// at 360; the backlight and the shadow strength too. The sun and the fill are then read as parseMapEnv
/// reads them. 1 and 0 give @p day and @p night back unchanged.
castlemist::model::Extractor::MapEnvLight mix_env_light(const castlemist::model::Extractor::MapEnvLight& day,
                                                        const castlemist::model::Extractor::MapEnvLight& night, float w);

/// The haze between @p day and @p night at day weight @p w.
castlemist::model::Extractor::MapHaze mix_haze(const castlemist::model::Extractor::MapHaze& day,
                                               const castlemist::model::Extractor::MapHaze& night, float w);

/// The water between @p day and @p night at day weight @p w: every colour and number. The material, its
/// textures and its own constants stay the day's at every weight (the view loads one water material a map).
castlemist::model::Extractor::MapEnvWater mix_env_water(const castlemist::model::Extractor::MapEnvWater& day,
                                                        const castlemist::model::Extractor::MapEnvWater& night, float w);

/// What the view lights with when it is not day.
struct WorldTimeLight {
    bool have = false;            ///< false: the map has no night light, the day's stays
    float sunDir[3] = {0, 0, -1}; ///< toward the sun, unit length
    float sun[3] = {0, 0, 0};     ///< the textured shaders' sun colour (calibrated_light's)
    float ambient[3] = {0, 0, 0}; ///< their ambient colour
    float sunScale = 1;           ///< the sun's strength against the day's, for the plain look of models still loading
    float ambientScale = 1;       ///< the ambient light's
    float sunColor[3] = {1, 1, 1}, fillColor[3] = {1, 1, 1};
    float shadowInfluence = 0;    ///< the map's shadow strength at this hour (world_shadow_sun)
    GameVals vals;                ///< the game shaders' uniforms that change with the time of day
};

/// The light at day weight @p w (below 1) of a map lit by @p day and @p night. The sun is scaled as the day's
/// (calibrated_light). The ambient light keeps the day's calibrated strength times how much stronger or
/// weaker the map's own fill lights are at this hour: calibrated_light's limits would hide that.
WorldTimeLight world_time_light(const castlemist::model::Extractor::MapEnvLight& day,
                                const castlemist::model::Extractor::MapEnvLight& night, float w);

} // namespace castlemist::render
