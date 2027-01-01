/// @file
/// @brief The camera choice of a character window (castlemist/ui/character_view.h).

#include "castlemist/ui/character_view.h"

#include "detail/app_state.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace castlemist::ui {

namespace r = castlemist::render;

namespace {
const wchar_t* const kCameraPref = L"CharacterCamera";
constexpr float kRound = 6.2831853f;
} // namespace

double CharacterView::clock() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

r::CharacterPlace CharacterView::now_at(double now) const {
    const r::CharacterPlace to = r::character_place(camera_, race_, zoom_, turn_);
    const float t = static_cast<float>(std::clamp((now - start_) / kEaseSeconds, 0.0, 1.0));
    return t >= 1.0f ? to : r::between(from_, to, t * (2.0f - t));   // fast first, then it settles
}

r::CharacterPlace CharacterView::place(float aspect, double now) const { return r::fitted(now_at(now), aspect); }

void CharacterView::glide(double now) {
    if (!on()) return;
    from_ = now_at(now);
    start_ = now;
}

void CharacterView::set_camera(Camera camera, double now) {
    const bool was = on();
    if (was) glide(now);
    camera_ = camera;
    turn_ = std::round(turn_ / kRound) * kRound;
    zoom_ = 1.0f;
    if (!was) start_ = -1e9;   // from the view's own camera there is no way to glide
    if (on_moved) on_moved();
}

void CharacterView::follow(const CharacterView& other, double now) {
    if (camera_ != other.camera_) {
        const std::function<void()> tell = std::exchange(on_moved, nullptr);
        set_camera(other.camera_, now);
        on_moved = tell;
    }
    if (turn_ == other.turn_ && zoom_ == other.zoom_) return;
    glide(now);
    float nearest = 1.0f, farthest = 1.0f;
    if (on()) r::zoom_range(camera_, race_, nearest, farthest);
    turn_ = other.turn_;
    zoom_ = std::clamp(other.zoom_, nearest, farthest);
}

void CharacterView::set_race(const std::string& race) {
    if (race == race_) return;
    race_ = race;
    reset(true);
}

void CharacterView::drag(float pixels, double now) {
    if (!on()) return;
    glide(now);
    turn_ -= pixels * kTurnPerPixel;
    if (on_moved) on_moved();
}

void CharacterView::wheel(float notches, double now) {
    if (!on()) return;
    glide(now);
    float nearest = 1.0f, farthest = 1.0f;
    r::zoom_range(camera_, race_, nearest, farthest);
    zoom_ = std::clamp(zoom_ * std::pow(0.9f, notches), nearest, farthest);
    if (on_moved) on_moved();
}

void CharacterView::reset(bool at_once, double now) {
    if (!at_once) glide(now);
    turn_ = at_once ? 0.0f : std::round(turn_ / kRound) * kRound;
    zoom_ = 1.0f;
    if (at_once) start_ = -1e9;
    if (on_moved) on_moved();
}

CharacterView::Camera CharacterView::saved_camera() {
    const DWORD kept = read_ui_pref_dword(kCameraPref).value_or(static_cast<DWORD>(Camera::Preview));
    return kept <= static_cast<DWORD>(Camera::Face) ? static_cast<Camera>(kept) : Camera::Preview;
}

void CharacterView::save_camera(Camera camera) { write_ui_pref_dword(kCameraPref, static_cast<DWORD>(camera)); }

} // namespace castlemist::ui
