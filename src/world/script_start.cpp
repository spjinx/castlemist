/// @file
/// @brief started_sounds (world/script_start.h).
#include "castlemist/world/script_start.h"

#include "castlemist/extract/audio_view.h"
#include "castlemist/world/map_sound_set.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace castlemist::world {

namespace ex = castlemist::extract;

namespace {
/// A bird comes every 10 to 90 seconds: long enough to count them, and a few times over, for each time is another draw.
constexpr float kListenSeconds = 120.0f;
constexpr uint32_t kListens = 4;
} // namespace

std::vector<StartedSound> started_sounds(const ex::SoundRunSet& set, uint32_t script, const std::function<bool(uint32_t, uint32_t)>& repeats) {
    struct Heard { size_t times[2] = {0, 0}; bool plays[2] = {false, false}; double volume = 0; size_t all = 0; bool goesOn = false; };
    std::map<std::pair<int, int>, Heard> found;
    for (const int night : {0, 1})
        for (uint32_t listen = 0; listen < kListens; ++listen) {
            ex::SoundRunOptions o;
            o.globals = ex::sound_run_hour(night ? kSoundNightHour : kSoundDayHour);
            o.seed = 1 + listen * 7919;
            o.maxSeconds = kListenSeconds;
            for (const ex::SoundRunPlay& p : ex::run_sound_script(set, o).plays) {
                if (p.script < 0 || p.sound < 0) continue;
                const ex::SoundRunScript& s = set.scripts[static_cast<size_t>(p.script)];
                const bool loops = static_cast<size_t>(p.sound) < s.endless.size() && s.endless[static_cast<size_t>(p.sound)];
                const bool goesOn = loops || repeats(p.script ? s.fileId : script, static_cast<uint32_t>(p.sound));
                // What goes on is started once, and which one can be a draw: the first run decides. A single sound that
                // plays at the very start belongs to the start, not to the place.
                if (goesOn ? listen > 0 : !(p.delay > 0)) continue;
                Heard& h = found[{p.script, p.sound}];
                h.goesOn = goesOn;
                h.plays[night] = true;
                ++h.times[night];
                ++h.all;
                h.volume += std::pow(10.0, std::clamp(static_cast<double>(p.volumeDb), -100.0, 24.0) / 20.0);
            }
        }
    std::vector<StartedSound> out;
    for (const auto& [at, h] : found) {
        StartedSound s;
        s.script = at.first ? set.scripts[static_cast<size_t>(at.first)].fileId : script;
        s.sound = static_cast<uint32_t>(at.second);
        s.day = h.plays[0];
        s.night = h.plays[1];
        s.volume = static_cast<float>(h.volume / static_cast<double>(h.all));
        const size_t most = std::max(h.times[0], h.times[1]);
        if (!h.goesOn) s.every = kListenSeconds * kListens / static_cast<float>(most);
        out.push_back(s);
    }
    return out;
}

ex::SoundRunSet read_script_programs(const std::vector<uint8_t>& bytes, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                                     const nlohmann::json& tpl) {
    const ex::SoundScriptView own = ex::read_sound_script(bytes, tpl);
    if (!own.ok) return {};
    const std::vector<ex::SharedSoundScript> uses = ex::read_shared_scripts(own, bytes, readFile, tpl, true);
    std::vector<std::pair<uint32_t, const ex::SoundScriptView*>> others;
    for (const ex::SharedSoundScript& s : uses) others.emplace_back(s.from.fileId, &s.view);
    return ex::sound_run_set(own, others);
}

} // namespace castlemist::world
