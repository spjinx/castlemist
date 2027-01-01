/// @file
/// @brief The last seconds of the running game's camera with their times, to find the one a
///        screenshot was taken from (world/live_place.h reads them).
/// @ingroup world
///
/// All times are seconds since 1970 (UTC), the clock the times of files are in.
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "castlemist/world/live_place.h"

namespace castlemist::world {

/// Now, as the times of files are counted.
double unix_now();
/// A file's time (100 ns since 1601), counted the same way.
double unix_from_file_time(uint64_t ticks);

/// @brief The time a picture's file says it was taken: when it was made, unless that cannot be. A copy
///        keeps its last write and gets a new making; Windows gives a file made again under a name that was
///        just deleted the old making.
double picture_time(double made, double written);

/// The camera for one picture, and how sure that is.
struct PickedMoment {
    LivePlace place;
    double before = 0;    ///< seconds from this reading to the picture's time
    /// How far the camera moved (map units), turned (degrees) and zoomed (degrees) in the time the picture can be of.
    float moved = 0, turned = 0, zoomed = 0;
    bool still = false;   ///< it did none of these: this is the picture's camera, whatever moment it was
};

/// @brief The readings of the last seconds.
class LiveMoments {
public:
    void add(const LivePlace& place, double at);
    void clear() { kept_.clear(); }
    size_t size() const { return kept_.size(); }
    /// The camera of a picture whose file was made at @p time. None when the game gave no place in the
    /// seconds before it, or changed the map in them.
    std::optional<PickedMoment> pick(double time) const;

private:
    struct Moment {
        double at;
        LivePlace place;
    };
    std::deque<Moment> kept_;
};
inline constexpr double kMomentsKept = 20;    ///< seconds
/// A picture is of a moment between these: the file is made after the frame, once the game has packed it.
inline constexpr double kPictureBefore = 1.0, kPictureAfter = 0.1;
/// Below these the camera stands still.
inline constexpr float kStillMoved = 0.5f, kStillTurned = 0.05f, kStillZoomed = 0.1f;

/// @brief Reads the game on a thread of its own, so a busy window misses nothing.
class LiveRecorder {
public:
    /// @param block the shared memory's name (LiveLink).
    explicit LiveRecorder(std::wstring block);
    ~LiveRecorder();
    LiveRecorder(const LiveRecorder&) = delete;
    LiveRecorder& operator=(const LiveRecorder&) = delete;

    LiveState state() const;
    std::optional<PickedMoment> pick(double time) const;

private:
    void run(const std::wstring& block);
    mutable std::mutex m_;
    LiveMoments moments_;
    LiveState state_ = LiveState::Never;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

} // namespace castlemist::world
