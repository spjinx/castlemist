/// @file
/// @brief The sounds a weapon skin has of its own (castlemist/extract/weapon_sound.h).

#include "castlemist/extract/weapon_sound.h"

#include <algorithm>

#include "castlemist/native/gw2model_types.hpp"

namespace castlemist::extract {

std::vector<WeaponSound> weapon_sounds(const std::vector<const SoundScriptView*>& scripts, const SoundRunSet& set, uint32_t seed) {
    std::vector<WeaponSound> out;
    SoundRunOptions o;
    o.properties = sound_run_defaults(set);
    o.seed = seed;
    for (const std::string state : kWeaponStates) {
        const size_t first = out.size();
        const auto add = [&](const std::string& clip, const std::string& cue, float time, size_t script, int sound) {
            const SoundScriptView& view = *scripts[script];
            const std::string label = cue;
            if (std::any_of(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(),
                            [&](const WeaponSound& s) { return s.sound == view.sounds[static_cast<size_t>(sound)].label && s.script == static_cast<int>(script); }))
                return;
            WeaponSound s{state, clip, label, time, 0.0f, static_cast<int>(script), view.sounds[static_cast<size_t>(sound)].label, {}};
            for (const ScriptFile& f : view.sounds[static_cast<size_t>(sound)].files)
                if (f.fileId) s.files.push_back(f.fileId);
            out.push_back(std::move(s));
        };
        const auto run = [&](const std::string& clip, uint64_t cue, float time, size_t script, int sound) {
            o.script = static_cast<int>(script);
            const SoundRunResult r = run_sound_cue(set, cue, o);
            for (const SoundRunPlay& p : r.plays)
                if (p.sound >= 0) {
                    const size_t before = out.size();
                    add(clip, script_token_label(cue), time + p.delay, static_cast<size_t>(p.script), p.sound);
                    if (out.size() > before) out.back().volumeDb = p.volumeDb;
                }
            if (!r.found && sound >= 0) add(clip, script_token_label(cue), time, script, sound);
        };
        const uint64_t on = castlemist::model::tokenizeBoneName("on" + state);
        if (std::any_of(scripts.begin(), scripts.end(), [&](const SoundScriptView* s) {
                return std::any_of(s->handlers.begin(), s->handlers.end(), [&](const ScriptHandler& h) { return h.name == on; });
            }))
            run("", on, 0.0f, 0, -1);
        for (char letter = 'a'; letter <= 'f'; ++letter)
            for (const char* part : {"", "04", "08", "12"}) {   // a whole clip, or how it begins, goes on and ends
                const std::string clip = state + letter + part;
                const uint64_t token = castlemist::model::tokenizeBoneName(clip);
                for (size_t s = 0; s < scripts.size(); ++s)
                    for (const ScriptTrigger& t : scripts[s]->triggers)
                        if (t.name == token)
                            for (const ScriptMarker& m : t.markers) run(clip, m.cue, m.time, s, m.sound);
            }
        std::stable_sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
    }
    return out;
}

} // namespace castlemist::extract
