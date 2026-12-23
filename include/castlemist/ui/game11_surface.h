/// @file
/// @brief A Game 1:1 view of its own for a tool window: a bare child window over the
///        window's placeholder, as ModelSurface is one for the model renderer.
/// @ingroup ui
///
/// It draws castlemist::gw2bgfxview on a view of its own (create_view), so the main
/// window's Game 1:1 view keeps what it shows. What it shows is up to the owner, who
/// works on view() (the Character Creation editor's controller, char_editor.h). Left
/// drag orbits, the wheel zooms, a double click resets the view.
///
/// UI thread only.

#pragma once

#include <windows.h>

#include <memory>
#include <string>

namespace castlemist::gw2bgfxview {
struct View;
}

namespace castlemist::ui {

class Game11Surface {
public:
    /// A hidden child of @p parent; null + @p error when there is no Game 1:1 device.
    /// The device itself belongs to the main window (AppState::hwnd_model_bgfx).
    static std::unique_ptr<Game11Surface> create(HWND parent, std::string& error);
    ~Game11Surface();
    Game11Surface(const Game11Surface&) = delete;
    Game11Surface& operator=(const Game11Surface&) = delete;

    HWND window() const { return hwnd_; }
    gw2bgfxview::View* view() const { return view_; }

    /// Moves the surface over @p r (the parent's client pixels) and shows it.
    void place(const RECT& r);
    void hide();
    /// After any change to what the view shows: draws it, and keeps drawing while something moves by itself.
    void changed();
    /// While held, the picture stays as it is, whatever the view goes through. Letting go draws it.
    void hold(bool on);
    /// The whole character, turned a little.
    void reset_view();

    /// As ModelSurface::save_frame.
    bool save_frame(const std::string& bmp_path, RECT& screen_rect);
    unsigned long long frames() const { return frames_; }

private:
    Game11Surface() = default;
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle(UINT msg, WPARAM wparam, LPARAM lparam);
    void sync_timer();

    HWND hwnd_ = nullptr;
    gw2bgfxview::View* view_ = nullptr;
    bool dragging_ = false, ticking_ = false, held_ = false;
    POINT drag_last_{};
    unsigned long long frames_ = 0;
};

} // namespace castlemist::ui
