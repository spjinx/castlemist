/// @file
/// @brief Which sounds play (world/sound_choice.h).
#include "castlemist/world/sound_choice.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {

float sound_score(const MapSoundSet& set, uint32_t sound, float loud) {
    const MapSoundDef& d = set.sounds[sound];
    loud = std::clamp(loud, 0.0f, 1.0f);
    const float step = std::min(std::floor(loud * 5.0f), 4.0f);
    // 1 is for a sound that is not your own character's.
    const float importance = std::min((static_cast<float>(set.kinds[d.kind].rank) + static_cast<float>(d.rank) + 2.0f * step + 1.0f) / 5.0f, 4.0f);
    return (importance + 1.0f) * loud;
}

void SoundChoice::step(const MapSoundSet& set, const std::vector<SoundAsk>& asks, float seconds) {
    struct One { const SoundAsk* ask; Now* now; float score; };
    std::vector<One> loops;
    std::map<uint64_t, Now> next;
    for (const SoundAsk& a : asks) {
        const auto [it, fresh] = next.try_emplace(a.key);
        if (!fresh) continue;
        if (const auto was = now_.find(a.key); was != now_.end()) it->second = was->second, it->second.since += seconds;
        if (set.sounds[a.sound].loop) loops.push_back({&a, &it->second, sound_score(set, a.sound, a.loud)});
        else it->second.on = true;
    }
    now_ = std::move(next);

    std::vector<size_t> ofKind(set.kinds.size(), 0);
    std::map<uint32_t, size_t> ofSound;
    size_t all = 0;
    const auto kind = [&](const One& o) { return set.sounds[o.ask->sound].kind; };
    const auto count = [&](const One& o, int by) {
        all += static_cast<size_t>(by);
        ofKind[kind(o)] += static_cast<size_t>(by);
        ofSound[o.ask->sound] += static_cast<size_t>(by);
    };
    const auto room = [&](const One& o) {
        return all < kMostSounds && ofKind[kind(o)] < set.kinds[kind(o)].most && ofSound[o.ask->sound] < set.sounds[o.ask->sound].most;
    };
    for (const One& o : loops)
        if (o.now->on) count(o, 1);
    std::stable_sort(loops.begin(), loops.end(), [](const One& a, const One& b) { return a.score > b.score; });
    for (const One& o : loops) {
        if (o.now->on || !room(o)) continue;
        o.now->woke = o.now->since > 0;
        o.now->on = true;
        o.now->since = 0;
        count(o, 1);
    }
    // No room: the strongest that waited long enough against the weakest that played long enough, one for each kind.
    std::vector<bool> swapped(set.kinds.size(), false);
    for (const One& in : loops) {
        if (in.now->on || in.now->since < kSoundWaits || swapped[kind(in)]) continue;
        for (auto out = loops.rbegin(); out != loops.rend() && out->score < in.score; ++out) {
            if (!out->now->on || out->now->since < kSoundHolds) continue;
            count(*out, -1);
            if (!room(in)) {   // it is another limit that is full
                count(*out, 1);
                continue;
            }
            *out->now = {};
            *in.now = {true, true, 0};
            count(in, 1);
            swapped[kind(in)] = true;
            break;
        }
    }
}

size_t SoundChoice::playing() const {
    return static_cast<size_t>(std::count_if(now_.begin(), now_.end(), [](const auto& n) { return n.second.on; }));
}
size_t SoundChoice::waiting() const { return now_.size() - playing(); }

} // namespace castlemist::world
