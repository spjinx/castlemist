/// @file
/// @brief Frame counts per 3D view (castlemist/ui/frame_meter.h).

#include "castlemist/ui/frame_meter.h"

#include "castlemist/ui/frame_pacer.h"

#include <algorithm>
#include <array>

namespace castlemist::ui {
namespace {

using Clock = std::chrono::steady_clock;

struct Slot {
    FrameCount count;
    Clock::time_point last{};
};
std::array<Slot, static_cast<size_t>(MeteredView::Count)> g_slots;

// The browser's own frames and the particle pictures are not 3D drawing of this thread.
bool draws(MeteredView v) { return v != MeteredView::Shell && v != MeteredView::Particles; }

double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

} // namespace

FrameCount frame_count(MeteredView view) { return g_slots[static_cast<size_t>(view)].count; }

void reset_frame_counts() { g_slots = {}; }

FrameMeter::FrameMeter(MeteredView view) : view_(view), begin_(Clock::now()) {
    if (draws(view_)) drawing_begins();
}

FrameMeter::~FrameMeter() {
    if (draws(view_)) drawing_ends();
    Slot& s = g_slots[static_cast<size_t>(view_)];
    const double cost = ms(Clock::now() - begin_);
    if (s.count.frames++) s.count.worst_gap_ms = std::max(s.count.worst_gap_ms, ms(begin_ - s.last));
    s.count.draw_ms += cost;
    s.count.worst_ms = std::max(s.count.worst_ms, cost);
    s.last = begin_;
}

} // namespace castlemist::ui
