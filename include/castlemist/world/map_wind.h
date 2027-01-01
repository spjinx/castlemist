/// @file
/// @brief The wind of a map at a moment, from its environment blocks (docs/research/gw2-plant-wind.md).
/// @ingroup world
#pragma once

#include "castlemist/native/gw2model.hpp"

namespace castlemist::world {

/// @brief A wind's seven numbers as the client reads the bytes. Where zones or day and night meet, it mixes these
///        numbers, the degrees too, and only then works out one wind for the whole picture.
struct WindNumbers {
    float azimuth = 0, elevation = 0;   ///< degrees; a positive elevation blows down
    float noise = 0;                    ///< 0 to 1: how far it strays from its way
    float speed = 0, gust = 0;          ///< units a second
    float gustFreq = 0, gustSpeed = 0;  ///< how rough (0 to 10) and how fast (0 to 2) the gusts are

    /// Adds @p w times @p o.
    void add(const WindNumbers& o, float w);
    bool blows() const { return speed > 0 || gust > 0; }
};
WindNumbers wind_numbers(const castlemist::model::Extractor::MapWind& w);

/// @brief The numbers of a block's wind slots at day weight @p day: 1 the first, 0 the second, in between a mix.
WindNumbers wind_by_day(const std::vector<castlemist::model::Extractor::MapWind>& slots, float day);

/// @brief How fast it blows on a map, units a second.
struct WindRange {
    float most = 0;    ///< the fastest, anywhere on it by day or night, gust and all
    float usual = 0;   ///< by day where no zone has a wind of its own, with a middling gust
    float way[3] = {1, 0, 0};   ///< where that one blows to; +Z is down
};
WindRange wind_range(const castlemist::model::Extractor::MapSky& sky);

struct WindNow {
    float dir[3] = {1, 0, 0};   ///< where it blows to; +Z is down
    float speed = 0;            ///< units a second
    float gust = 0;             ///< on top of it, the same way
    float force() const { return speed + gust; }
};

/// @brief How far the gusts have come after @p seconds of an unchanging wind.
double gusts_gone(const WindNumbers& w, double seconds);

/// @brief @p w at @p seconds of the view's clock, its gusts at @p gone. The game steps both with random numbers from
///        picture to picture; here they come from the clock alone, so a moment looks the same however it was reached.
///        The turns and the gusts have the game's mean, spread and pace.
WindNow wind_at(const WindNumbers& w, double seconds, double gone);
/// @brief The same for a wind that has always blown so.
WindNow wind_at(const WindNumbers& w, double seconds);

/// @brief The gusts of a view, which go on without a jump when the wind changes with the place or the hour.
class WindGusts {
public:
    /// @p w at @p seconds. A clock that stands still, or a wind that stays the same, gives the same again.
    WindNow at(const WindNumbers& w, double seconds);

private:
    double seconds_ = 0, gone_ = 0, pace_ = 0, from_ = 0, start_ = 0;
};

} // namespace castlemist::world
