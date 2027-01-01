/// @file
/// @brief A vista's flight in the Map window, for the shell (castlemist/ui/shell_map_flight.h).

#include "castlemist/ui/shell_map_flight.h"

#include "detail/app_state.h"
#include "detail/map_window_flight.h"

namespace castlemist::ui::shell {

MapFlight map_flight() {
    MapFlight out;
    const MapWinVistaFlight v = mapwin_vista_flight();
    out.vista = v.vista;
    out.can_play = v.file != 0;
    out.word = !v.vista ? "" : !v.known ? "Looking for its flight\xe2\x80\xa6" : !v.file ? "No flight found for this vista" : v.guess ? "The flight is our guess" : "";
    if (const MapWinFlight* f = mapwin_flight()) {
        out.on = true;
        out.paused = f->paused();
        out.waiting = f->waiting();
        out.time = f->time();
        out.length = f->length();
        out.clock = flight_clock(out.time) + " / " + flight_clock(out.length);
        out.note = out.waiting ? "Loading what is near. Press Play to start now." : f->guess() ? "Our guess for this vista. " + f->note() : f->note();
    }
    return out;
}

void map_flight_play() { mapwin_fly_vista(); }

void map_flight_open_file() {
    const MapWinFlight* f = mapwin_flight();
    if (const uint32_t file = f ? f->file() : mapwin_vista_flight().file) navigate_to_file_id(file);
}

void map_flight_pause(bool on) {
    if (MapWinFlight* f = mapwin_flight()) f->pause(on);
}
void map_flight_seek(double seconds) {
    if (MapWinFlight* f = mapwin_flight()) f->seek(seconds);
}
void map_flight_stop() { mapwin_end_flight(); }
void map_flight_ask(uint32_t map_file, uint32_t vista) { mapwin_ask_flight(map_file, vista); }

} // namespace castlemist::ui::shell
