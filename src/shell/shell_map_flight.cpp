/// @file
/// @brief The Map window's vista flight (shell_map_flight.h).

#include "shell_map_flight.h"
#include "shown_text.h"

#include "castlemist/ui/shell_map_flight.h"
#include "castlemist/ui/shell_map_window.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace castlemist::shell {
namespace {

namespace mui = castlemist_map_ui;
namespace cm = castlemist::ui::shell;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

void wire_map_flight(const slint::ComponentHandle<mui::MapWindow>& win) {
    const auto& g = win->global<mui::MapFlightUi>();
    // After each of these Space and Esc are the view's.
    g.on_play([] {
        cm::map_flight_play();
        cm::map_focus_view();
    });
    g.on_open_file([] { cm::map_flight_open_file(); });
    g.on_pause_clicked([] {
        const cm::MapFlight f = cm::map_flight();
        cm::map_flight_pause(!f.paused && !f.waiting);
        cm::map_focus_view();
    });
    g.on_seek([](int at, bool final) {
        cm::map_flight_seek(at / 100.0);
        if (final) cm::map_focus_view();
    });
    g.on_stop([] {
        cm::map_flight_stop();
        cm::map_focus_view();
    });
}

void tick_map_flight(const slint::ComponentHandle<mui::MapWindow>& win) {
    const auto& g = win->global<mui::MapFlightUi>();
    const cm::MapFlight f = cm::map_flight();
    if (g.get_vista() != f.vista) g.set_vista(f.vista);
    if (g.get_can_play() != f.can_play) g.set_can_play(f.can_play);
    if (const auto word = ss(f.word); g.get_word() != word) g.set_word(word);
    if (g.get_on() != f.on) g.set_on(f.on);
    if (!f.on) return;
    const bool still = f.paused || f.waiting;
    if (g.get_paused() != still) g.set_paused(still);
    g.set_length(std::max(1, static_cast<int>(std::lround(f.length * 100))));
    g.set_value(static_cast<int>(std::lround(f.time * 100)));
    g.set_clock(ss(f.clock));
    if (const auto note = ss(f.note); g.get_note() != note) g.set_note(note);
}

} // namespace castlemist::shell
