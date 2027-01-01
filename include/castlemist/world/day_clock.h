/// @file
/// @brief The game's time of day from the real time: docs/research/gw2-game-clock.md.
/// @ingroup world
#pragma once

#include <cstdint>

namespace castlemist::world {

enum class DayPart { Dawn, Day, Dusk, Night };
const char* day_part_name(DayPart p);   ///< "dawn"

/// @brief The hours of one of the game's day and night cycles (content type 168).
struct DayCycle {
    int dawn = 5, day = 6, dusk = 20, night = 21;   ///< when each begins
};
/// @brief The cycle of map @p map_id: most maps', or the one with a day and a night of the same length
///        (Cantha, Castora and the Isle of Reflection). The maps are a list in the code, checked against
///        the archive by tests/test_day_clock_dat.cpp.
const DayCycle& day_cycle(uint32_t map_id);

/// @brief The game's hour, 0 to 24, at @p unix_time (seconds since 1970, UTC). A game day is two hours.
double game_hour(double unix_time);
DayPart day_part(const DayCycle& c, double hour);

} // namespace castlemist::world
