/// @file
/// @brief The camera choice of a character window: where the user has turned and zoomed the
///        game's own camera, and how it moves there.
/// @ingroup ui
///
/// Character Creation has two 3D views for one character and one CharacterView for both, so the
/// body stands the same in each. A view asks place() before every frame. As in the game a drag
/// turns the body, never the camera, and every change takes 0.2 s.
///
/// UI thread only. Pure but for saved_camera() and save_camera().

#pragma once

#include <functional>
#include <string>

#include "castlemist/render/character_camera.h"

namespace castlemist::ui {

class CharacterView {
public:
    using Camera = castlemist::render::CharacterCamera;
    static constexpr float kTurnPerPixel = 0.003f;   ///< radians, the game's own
    static constexpr double kEaseSeconds = 0.2;

    /// Seconds on a clock that never jumps: what every @p now here is.
    static double clock();

    Camera camera() const { return camera_; }
    /// The race's place for @p camera, from the front.
    void set_camera(Camera camera, double now = clock());
    /// "HumanMale"; "" for a model that is no character. Another one starts at its own place, at once.
    void set_race(const std::string& race);
    const std::string& race() const { return race_; }
    /// The game's camera is on. Else the view keeps its own.
    bool on() const { return camera_ != Camera::Free && !race_.empty(); }

    void drag(float pixels, double now = clock());    ///< to the right
    void wheel(float notches, double now = clock());  ///< up: nearer
    /// Back to the race's place, the short way round. @p at_once: without the glide.
    void reset(bool at_once = false, double now = clock());
    bool moving(double now = clock()) const { return on() && now < start_ + kEaseSeconds; }
    /// Where the camera is at @p now, for a view of @p aspect (width / height).
    castlemist::render::CharacterPlace place(float aspect, double now = clock()) const;

    /// As @p other is: its camera, turned and zoomed alike, at this one's race. For two views side by side.
    void follow(const CharacterView& other, double now = clock());
    /// It was turned, zoomed, put back or given another camera; not by follow().
    std::function<void()> on_moved;

    /// The camera a character window opens with: what the user picked last (HKCU), Game preview at first.
    static Camera saved_camera();
    static void save_camera(Camera camera);

private:
    castlemist::render::CharacterPlace now_at(double now) const;
    void glide(double now);   ///< call before a change: it starts from where the camera is

    Camera camera_ = Camera::Preview;
    std::string race_;
    float turn_ = 0.0f, zoom_ = 1.0f;
    castlemist::render::CharacterPlace from_;
    double start_ = -1e9;
};

} // namespace castlemist::ui
