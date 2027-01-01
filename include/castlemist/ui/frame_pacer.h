/// @file
/// @brief Asks a 3D view for its next frame, once per refresh of the screen it is on.
///
/// Windows' own timers do not keep a frame rate: SetTimer(16) came 32 to 64 times a second,
/// by the PC's mood. A FrameTicker has a thread that sleeps until the screen refreshes
/// (IDXGIOutput::WaitForVBlank, so 60, 120, 144 Hz... and another screen when the window
/// moves there) and then posts one message. The window's thread never waits: drawing with
/// vsync on would block it for a whole refresh every frame, and the list and the keyboard with it.
///
/// Drawing never takes all of the window's thread. No tick is posted while a view is being
/// drawn (FrameMeter says so) nor in the 2 ms after it, whatever view asks. In that rest the
/// message queue runs empty, which Windows' dialogs need: a colour dialog or a message box
/// shows itself only once there is nothing else to do, so a view that asked for frames
/// without a break kept it hidden and the program looked frozen. Windows' timers wait for the
/// same moment (a status line, a video, an icon in a list), so the painting of a Slint window
/// (pace_paints) counts too: an effect that plays in one window held up every timer of the program.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>

namespace castlemist::ui {

/// When the next tick may go, from what is drawn. Pure; times in ms on any one clock.
class FrameRest {
public:
    static constexpr double kRestMs = 2.0;
    void begin() { ++drawing_; }
    void end(double now) {
        if (drawing_ > 0) --drawing_;
        last_end_ = now;
    }
    bool drawing() const { return drawing_ > 0; }

    /// The same for a window that paints itself. Unlike a view it needs no tick to paint again, so a tick waits
    /// for kMostPaints of them at most: a window that never stops painting must not stop the views.
    static constexpr uint64_t kMostPaints = 2;
    void paint_begin() { ++painting_; }
    void paint_end(double now) {
        if (painting_ > 0) --painting_;
        last_paint_ = now;
        ++paints_;
    }
    /// How many paints there have been: a tick keeps the number from when it began to wait.
    uint64_t paints() const { return paints_; }
    /// A tick that waits since @p since has to wait for a frame or a paint to end.
    bool held(uint64_t since) const { return drawing() || (painting_ > 0 && patient(since)); }

    /// The rest still to go at @p now, 0 when a tick may go. Ask again after a frame or a paint ended.
    double left(double now, uint64_t since) const {
        const double due = (patient(since) ? std::max(last_end_, last_paint_) : last_end_) + kRestMs;
        return now < due ? due - now : 0.0;
    }

private:
    bool patient(uint64_t since) const { return paints_ - since < kMostPaints; }

    int drawing_ = 0, painting_ = 0;
    double last_end_ = -1e18, last_paint_ = -1e18;
    uint64_t paints_ = 0;
};

/// What is still to wait at @p now, when the wait for the screen came back, @p last being the
/// refresh before: nothing as a rule. Without a screen to ask (@p asked false), and when it
/// answers at once because it is switched off, the clock keeps the @p period. Pure.
double refresh_wait_ms(double now, double last, double period, bool asked);

/// A frame begins and ends (FrameMeter calls them). Any thread.
void drawing_begins();
void drawing_ends();

/// For every window of Slint's. While one of its callbacks has a dialog or a menu open, winit does not
/// paint the window but asks for the paint again, at once and without end. Windows shows a dialog when
/// its thread has nothing to do, which then never comes. Here a paint asked for by a paint waits a little,
/// and no view is asked for a frame while the window paints or in the rest after it.
void pace_paints(HWND window);

/// Calls @p tick on the window's thread, once per refresh while it runs. Make, use and drop it there.
class FrameTicker {
public:
    explicit FrameTicker(std::function<void()> tick);
    ~FrameTicker();
    FrameTicker(const FrameTicker&) = delete;
    FrameTicker& operator=(const FrameTicker&) = delete;

    /// Ticks at the rate of the screen @p window is on, until stop(). While the window is
    /// hidden or minimized only a few times a second.
    void run(HWND window);
    void stop();
    void run_while(HWND window, bool moving) { moving ? run(window) : stop(); }
    bool running() const;

private:
    struct Core;
    std::shared_ptr<Core> core_;
};

} // namespace castlemist::ui
