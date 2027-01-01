/// @file
/// @brief Clips played one after another with no blend between them, as the game plays a clip in
///        parts: its start, its loop, its end (docs/research/gw2-engine-model-parts.md, chapter 4).
/// @ingroup render

#pragma once

#include <cmath>
#include <vector>

namespace castlemist::render {

/// @brief What is still to play; the first clip is the one on show. Both 3D views step one of
///        these beside their own clock, so the shared index means the same clip in both.
struct ClipRun {
    std::vector<int> clips;
    bool repeat = true;   ///< the last clip goes round; false: it plays once and its last pose stays
    bool operator==(const ClipRun&) const = default;

    bool on() const { return !clips.empty(); }
    /// Another clip follows the one on show.
    bool more() const { return clips.size() > 1; }
};

/// @brief One step of the clock.
struct ClipStep {
    int clip = -1;        ///< the clip on show now
    float time = 0;
    bool ended = false;   ///< it stands on its last pose: playback is over
};

/// @brief Where @p run is once its clip's time has reached @p time seconds. What lies past the end of
///        a clip counts for the next one; clips that are over leave @p run, which is empty once it ended.
///        @p duration(clip) gives a clip's length in seconds.
template <class Duration>
ClipStep step_clip_run(ClipRun& run, float time, const Duration& duration) {
    ClipStep s;
    if (!run.on()) return s;
    s.clip = run.clips.front();
    s.time = time;
    while (run.more() && s.time >= duration(run.clips.front())) {
        const float length = duration(run.clips.front());
        s.time -= length > 0 ? length : 0;
        run.clips.erase(run.clips.begin());
        s.clip = run.clips.front();
    }
    const float length = duration(s.clip);
    if (run.more() || s.time < length) return s;
    if (run.repeat && length > 1e-4f) {
        if (s.time > length) s.time = std::fmod(s.time, length);
        return s;
    }
    s.time = length > 0 ? length : 0;
    s.ended = true;
    run.clips.clear();
    return s;
}

} // namespace castlemist::render
