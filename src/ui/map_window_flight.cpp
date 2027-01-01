/// @file
/// @brief A vista's flight in the Map window (detail/map_window_flight.h).

#include "detail/map_window_flight.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace castlemist::ui {

namespace ex = castlemist::extract;

bool MapWinFlight::start(ex::CinematicPlay play, uint32_t file, bool guess, std::string note, const Before& before, double longest) {
    if (!play.ok || play.cameras.empty() || !(play.length > 0)) return false;
    if (!on_) before_ = before;   // from one flight into another: back to where the first one began
    play_ = std::move(play);
    file_ = file;
    guess_ = guess;
    note_ = std::move(note);
    time_ = waited_ = 0;
    longest_ = longest;
    on_ = waiting_ = true;
    paused_ = false;
    return true;
}

void MapWinFlight::pose(double seconds, FlyState& at, float& fovY) const {
    const int c = play_.camera_at(seconds);
    if (c < 0 || static_cast<size_t>(c) >= play_.cameras.size()) return;
    const ex::CineCameraPose p = play_.cameras[static_cast<size_t>(c)].at(seconds);
    for (size_t k = 0; k < 3; ++k) {
        at.pos[k] = p.pos[k];
        at.fwd[k] = p.forward[k];
        at.up[k] = p.up[k];
    }
    fovY = p.fovY;
}

bool MapWinFlight::step(double dt, bool ready, FlyState& at, float& fovY) {
    if (!on_) return false;
    dt = std::isfinite(dt) ? std::max(dt, 0.0) : 0.0;
    if (waiting_) {
        waited_ += dt;
        if (ready || waited_ >= longest_) waiting_ = false;
    } else if (!paused_) {
        time_ += std::min(dt, 0.25);   // a picture that took long is not jumped over
    }
    if (time_ >= play_.length) return false;
    pose(time_, at, fovY);
    return true;
}

MapWinFlight::Before MapWinFlight::stop() {
    on_ = waiting_ = paused_ = false;
    play_ = {};
    return before_;
}

void MapWinFlight::pause(bool on) {
    paused_ = on;
    waiting_ = false;
}

void MapWinFlight::seek(double seconds) {
    waiting_ = false;
    time_ = std::isfinite(seconds) ? std::clamp(seconds, 0.0, std::max(0.0, play_.length - 0.01)) : 0.0;
}

std::array<float, 4> MapWinFlight::curtain() const {
    if (!on_ || waiting_) return {};   // it starts all white: nothing to see while waiting
    return play_.filter_at(time_);
}

std::string flight_clock(double seconds) {
    char b[32];
    const int tenths = static_cast<int>(std::floor(std::max(0.0, seconds) * 10.0));
    std::snprintf(b, sizeof b, "%d:%02d.%d", tenths / 600, tenths / 10 % 60, tenths % 10);
    return b;
}

std::string flight_left_out(const ex::CinematicView& view, int sequence) {
    if (sequence < 0 || static_cast<size_t>(sequence) >= view.sequence.size()) return {};
    bool sound = false, effect = false, words = false, pictures = false, models = false;
    for (const ex::CinematicGroupView& g : view.sequence[static_cast<size_t>(sequence)].trackGroup) {
        bool keys = false;
        for (const ex::CinematicTrackView& t : g.track) keys = keys || !t.curveKey.empty() || !t.flagKey.empty() || !t.triggerKey.empty();
        if (!keys) continue;
        switch (g.kind) {
        case ex::CinematicGroupKind::Audio: sound = true; break;
        case ex::CinematicGroupKind::ScreenEffect: effect = true; break;
        case ex::CinematicGroupKind::Text: words = true; break;
        case ex::CinematicGroupKind::Image: case ex::CinematicGroupKind::Video: pictures = true; break;
        case ex::CinematicGroupKind::Model: models = true; break;
        default: break;
        }
    }
    std::vector<const char*> what;
    if (sound) what.push_back("sound");
    if (effect) what.push_back("lens blur");
    if (words) what.push_back("text");
    if (pictures) what.push_back("pictures");
    if (models) what.push_back("models");
    if (what.empty()) return {};
    std::string s = "Not played here: its own ";
    for (size_t i = 0; i < what.size(); ++i) s += (i == 0 ? "" : i + 1 == what.size() ? " and " : ", ") + std::string(what[i]);
    return s;
}

} // namespace castlemist::ui
