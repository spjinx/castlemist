/// @file
/// @brief The game's time of day (castlemist/world/day_clock.h).

#include "castlemist/world/day_clock.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace castlemist::world {
namespace {

/// The maps whose record names the second cycle, in order.
constexpr uint32_t kEvenMaps[] = {1183, 1417, 1419, 1422, 1426, 1428, 1430, 1431, 1435, 1438, 1442, 1444,
                                  1447, 1452, 1456, 1459, 1462, 1463, 1490, 1593, 1595, 1622, 1633};

} // namespace

const char* day_part_name(DayPart p) {
    switch (p) {
    case DayPart::Dawn: return "dawn";
    case DayPart::Day: return "day";
    case DayPart::Dusk: return "dusk";
    case DayPart::Night: return "night";
    }
    return "";
}

const DayCycle& day_cycle(uint32_t map_id) {
    static constexpr DayCycle most{}, even{7, 8, 19, 20};
    return std::binary_search(std::begin(kEvenMaps), std::end(kEvenMaps), map_id) ? even : most;
}

double game_hour(double unix_time) {
    constexpr double kGameDay = 7200, kGameHour = 300;   // real seconds
    const double t = std::fmod(unix_time, kGameDay);
    return (t < 0 ? t + kGameDay : t) / kGameHour;
}

DayPart day_part(const DayCycle& c, double hour) {
    if (hour < c.dawn || hour >= c.night) return DayPart::Night;
    return hour < c.day ? DayPart::Dawn : hour < c.dusk ? DayPart::Day : DayPart::Dusk;
}

} // namespace castlemist::world
