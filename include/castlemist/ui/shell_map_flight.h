/// @file
/// @brief A vista's flight in the Map window, for the shell: what the chosen vista's card offers, and the
///        bar while one is under way (src/ui/map_window_flight.cpp).
/// @ingroup ui
///
/// All of it runs on the UI thread.

#pragma once

#include <cstdint>
#include <string>

namespace castlemist::ui::shell {

struct MapFlight {
    bool vista = false;      ///< the chosen marker is a vista
    bool can_play = false;
    std::string word;        ///< for the card: "Our guess", why there is no button; "" when all is said

    bool on = false;         ///< one is under way
    bool paused = false, waiting = false;
    double time = 0, length = 0;   ///< seconds
    std::string clock;       ///< "0:04.2 / 0:20.0"
    std::string note;        ///< what is a guess, and what of the scene does not play here
};
MapFlight map_flight();
void map_flight_play();
/// Opens the chosen vista's cutscene, or the one under way, in the main window.
void map_flight_open_file();
void map_flight_pause(bool on);
void map_flight_seek(double seconds);
void map_flight_stop();
/// Flies vista @p vista of map file @p map_file, once that map is open.
void map_flight_ask(uint32_t map_file, uint32_t vista);

} // namespace castlemist::ui::shell
