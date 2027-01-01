/// @file
/// @brief The music of a cutscene (extract/cinematic_music.h).
#include "castlemist/extract/cinematic_music.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace castlemist::extract {

std::vector<CinematicMusicCue> cinematic_music(const CinematicView& view, int sequence, const std::function<const SoundRunSet*(uint32_t)>& script) {
    std::vector<CinematicMusicCue> out;
    if (sequence < 0 || static_cast<size_t>(sequence) >= view.sequence.size()) return out;
    const std::vector<CinematicGroupView>& groups = view.sequence[static_cast<size_t>(sequence)].trackGroup;
    for (size_t g = 0; g < groups.size(); ++g) {
        if (groups[g].kind != CinematicGroupKind::Audio) continue;
        for (const CinematicProperty& p : groups[g].prop) {
            const SoundRunSet* set = p.fileId ? script(p.fileId) : nullptr;
            if (!set || set->scripts.empty()) continue;
            for (const CinematicTrackView& t : groups[g].track)
                for (const CinematicTrigger& k : t.triggerKey) {
                    if (!k.token1) continue;
                    const SoundRunResult run = run_sound_cue(*set, k.token1);
                    for (const SoundRunMusic& m : run.music)
                        out.push_back({static_cast<double>(k.time) + m.delay, m.list, m.rank, static_cast<int>(g), m.all});
                    for (const SoundRunPlay& s : run.plays) {
                        const SoundRunScript& of = set->scripts[static_cast<size_t>(std::max(s.script, 0))];
                        if (s.sound < 0 || static_cast<size_t>(s.sound) >= of.music.size() || !of.music[static_cast<size_t>(s.sound)]) continue;
                        CinematicMusicCue c{static_cast<double>(k.time) + s.delay, s.name ? s.name : 1, -1, -1 - static_cast<int>(out.size())};
                        c.script = s.script > 0 ? of.fileId : p.fileId;
                        c.sound = s.sound;
                        c.volume = std::pow(10.0f, std::clamp(s.volumeDb, -100.0f, 24.0f) / 20.0f);
                        out.push_back(c);
                    }
                }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
    return out;
}

int cinematic_music_at(const std::vector<CinematicMusicCue>& cues, double time, const std::function<bool(size_t)>& over) {
    std::map<int, size_t> on;   // by group
    for (size_t i = 0; i < cues.size() && cues[i].at <= time; ++i) {
        const CinematicMusicCue& c = cues[i];
        if (c.list) {   // the list that is on already goes on
            if (const auto it = on.find(c.from); it == on.end() || cues[it->second].list != c.list) on[c.from] = i;
        } else if (c.all) on.clear();
        else on.erase(c.from);
    }
    int best = -1;
    for (const auto& [from, i] : on) {
        if (over && over(i)) continue;
        if (best < 0) best = static_cast<int>(i);
        const CinematicMusicCue &a = cues[i], &b = cues[static_cast<size_t>(best)];
        const bool newer = i > static_cast<size_t>(best);
        if (a.rank > b.rank || (a.rank == b.rank && newer == (a.list != b.list))) best = static_cast<int>(i);
    }
    return best;
}

} // namespace castlemist::extract
