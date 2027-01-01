/// @file
/// @brief How many frames each 3D view drew and what they cost.
///
/// Counted always (two clock reads a frame), read by the frame bench
/// (CASTLEMIST_SHELL_BENCH=frames). UI thread only. The frame pacer hears of each too
/// (frame_pacer.h): no view is asked for a frame while another is being drawn.
#pragma once

#include <chrono>
#include <cstdint>

namespace castlemist::ui {

enum class MeteredView {
    Model,         ///< the main window's model view
    Game11,        ///< its Game 1:1 view
    Surface,       ///< a tool window's model view (ModelSurface)
    ToolGame11,    ///< a tool window's Game 1:1 view (Game11Surface)
    Map,
    MaterialsWindow,
    Particles,     ///< particle pictures put on show; the drawing is the player's thread's
    Shell,         ///< the browser window's own Slint frames
    Count
};

struct FrameCount {
    uint64_t frames = 0;
    double draw_ms = 0;       ///< all of them together
    double worst_ms = 0;
    double worst_gap_ms = 0;  ///< the longest from one frame's start to the next's
};

/// The frames since the last reset_frame_counts().
FrameCount frame_count(MeteredView view);
void reset_frame_counts();

/// Around one frame.
class FrameMeter {
public:
    explicit FrameMeter(MeteredView view);
    ~FrameMeter();
    FrameMeter(const FrameMeter&) = delete;
    FrameMeter& operator=(const FrameMeter&) = delete;

private:
    MeteredView view_;
    std::chrono::steady_clock::time_point begin_;
};

} // namespace castlemist::ui
