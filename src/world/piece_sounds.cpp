/// @file
/// @brief What a decoration keeps sounding like (castlemist/world/piece_sounds.h).

#include "castlemist/world/piece_sounds.h"

#include "castlemist/world/anim.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {
namespace {

namespace ex = castlemist::extract;

constexpr int kNumberShift = 60;   // a clip's number: 4 leads in, 8 goes round, 12 leads out
constexpr uint64_t kName = (uint64_t{1} << kNumberShift) - 1;
constexpr float kNoon = 12.0f;
constexpr float kListen = 180.0f;   // seconds: the longest wait of a decoration's call is about a minute
constexpr uint32_t kTries = 4;      // the waits are drawn

} // namespace

uint64_t PieceSounds::key(uint64_t clip) const {
    const uint64_t name = (clip ? clip : rest_clip_token()) & kName;
    return byClip.count(name) ? name : 0;
}


PieceSounds piece_sounds(const ex::SoundScriptView& script, const ex::SoundRunSet& programs, float scale) {
    PieceSounds out;
    ex::SoundRunOptions with;
    with.properties = ex::merge_sound_settings(ex::sound_run_defaults(programs), ex::sound_run_piece(programs, scale));
    with.globals = ex::sound_run_hour(kNoon);
    with.modelScale = std::isfinite(scale) && scale > 0 ? scale : 1.0f;
    with.maxSeconds = kListen;
    /// @p start: run again with other draws.
    const auto take = [&](const auto& start, std::vector<PieceSounds::Play>& to) {
        std::map<size_t, std::vector<float>> calls;   // the waits between a call's starts
        for (uint32_t n = 1; n <= kTries; ++n) {
            with.seed = n;
            const ex::SoundRunResult run = start();
            std::map<size_t, float> last;
            for (const ex::SoundRunPlay& p : run.plays) {
                if (p.script != 0 || p.sound < 0 || static_cast<size_t>(p.sound) >= script.sounds.size()) continue;
                const auto sound = static_cast<size_t>(p.sound);
                const ex::ScriptSound& s = script.sounds[sound];
                if (s.files.empty()) continue;
                if (s.loopMode != 1 && !(s.repeatTime.hi > 0)) {   // heard once, unless the code comes back to it
                    const auto [at, first] = last.try_emplace(sound, p.delay);
                    if (!first && p.delay > at->second) calls[sound].push_back(p.delay - at->second);
                    at->second = p.delay;
                } else if (n == 1 && std::ranges::find(to, sound, &PieceSounds::Play::sound) == to.end()) {
                    to.push_back({sound, std::pow(10.0f, std::min(p.volumeDb, 0.0f) / 20.0f)});
                }
            }
        }
        for (const auto& [sound, waits] : calls)
            if (std::ranges::find(to, sound, &PieceSounds::Play::sound) == to.end()) {
                const auto [lo, hi] = std::ranges::minmax(waits);
                to.push_back({sound, 1.0f, lo, hi});
            }
    };
    take([&] { return ex::run_sound_script(programs, with); }, out.always);
    for (const ex::ScriptTrigger& t : script.triggers) {
        if ((t.name & kName) == 0) continue;
        std::vector<PieceSounds::Play>& plays = out.byClip.try_emplace(t.name & kName, out.always).first->second;
        if (t.name >> kNumberShift == 12) continue;
        for (const ex::ScriptMarker& m : t.markers)
            if (m.cue) take([&] { return ex::run_sound_cue(programs, m.cue, with); }, plays);
    }
    return out;
}

} // namespace castlemist::world
