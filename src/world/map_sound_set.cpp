/// @file
/// @brief build_map_sound_set, the content pack reader and the picking rules (world/map_sound_set.h).
#include "castlemist/world/map_sound_set.h"

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/frame.h"

#include "nlohmann/json.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <thread>

namespace castlemist::world {

namespace cm = castlemist::model;
namespace nd = castlemist::cntc;

namespace {

/// A {value, type, random} param as its [min, max] (exportgltf/map_sound_export.cpp, factor_range).
std::pair<float, float> factor_range(const cm::SoundParam& p) {
    float lo = 1, hi = 1;
    if (p.type == 1 && (p.randomMin != 0 || p.randomMax != 0)) {
        lo = std::min(p.randomMin, p.randomMax);
        hi = std::max(p.randomMin, p.randomMax);
    } else if (p.value != 0) {
        lo = hi = p.value;
    }
    if (!std::isfinite(lo) || !std::isfinite(hi)) lo = hi = 1;
    return {lo, hi};
}

std::string files_key(const cm::MetaSound& m) {
    std::set<uint32_t> ids;
    for (const cm::SoundFile& f : m.files) ids.insert(f.fileId);
    std::string key = m.loopMode == 1 ? "loop" : "repeat";
    for (uint32_t id : ids) key += " " + std::to_string(id);
    return key;
}

bool take_range(MapSoundDef& d, float offset, float scale, const std::vector<std::pair<float, float>>& points) {
    if (!std::isfinite(offset) || !std::isfinite(scale) || scale <= 0) return false;
    d.minRange = std::max(offset, 0.0f);
    d.maxRange = d.minRange + scale;
    d.rolloff.clear();
    for (const auto& [o, v] : points)
        if (std::isfinite(o) && std::isfinite(v)) d.rolloff.emplace_back(std::clamp(o, 0.0f, 1.0f), std::clamp(v, 0.0f, 1.0f));
    if (d.rolloff.size() < 2) d.rolloff.clear();
    std::stable_sort(d.rolloff.begin(), d.rolloff.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return true;
}

struct Script {
    cm::SoundScript script;
    HandlerCode handlers;
    std::map<size_t, uint32_t> defs;   ///< sound index -> MapSoundSet::sounds
};

/// Scripts of underwater drones the land slot names on some maps (tools/unity, Ambience.UnderwaterScripts).
bool drone_script(uint32_t id, const cm::SoundScript& s) {
    if (id == 2666519 || id == 729665 || id == 771358) return true;
    if (s.sounds.empty()) return false;
    for (const cm::MetaSound& m : s.sounds)
        if (cm::detokenizeName64(m.name).rfind("drnundwtr", 0) != 0) return false;
    return true;
}

} // namespace

MapSoundSet build_map_sound_set(const WorldScene& scene, const MapDef& def,
                                const std::function<std::vector<uint8_t>(uint32_t)>& readFile, const nlohmann::json& tpl,
                                uint32_t audioSettings, const std::function<bool()>& stop) {
    MapSoundSet out;
    std::map<uint64_t, cm::Extractor::AudioSettings::Category> categories;
    if (audioSettings) {
        try {
            const std::vector<uint8_t> bytes = readFile(audioSettings);
            if (!bytes.empty())
                for (auto& c : cm::Extractor(bytes, tpl).parseAudioSettings().categories) categories.emplace(c.name, std::move(c));
        } catch (const std::exception&) {}   // no category ranges then
    }
    std::map<uint32_t, std::optional<Script>> scripts;
    auto load = [&](uint32_t id) -> Script* {
        auto it = scripts.find(id);
        if (it == scripts.end()) {
            std::optional<Script> s;
            try {
                const std::vector<uint8_t> bytes = readFile(id);
                if (!bytes.empty()) {
                    Script got;
                    got.script = cm::Extractor(bytes, tpl).parseSoundScript();
                    if (got.script.present) {
                        if (!got.script.handlers.empty()) got.handlers = cm::Extractor(bytes, tpl).parseScriptLinks().handlerCode;
                        s = std::move(got);
                    }
                }
            } catch (const std::exception&) {}   // an unreadable script is a silent one
            if (!s) ++out.unread;
            it = scripts.emplace(id, std::move(s)).first;
        }
        return it->second ? &*it->second : nullptr;
    };
    auto def_of = [&](uint32_t id, Script& s, size_t i) {
        if (const auto it = s.defs.find(i); it != s.defs.end()) return it->second;
        const cm::MetaSound& m = s.script.sounds[i];
        MapSoundDef d;
        d.script = id;
        d.index = static_cast<uint32_t>(i);
        d.name = cm::detokenizeName64(m.name);
        for (const cm::SoundFile& f : m.files)
            if (f.fileId) d.files.push_back({f.fileId, std::isfinite(f.weight) ? f.weight : 1.0f, std::isfinite(f.volume) ? f.volume : 1.0f});
        d.loop = m.loopMode == 1;
        if (!d.loop) {
            d.waitMin = std::isfinite(m.repeatTime.min) ? std::max(m.repeatTime.min, 0.0f) : 0.0f;
            d.waitMax = std::isfinite(m.repeatTime.max) ? std::max(m.repeatTime.max, d.waitMin) : d.waitMin;
        }
        const auto [vlo, vhi] = factor_range(m.volume);
        const float whole = std::isfinite(s.script.volume) && s.script.volume > 0 ? s.script.volume : 1.0f;
        d.volume = std::clamp((vlo + vhi) * 0.5f * whole, 0.0f, 1.0f);
        std::tie(d.pitchMin, d.pitchMax) = factor_range(m.pitch);
        bool ranged = false;
        if (m.hasAttenuation && m.attenuationVolume.hasEnvelope) {
            const cm::SoundEnvelope& e = m.attenuationVolume.envelope;
            ranged = take_range(d, e.inputOffset, e.inputScale, e.points);
        }
        if (!ranged)
            if (const auto c = categories.find(m.category); c != categories.end() && c->second.hasRange)
                ranged = take_range(d, c->second.rangeOffset, c->second.rangeScale, c->second.points);
        if (!ranged) {
            d.minRange = kDefaultSoundMin;
            d.maxRange = kDefaultSoundMax;
        }
        out.sounds.push_back(std::move(d));
        return s.defs.emplace(i, static_cast<uint32_t>(out.sounds.size() - 1)).first->second;
    };

    std::map<uint32_t, std::set<std::string>> playedAt;   // prop -> the files that already play there
    for (const PropSoundEmitter& e : prop_sound_emitters(scene, def)) {
        if (stop && stop()) return out;
        Script* s = load(e.script);
        if (!s) continue;
        const PropInstance& p = scene.props[e.prop];
        MapSoundSpot at;
        at.prop = e.prop;
        for (int k = 0; k < 3; ++k) at.pos[k] = p.world[12 + k];
        if (!std::isfinite(at.pos[0]) || !std::isfinite(at.pos[1]) || !std::isfinite(at.pos[2])) continue;
        for (size_t i : prop_sound_plan(s->script, p.animSequence, s->handlers).play) {
            if (!playedAt[e.prop].insert(files_key(s->script.sounds[i])).second) continue;
            at.sound = def_of(e.script, *s, i);
            if (!out.sounds[at.sound].files.empty()) out.spots.push_back(at);
        }
    }

    // The beds. The map objects give one script for day and night together (its names tell them apart).
    const MapAmbience ambience = map_ambience(scene, def);
    std::set<std::pair<uint32_t, bool>> done;
    for (const MapSoundUse& u : ambience.uses) {
        if (stop && stop()) return out;
        const bool below = u.kind == MapSoundKind::AmbientDayUnderwater || u.kind == MapSoundKind::AmbientNightUnderwater;
        const bool nightOnly = ambience.fromAudi && (u.kind == MapSoundKind::AmbientNightSurface || u.kind == MapSoundKind::AmbientNightUnderwater);
        const bool dayOnly = ambience.fromAudi && !nightOnly;
        Script* s = load(u.script);
        if (!s) continue;
        const bool underwater = below || drone_script(u.script, s->script);
        if (!ambience.fromAudi && !done.emplace(u.script, underwater).second) continue;
        std::vector<std::string> names, files;
        std::vector<bool> loops;
        for (const cm::MetaSound& m : s->script.sounds) {
            names.push_back(cm::detokenizeName64(m.name));
            loops.push_back(m.loopMode == 1);
            files.push_back(files_key(m));
        }
        for (const auto& [i, when] : pick_bed_sounds(names, loops, files)) {
            const cm::MetaSound& m = s->script.sounds[i];
            if (m.files.empty()) continue;
            // A bird or a gust: its start delay is how often it comes (the Unity importer's reading).
            const bool delayed = m.loopMode != 1 && !(m.repeatTime.max > 0);
            if (delayed && !(m.initialDelay[1] > 0)) continue;   // a one-shot the script's code plays
            MapBedSound b;
            b.sound = def_of(u.script, *s, i);
            if (delayed) {
                out.sounds[b.sound].waitMin = std::isfinite(m.initialDelay[0]) ? std::max(m.initialDelay[0], 0.0f) : 0.0f;
                out.sounds[b.sound].waitMax = std::max(m.initialDelay[1], out.sounds[b.sound].waitMin);
            }
            b.when = when != SoundTime::Always ? when : nightOnly ? SoundTime::Night : dayOnly ? SoundTime::Day : when;
            b.underwater = underwater;
            if (!out.sounds[b.sound].files.empty()) out.beds.push_back(b);
        }
    }
    return out;
}

// ---- content packs -----------------------------------------------------------

namespace {

/// The pack without what read_map_content does not look at.
nd::Pack slim(nd::Pack&& p) {
    nd::Pack out;
    out.base_id = p.base_id;
    out.file_id = p.file_id;
    out.file_refs = std::move(p.file_refs);
    for (nd::Object& o : p.objects) {
        if (o.type != kMapObjectType && o.type != kPropSoundType && o.type != kWeatherSoundType) continue;
        const size_t begin = std::min<size_t>(o.begin, p.content.size()), end = std::clamp<size_t>(o.end, begin, p.content.size());
        o.begin = static_cast<uint32_t>(out.content.size());
        out.content.insert(out.content.end(), p.content.begin() + static_cast<ptrdiff_t>(begin), p.content.begin() + static_cast<ptrdiff_t>(end));
        o.end = static_cast<uint32_t>(out.content.size());
        o.refs.clear();   // they point into the bytes that are gone
        out.objects.push_back(std::move(o));
    }
    return out;
}

} // namespace

nd::PackSet read_map_sound_packs(Gw2Dat& dat, const std::vector<uint32_t>& packBaseIds, unsigned threads,
                                 const std::function<bool()>& stop) {
    std::vector<std::optional<nd::Pack>> got(packBaseIds.size());
    std::atomic<size_t> next{0};
    std::atomic<bool> gaveUp{false};
    auto work = [&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (size_t i; !gaveUp && (i = next++) < packBaseIds.size();) {
            if (stop && stop()) { gaveUp = true; return; }
            const uint32_t b = packBaseIds[i];
            if (b == 0 || b - 1 >= dat.mft_data_list.size()) continue;
            const MftData& e = dat.mft_data_list[b - 1];
            const std::vector<uint32_t> ids = get_by_file_id(dat, b);
            const uint32_t fid = ids.empty() ? 0 : *std::min_element(ids.begin(), ids.end());
            std::optional<nd::Pack> p;
            try {
                const std::vector<uint8_t> bytes = nd::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
                if (!bytes.empty()) p = nd::parse_pack(bytes, b, fid);
            } catch (const std::exception&) {}   // an unreadable pack is an empty one
            if (p) got[i] = slim(std::move(*p));
            else if (fid) {
                nd::Pack placeholder;   // keeps the slot: refs between packs count them in fileId order
                placeholder.base_id = b;
                placeholder.file_id = fid;
                got[i] = std::move(placeholder);
            }
        }
    };
    {
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < std::max(1u, threads); ++t) pool.emplace_back(work);
        for (std::thread& t : pool) t.join();
    }
    nd::PackSet set;
    if (gaveUp) return set;
    for (std::optional<nd::Pack>& p : got)
        if (p) set.packs.push_back(std::move(*p));
    set.finish();
    return set;
}

// ---- picking -----------------------------------------------------------------

float map_sound_falloff(const MapSoundDef& s, float metres) {
    if (!(metres < s.maxRange)) return 0;   // and a distance that is not a number
    const float span = s.maxRange - s.minRange;
    if (metres <= s.minRange || !(span > 0)) return s.rolloff.empty() ? 1.0f : s.rolloff.front().second;
    const float t = (metres - s.minRange) / span;
    if (s.rolloff.empty()) return 1.0f - t;
    if (t <= s.rolloff.front().first) return s.rolloff.front().second;
    std::pair<float, float> a = s.rolloff.front();
    for (size_t i = 1; i < s.rolloff.size(); ++i) {
        const auto& b = s.rolloff[i];
        if (t <= b.first) return b.first > a.first ? a.second + (b.second - a.second) * (t - a.first) / (b.first - a.first) : b.second;
        a = b;
    }
    // Past the last point: down to silence at the range.
    return a.first < 1.0f ? a.second * (1.0f - t) / (1.0f - a.first) : a.second;
}

std::vector<HeardSpot> pick_heard_spots(const MapSoundSet& set, const float ear[3], const float right[3],
                                        const std::vector<uint32_t>& playing, const HeardLimits& limits) {
    struct Near { float key; HeardSpot h; };
    std::vector<Near> inRange;
    for (size_t i = 0; i < set.spots.size(); ++i) {
        const MapSoundSpot& s = set.spots[i];
        const MapSoundDef& d = set.sounds[s.sound];
        const float v[3] = {s.pos[0] - ear[0], s.pos[1] - ear[1], s.pos[2] - ear[2]};
        const float units = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        const float metres = units * static_cast<float>(kMetresPerMapUnit);
        const float gain = map_sound_falloff(d, metres) * d.volume;
        if (!(gain > 0.001f)) continue;
        Near n;
        n.key = std::binary_search(playing.begin(), playing.end(), static_cast<uint32_t>(i)) ? metres * 0.9f : metres;
        n.h.spot = static_cast<uint32_t>(i);
        n.h.metres = metres;
        n.h.gain = gain;
        // Within a metre a sound has no side: it would jump from ear to ear when walked through.
        const float side = units > 0 ? (v[0] * right[0] + v[1] * right[1] + v[2] * right[2]) / units : 0.0f;
        n.h.pan = std::clamp(side, -1.0f, 1.0f) * std::min(metres, 1.0f);
        inRange.push_back(n);
    }
    std::sort(inRange.begin(), inRange.end(), [](const Near& a, const Near& b) { return a.key != b.key ? a.key < b.key : a.h.spot < b.h.spot; });
    std::vector<HeardSpot> out;
    std::map<uint32_t, size_t> same;
    for (const Near& n : inRange) {
        if (out.size() >= limits.voices) break;
        size_t& c = same[set.spots[n.h.spot].sound];
        if (c >= limits.perSound) continue;
        ++c;
        out.push_back(n.h);
    }
    return out;
}

std::vector<uint32_t> pick_heard_beds(const MapSoundSet& set, bool night, bool underwater, size_t most) {
    std::vector<uint32_t> out;
    for (const bool loops : {true, false})
        for (size_t i = 0; i < set.beds.size(); ++i) {
            const MapBedSound& b = set.beds[i];
            if (set.sounds[b.sound].loop != loops || b.underwater != underwater || out.size() >= most) continue;
            if (b.when == SoundTime::Always || b.when == (night ? SoundTime::Night : SoundTime::Day)) out.push_back(static_cast<uint32_t>(i));
        }
    return out;
}

std::vector<std::pair<size_t, SoundTime>> pick_bed_sounds(const std::vector<std::string>& names, const std::vector<bool>& loops,
                                                          const std::vector<std::string>& files) {
    const std::set<std::string> all(names.begin(), names.end());
    std::vector<SoundTime> when(names.size(), SoundTime::Always);
    std::vector<char> letter(names.size(), 0);
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string& n = names[i];
        const char last = n.empty() ? 0 : n.back();
        const bool abc = last == 'a' || last == 'b' || last == 'c';
        const std::string body = abc ? n.substr(0, n.size() - 1) : n;
        when[i] = body.ends_with("day") ? SoundTime::Day : body.ends_with("ngt") ? SoundTime::Night
                  : body.ends_with("dsk") ? SoundTime::Dusk : body.ends_with("dwn") ? SoundTime::Dawn : SoundTime::Always;
        if (!abc) continue;
        // Without a time of day a last a, b or c is a set letter only when the script has its sister too.
        bool set = when[i] != SoundTime::Always;
        for (char c : {'a', 'b', 'c'}) set = set || (c != last && all.count(body + c));
        if (set) letter[i] = last;
    }
    char keep = 0;
    for (char c : {'a', 'b', 'c'})
        if (!keep && std::find(letter.begin(), letter.end(), c) != letter.end()) keep = c;
    std::vector<std::pair<size_t, SoundTime>> out;
    std::set<std::pair<SoundTime, std::string>> seen;
    for (size_t i = 0; i < names.size(); ++i) {
        if (letter[i] && letter[i] != keep) continue;
        if (loops[i] && !seen.emplace(when[i], files[i]).second) continue;
        out.emplace_back(i, when[i]);
    }
    return out;
}

} // namespace castlemist::world
