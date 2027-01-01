/// @file
/// @brief castlemist/ui/sound_programs.h.
/// @ingroup ui

#include "castlemist/ui/sound_programs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace castlemist::ui::shell {

namespace ex = castlemist::extract;

namespace {

std::string seconds_label(float s) {
    char b[24];
    std::snprintf(b, sizeof b, "%.2g s", static_cast<double>(s));
    return b;
}

} // namespace

ScriptPrograms script_programs(const ex::SoundScriptView& own, const std::vector<SharedScript>& uses) {
    ScriptPrograms p;
    std::vector<std::pair<uint32_t, const ex::SoundScriptView*>> others;
    for (const SharedScript& s : uses) others.emplace_back(s.fileId, s.view.get());
    p.set = ex::sound_run_set(own, others);
    ex::SoundRunOptions o;
    o.properties = ex::sound_run_defaults(p.set);
    p.first.assign(own.handlers.size(), -1);
    for (size_t i = 0; i < p.first.size(); ++i) {
        const ex::SoundRunResult r = ex::run_sound_handler(p.set, static_cast<int>(i), o);
        if (!r.plays.empty()) p.first[i] = played_sound(r.plays.front());
    }
    return p;
}

int played_sound(const ex::SoundRunPlay& play) {
    return play.script <= 0 ? play.sound : shared_sound_id(static_cast<size_t>(play.script - 1), play.sound);
}

float db_factor(float db) { return std::pow(10.0f, std::clamp(db, -100.0f, 24.0f) / 20.0f); }
float semitone_rate(float semitones) { return std::pow(2.0f, std::clamp(semitones, -48.0f, 48.0f) / 12.0f); }

HandlerRun run_script_handler(const ScriptPrograms& programs, const ex::SoundScriptView& own, const std::vector<SharedScript>& uses,
                              int handler, const std::vector<ex::SoundRunSetting>& picked) {
    HandlerRun out;
    if (handler < 0 || static_cast<size_t>(handler) >= own.handlers.size()) return out;
    ex::SoundRunOptions o;
    o.properties = ex::merge_sound_settings(ex::sound_run_defaults(programs.set), picked);
    const ex::SoundRunResult r = ex::run_sound_handler(programs.set, handler, o);
    const std::string& name = own.handlers[static_cast<size_t>(handler)].label;
    out.line = name.empty() ? "It" : name;
    if (r.plays.empty()) {
        if (!r.error.empty()) out.line += " stops: " + r.error + ".";
        else if (!r.missing.empty()) out.line += " asks for " + r.missing.front() + ", which none of its scripts has.";
        else out.line += " plays nothing with these values.";
        return out;
    }
    const ex::SoundRunPlay& first = r.plays.front();
    out.sound = played_sound(first);
    out.volume = db_factor(first.volumeDb);
    out.pitch = semitone_rate(first.pitch);
    out.line += " plays ";
    constexpr size_t kNamed = 3;
    for (size_t i = 0; i < r.plays.size() && i < kNamed; ++i) {
        const ex::SoundRunPlay& p = r.plays[i];
        if (i) out.line += i + 1 == r.plays.size() ? " and " : ", ";
        const ScriptSoundAt at = script_sound_at(&own, uses, played_sound(p));
        out.line += at ? at.sound().label : ex::script_token_label(p.name);
        if (p.delay > 0.0f) out.line += " after " + seconds_label(p.delay);
    }
    if (r.plays.size() > kNamed) out.line += " and " + std::to_string(r.plays.size() - kNamed) + (r.cut ? " or more" : "") + " others";
    if (!r.needsGame.empty()) out.line += ". Part of it depends on the running game";
    return out;
}

int script_ground_step(const ex::SoundScriptView& script, const ScriptPrograms* programs, const std::string& ground) {
    if (programs) {
        ex::SoundRunOptions o;
        o.properties = ex::merge_sound_settings(ex::sound_run_defaults(programs->set), {ex::SoundRunSetting{"terraintype", ground, 0.0f}});
        // The handlers an animation's step calls, a large foot before a small one.
        for (const char* step : {"hfootlg", "hwalkheel", "hfootmd", "hfootsm"}) {
            for (const ex::SoundRunPlay& p : ex::run_sound_cue(programs->set, std::string(step), o).plays) {
                if (p.script != 0) continue;
                for (const ex::ScriptStep& st : script.footsteps.steps)
                    if (st.sound == p.sound && st.ground == ground) return p.sound;
            }
        }
    }
    return script_ground_sound(script, ground);
}

} // namespace castlemist::ui::shell
