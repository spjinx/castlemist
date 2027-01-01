/// @file
/// @brief A vista's flight in the Map window: the cutscene's own camera way, view angle and fade, run
///        over the map as it is on show.
///
/// Which cutscene belongs to which vista is format/vista_flights.h's; the keys are read and asked by
/// extract/cinematic_play.h. MapWinFlight knows no window (tests/test_ui_map_flight.cpp); the window drives
/// it in tick(), before the code that loads what is near the camera.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "castlemist/extract/cinematic_play.h"
#include "detail/map_window.h"

namespace castlemist::ui {

class MapWinFlight {
public:
    /// What the window showed before, to go back to.
    struct Before {
        FlyState fly;
        float fovY = 0;
        bool walking = false;
    };

    /// @param longest how many seconds it may wait at its start for what is near to load.
    /// @return false when @p play has no camera to fly.
    bool start(castlemist::extract::CinematicPlay play, uint32_t file, bool guess, std::string note, const Before& before, double longest);
    bool on() const { return on_; }
    /// @brief @p dt seconds on. The camera's place, look and view angle go to @p at and @p fovY.
    /// @param ready what is near the start is there.
    /// @return false once it is over; stop() then gives what was before.
    bool step(double dt, bool ready, FlyState& at, float& fovY);
    Before stop();
    const Before& before() const { return before_; }

    bool paused() const { return paused_; }
    void pause(bool on);        ///< off also ends the wait at the start
    void seek(double seconds);  ///< and goes on from there, or stays there when paused
    bool waiting() const { return waiting_; }
    double time() const { return time_; }
    double length() const { return play_.length; }
    uint32_t file() const { return file_; }
    bool guess() const { return guess_; }
    const std::string& note() const { return note_; }
    /// The colour over the picture now: red, green, blue, amount.
    std::array<float, 4> curtain() const;
    /// The camera at @p seconds.
    void pose(double seconds, FlyState& at, float& fovY) const;

private:
    castlemist::extract::CinematicPlay play_;
    Before before_;
    std::string note_;
    double time_ = 0, waited_ = 0, longest_ = 0;
    uint32_t file_ = 0;
    bool on_ = false, paused_ = false, waiting_ = false, guess_ = false;
};

/// "0:04.2"
std::string flight_clock(double seconds);
/// What of the scene the map does not play, in words: "Its own sound does not play here."; "" for nothing.
std::string flight_left_out(const castlemist::extract::CinematicView& view, int sequence);

/// What a chosen vista's flight is, for its card.
struct MapWinVistaFlight {
    bool vista = false;      ///< the chosen marker is a vista
    bool known = false;      ///< it was looked for
    uint32_t file = 0;       ///< 0: there is none
    bool guess = false;
};

// In map_window.cpp, for the open window:
MapWinVistaFlight mapwin_vista_flight();
/// Flies the chosen vista's. False, with a word in the status line, when it cannot.
bool mapwin_fly_vista();
/// The flight under way, or null.
MapWinFlight* mapwin_flight();
void mapwin_end_flight();
/// Flies vista @p vista as soon as map file @p map_file is on show and its flights are known.
void mapwin_ask_flight(uint32_t map_file, uint32_t vista);

} // namespace castlemist::ui
