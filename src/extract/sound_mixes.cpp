/// @file
/// @brief castlemist/extract/sound_mixes.h.
#include "castlemist/extract/sound_mixes.h"

#include "castlemist/extract/sound_code.h"
#include "castlemist/native/gw2model.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>

namespace castlemist::extract {

namespace cm = castlemist::model;

namespace {

struct GameMix { const char* label; const char* title; const char* when; };
/// The mixes the game's program turns on by itself, in the order they are shown.
constexpr GameMix kGameMixes[] = {
    {"default", "Normal", "nothing else is on"},
    {"combat", "In a fight", "you fight"},
    {"underwtr", "Under water", "the camera is below the water"},
    {"underwtrcbt", "Fight under water", "you fight below the water"},
    {"plyrdowned", "Downed", "you are down"},
    {"plyrdeath", "Dead", "you are dead"},
    {"deathshroud", "Necromancer's shroud", "you are in the shroud"},
    {"cinematics", "Cutscene film", "a film plays"},
    {"cinematicsct", "Cutscene", "a cutscene plays in the world"},
    {"cinemalc", "Small cutscene", "another kind of cutscene plays"},
    {"cinematicvst", "Vista", "you look at a vista"},
    {"loading", "Loading screen", "a map loads"},
};

constexpr std::pair<const char*, const char*> kKinds[] = {
    {"ui", "Screen and buttons"}, {"music", "Music"}, {"cinematics", "Cutscene sounds"}, {"voicecinema", "Cutscene voices"},
    {"voice", "Voices"}, {"voiceloud", "Loud voices"}, {"voicegut", "Grunts and shouts"}, {"ambient", "Background"},
    {"propsmall", "Small things"}, {"propmed", "Things"}, {"proparch", "Buildings"}, {"foley", "Clothes and gear"},
    {"footsteps", "Steps"}, {"footstepscrt", "Creatures' steps"}, {"bodyfalls", "Falling bodies"}, {"wtrmovement", "Swimming"},
    {"boss", "Bosses"}, {"bossnoduck", "Bosses, always loud"}, {"bossonhit", "Hits by bosses"}, {"regionnotify", "Area events"},
    {"instrument", "Instruments"}, {"cmbtarea", "Fight: areas"}, {"cmbtchar", "Fight: characters"}, {"cmbthitfx", "Fight: hit effects"},
    {"cmbtproj", "Fight: missiles"}, {"cmbtswsh", "Fight: swings"}, {"cmbtonhit", "Fight: hits"}, {"cmbtturret", "Fight: turrets"},
    {"localonhit", "Your hits"}, {"localplayer", "Your skills"}};

float plain(float v, float otherwise) { return std::isfinite(v) ? v : otherwise; }

} // namespace

const SoundMix* SoundMixes::find(const std::string& label) const {
    const auto it = std::find_if(mixes.begin(), mixes.end(), [&](const SoundMix& m) { return m.label == label; });
    return it == mixes.end() ? nullptr : &*it;
}

MixKind SoundMixes::of(const std::string& label, uint64_t kind) const {
    for (const SoundMix* m : {find(label), mixes.empty() ? nullptr : &mixes.front()})
        if (m)
            for (const MixKind& k : m->kinds)
                if (k.name == kind) return k;
    return {kind};
}

SoundMixes read_sound_mixes(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl) {
    SoundMixes out;
    try {
        const auto s = cm::Extractor(bytes, tpl).parseAudioSettings();
        for (const auto& shot : s.snapshots) {
            SoundMix m;
            m.name = shot.name;
            m.label = m.title = script_token_label(shot.name);
            m.in = plain(shot.blendIn, 0);
            m.out = plain(shot.blendOut, 0);
            m.rank = shot.priority;
            for (const GameMix& g : kGameMixes)
                if (m.label == g.label) {
                    m.title = g.title;
                    m.when = g.when;
                    m.game = true;
                }
            for (const auto& c : shot.categories)
                if (shot.name == s.defaultSnapshot || (c.flags & 1)) m.kinds.push_back({c.name, plain(c.volume, 1), plain(c.lowPass, 0), plain(c.highPass, 0)});
            out.mixes.push_back(std::move(m));
        }
        const auto place = [&](const SoundMix& m) {
            if (m.name == s.defaultSnapshot) return size_t(0);
            size_t i = 0;
            while (i < std::size(kGameMixes) && m.label != kGameMixes[i].label) ++i;
            return i + 1;
        };
        std::stable_sort(out.mixes.begin(), out.mixes.end(), [&](const SoundMix& a, const SoundMix& b) {
            const size_t x = place(a), y = place(b);
            return x != y ? x < y : a.label < b.label;
        });
    } catch (const std::exception&) {
        out = {};
    }
    return out;
}

float dull_hz(float low) { return low > 0 ? -8000.0f * std::log10(std::min(low, 1.0f)) : 0.0f; }
float thin_hz(float high) { return high > 0 ? -8000.0f * std::log10(1.0f - std::min(high, 0.999f)) : 0.0f; }

std::string sound_kind_title(const std::string& label) {
    for (const auto& [word, title] : kKinds)
        if (label == word) return title;
    return label;
}

SoundDucks sound_ducks(const SoundScriptView& script) {
    SoundDucks out;
    const SoundRunSet set = sound_run_set(script);
    if (set.scripts.empty()) return out;
    std::map<uint64_t, SoundRunEase> eases;
    std::map<uint64_t, SoundRunEase> written;   // in a program that did not get there: it waits for something of the game
    SoundRunOptions options;
    options.maxSeconds = 0;
    for (size_t h = 0; h < script.handlers.size(); ++h) {
        const std::vector<SoundCodeOp>& ops = set.scripts.front().code[h].ops;
        const auto calls = [&](uint16_t id) { return std::any_of(ops.begin(), ops.end(), [&](const SoundCodeOp& o) { return o.op == SoundOp::Call && o.arg == id; }); };
        const bool ducks = calls(45);
        out.any = out.any || ducks;
        if (!ducks && !calls(44)) continue;
        for (size_t i = 3; i < ops.size(); ++i)
            if (ops[i].op == SoundOp::Call && ops[i].arg == 44 && ops[i - 1].op == SoundOp::PushWord && ops[i - 2].op == SoundOp::PushNumber && ops[i - 3].op == SoundOp::PushNumber)
                written.try_emplace(ops[i - 1].word, SoundRunEase{ops[i - 1].word, ops[i - 2].number, ops[i - 3].number});
        const SoundRunResult r = run_sound_handler(set, static_cast<int>(h), options);
        for (const SoundRunEase& e : r.eases) eases.try_emplace(e.kind, e);
        std::map<uint64_t, SoundRunDuck> last;   // a program may set one kind twice: the later one stands
        for (const SoundRunDuck& d : r.ducks) last[d.kind] = d;
        for (const SoundRunDuck& d : r.ducks) {
            const auto it = last.find(d.kind);
            if (it == last.end()) continue;
            const SoundRunDuck now = it->second;
            last.erase(it);
            // The game takes no more than nothing off.
            const float near_db = std::min(now.near_db, 0.0f), far_db = std::min(now.far_db, 0.0f);
            if (near_db == 0 && far_db == 0) continue;
            const auto same = std::find_if(out.rows.begin(), out.rows.end(), [&](const SoundDuck& x) {
                return x.kind == now.kind && x.near_m == now.near_m && x.far_m == now.far_m && x.near_db == near_db && x.far_db == far_db;
            });
            const std::string& name = script.handlers[h].label;
            if (same != out.rows.end()) same->handlers.push_back(name);
            else out.rows.push_back({now.kind, now.near_m, now.far_m, near_db, far_db, 2, 2, {name}});
        }
    }
    eases.merge(written);
    for (SoundDuck& d : out.rows)
        if (const auto e = eases.find(d.kind); e != eases.end()) {
            d.in = std::max(e->second.in, 0.1f);
            d.out = std::max(e->second.out, 0.1f);
        }
    return out;
}

} // namespace castlemist::extract
