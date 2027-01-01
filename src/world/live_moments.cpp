/// @file
/// @brief The last seconds of the game's camera (castlemist/world/live_moments.h).

#include "castlemist/world/live_moments.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>

namespace castlemist::world {
namespace {

float degrees_between(const float a[3], const float b[3]) {
    // By the chord: acos of a dot product near 1 loses these small angles.
    const float chord = std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    return 2 * std::asin(std::min(chord / 2, 1.0f)) * 57.29578f;
}

} // namespace

double unix_from_file_time(uint64_t ticks) { return static_cast<double>(static_cast<int64_t>(ticks) - 116444736000000000ll) * 1e-7; }

double unix_now() {
    FILETIME f;
    GetSystemTimePreciseAsFileTime(&f);
    return unix_from_file_time(static_cast<uint64_t>(f.dwHighDateTime) << 32 | f.dwLowDateTime);
}

double picture_time(double made, double written) {
    constexpr double kLongestWrite = 10;
    return made > 0 && written >= made && written - made <= kLongestWrite ? made : written;
}

void LiveMoments::add(const LivePlace& place, double at) {
    if (!kept_.empty() && at < kept_.back().at) kept_.clear();   // the PC's clock was set back
    kept_.push_back({at, place});
    while (kept_.front().at < at - kMomentsKept) kept_.pop_front();
}

std::optional<PickedMoment> LiveMoments::pick(double time) const {
    const Moment* best = nullptr;
    for (const Moment& m : kept_)
        if (m.at <= time) best = &m;
    if (!best || time - best->at > kPictureBefore) return std::nullopt;
    PickedMoment out;
    out.place = best->place;
    out.before = time - best->at;
    // The one reading before the window counts too: it held until the next came.
    const Moment* held = nullptr;
    const auto compare = [&](const Moment& m) {
        if (m.place.map_id != out.place.map_id || m.place.process != out.place.process) return false;
        const LivePlace &a = m.place, &b = out.place;
        out.moved = std::max(out.moved, std::hypot(a.eye[0] - b.eye[0], a.eye[1] - b.eye[1], a.eye[2] - b.eye[2]));
        out.turned = std::max(out.turned, degrees_between(a.look, b.look));
        out.zoomed = std::max(out.zoomed, std::fabs(a.fov - b.fov) * 57.29578f);
        return true;
    };
    for (const Moment& m : kept_) {
        if (m.at < time - kPictureBefore) held = &m;
        else if (m.at <= time + kPictureAfter && !compare(m)) return std::nullopt;
    }
    if (held && !compare(*held)) return std::nullopt;
    // Without a reading from before the window nobody knows what the camera did at its start.
    out.still = held && out.moved < kStillMoved && out.turned < kStillTurned && out.zoomed < kStillZoomed;
    return out;
}

LiveRecorder::LiveRecorder(std::wstring block) : thread_([this, name = std::move(block)] { run(name); }) {}

LiveRecorder::~LiveRecorder() {
    stop_ = true;
    thread_.join();
}

void LiveRecorder::run(const std::wstring& block) {
    const LiveLink link(block);
    LiveWatch watch;
    while (!stop_) {
        LivePlace now;
        const bool read = link.read(now);
        const double at = unix_now();
        {
            const std::lock_guard<std::mutex> lock(m_);
            if (watch.feed(read ? &now : nullptr, at)) moments_.add(now, at);
            state_ = watch.state(at);
        }
        Sleep(5);
    }
}

LiveState LiveRecorder::state() const {
    const std::lock_guard<std::mutex> lock(m_);
    return state_;
}

std::optional<PickedMoment> LiveRecorder::pick(double time) const {
    const std::lock_guard<std::mutex> lock(m_);
    return moments_.pick(time);
}

} // namespace castlemist::world
