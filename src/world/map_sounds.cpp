/// @file
/// @brief map_ambience (see world/map_sounds.h).

#include "castlemist/world/map_sounds.h"

#include <algorithm>
#include <map>
#include <set>

namespace castlemist::world {

const char* map_sound_key(MapSoundKind k) {
    switch (k) {
    case MapSoundKind::AmbientDaySurface: return "daySurface";
    case MapSoundKind::AmbientDayUnderwater: return "dayUnderwater";
    case MapSoundKind::AmbientNightSurface: return "nightSurface";
    case MapSoundKind::AmbientNightUnderwater: return "nightUnderwater";
    }
    return "";
}

const MapSoundUse* MapAmbience::find(MapSoundKind kind) const {
    for (const MapSoundUse& u : uses)
        if (u.kind == kind) return &u;
    return nullptr;
}

MapAmbience map_ambience(const WorldScene& scene) { return map_ambience(scene, scene.mapDef); }

MapAmbience map_ambience(const WorldScene& scene, const MapDef& def) {
    static constexpr MapSoundKind kKinds[4] = {MapSoundKind::AmbientDaySurface, MapSoundKind::AmbientDayUnderwater,
                                               MapSoundKind::AmbientNightSurface, MapSoundKind::AmbientNightUnderwater};
    MapAmbience out;
    const auto& A = scene.extras.audio;
    const uint32_t audi[4] = {A.ambientDaySurface, A.ambientDayUnderwater, A.ambientNightSurface, A.ambientNightUnderwater};
    out.fromAudi = audi[0] || audi[1] || audi[2] || audi[3];

    // Per bed, the first map object (lowest data id) that names a real script. The placeholder script
    // (kPlaceholderAmbience: its only sound is `stopall`) is no bed. The other objects only say when they differ.
    uint32_t surface = 0, underwater = 0, surfaceObject = 0, underwaterObject = 0;
    std::set<uint32_t> surfaces, underwaters;
    for (const MapDefObject& o : def.objects) {
        const uint32_t s = o.ambientSurface == kPlaceholderAmbience ? 0 : o.ambientSurface;
        const uint32_t u = o.ambientUnderwater == kPlaceholderAmbience ? 0 : o.ambientUnderwater;
        if (s) surfaces.insert(s);
        if (u) underwaters.insert(u);
        if (s && !surface) { surface = s; surfaceObject = o.dataId; }
        if (u && !underwater) { underwater = u; underwaterObject = o.dataId; }
    }
    out.objectDataId = surfaceObject ? surfaceObject : underwaterObject;
    out.objectsDisagree = surfaces.size() > 1 || underwaters.size() > 1;

    for (int k = 0; k < 4; ++k) {
        MapSoundUse u;
        u.kind = kKinds[k];
        if (audi[k]) {
            u.script = audi[k];
            u.source = "audi";
        } else if (!out.fromAudi) {
            const bool isSurface = k == 0 || k == 2;
            u.script = isSurface ? surface : underwater;
            u.source = "contentObject";
            u.contentObject = isSurface ? surfaceObject : underwaterObject;
            u.field = isSurface ? 56u : 64u;
        }
        if (u.script) out.uses.push_back(std::move(u));
    }
    return out;
}

void read_map_content(const castlemist::cntc::PackSet& set, const WorldScene& scene, MapDef& out) {
    namespace nd = castlemist::cntc;
    const uint32_t mapFile = scene.mapFileId;
    std::set<uint64_t> guids;
    for (const PropInstance& p : scene.props)
        if (p.guid) guids.insert(p.guid);
    const std::vector<uint32_t>& refs = set.shared_file_refs();
    auto fileAt = [&](const nd::Object& o, uint32_t field) -> uint32_t {
        for (const auto& [f, idx] : o.files)
            if (f == field) return idx < refs.size() ? refs[idx] : 0;
        return 0;
    };
    std::set<std::pair<uint64_t, uint32_t>> bound;
    for (const nd::Pack& p : set.packs)
        for (const nd::Object& o : p.objects) {
            if (o.type == kMapObjectType) {
                MapDefObject m;
                bool hit = false;
                for (const auto& [field, idx] : o.files) {
                    const uint32_t f = idx < refs.size() ? refs[idx] : 0;
                    m.files.emplace_back(field, f);
                    if (f == mapFile && !hit) { hit = true; m.mapField = field; }
                    if (field == 56) m.ambientSurface = f;
                    if (field == 64) m.ambientUnderwater = f;
                }
                if (!hit) continue;
                m.dataId = o.data_id;
                for (const auto& [field, str] : o.strings) m.strings.push_back(str);
                // The name's slot often lies outside the object's own bytes.
                if (!o.code_name.empty() && !o.name_from_owner &&
                    std::find(m.strings.begin(), m.strings.end(), o.code_name) == m.strings.end())
                    m.strings.push_back(o.code_name);
                out.objects.push_back(std::move(m));
            } else if (o.type == kPropSoundType) {
                ++out.propSoundObjects;
                const uint64_t guid = p.u64(o, 48);
                const uint32_t script = fileAt(o, 40);
                if (guid && script && guids.count(guid)) bound.emplace(guid, script);
            } else if (o.type == kWeatherSoundType) {
                const uint64_t token = p.u64(o, 48);
                const uint32_t script = fileAt(o, 40);
                if (token && script) out.weatherSounds.push_back({token, script});
            }
        }
    for (const auto& [guid, script] : bound) out.propSounds.push_back({guid, script});
    std::sort(out.objects.begin(), out.objects.end(), [](const auto& x, const auto& y) { return x.dataId < y.dataId; });
    std::sort(out.weatherSounds.begin(), out.weatherSounds.end(),
              [](const auto& x, const auto& y) { return x.token < y.token; });
    out.source = "contentPacks";
    out.soundsRead = true;
}

std::vector<PropSoundEmitter> prop_sound_emitters(const WorldScene& scene) { return prop_sound_emitters(scene, scene.mapDef); }

std::vector<PropSoundEmitter> prop_sound_emitters(const WorldScene& scene, const MapDef& def) {
    std::vector<PropSoundEmitter> out;
    if (def.propSounds.empty()) return out;
    std::multimap<uint64_t, uint32_t> byGuid;
    for (const MapPropSound& b : def.propSounds) byGuid.emplace(b.guid, b.script);
    for (size_t i = 0; i < scene.props.size(); ++i) {
        const uint64_t g = scene.props[i].guid;
        if (!g) continue;
        const auto [lo, hi] = byGuid.equal_range(g);
        for (auto it = lo; it != hi; ++it) out.push_back({static_cast<uint32_t>(i), it->second});
    }
    return out;
}

uint64_t handler_started_sound(const std::vector<uint8_t>& c) {
    // 04 02 <token> 12 01 00 00 00: play the sound. 04 02 <token> 12 0d ... 0f 24 00 before it, with the same
    // token: skip that when the sound already plays.
    static constexpr uint8_t kGuard[13] = {0x12, 0x0d, 0x00, 0x03, 0x01, 0, 0, 0, 0, 0x0b, 0x0f, 0x24, 0x00};
    static constexpr uint8_t kPlay[5] = {0x12, 0x01, 0, 0, 0};
    constexpr size_t kPush = 10, kGuarded = kPush + sizeof kGuard;
    size_t at = 0;
    if (c.size() == kGuarded + kPush + sizeof kPlay) {
        if (!std::equal(c.begin(), c.begin() + kPush, c.begin() + kGuarded)) return 0;
        if (!std::equal(std::begin(kGuard), std::end(kGuard), c.begin() + kPush)) return 0;
        at = kGuarded;
    } else if (c.size() != kPush + sizeof kPlay) {
        return 0;
    }
    if (c[at] != 0x04 || c[at + 1] != 0x02) return 0;
    if (!std::equal(std::begin(kPlay), std::end(kPlay), c.begin() + at + kPush)) return 0;
    uint64_t token = 0;
    for (int b = 0; b < 8; ++b) token |= uint64_t(c[at + 2 + b]) << (8 * b);
    return token;
}

PropSoundPlan prop_sound_plan(const castlemist::model::SoundScript& script, uint64_t clipToken,
                              const HandlerCode& handlers) {
    namespace cm = castlemist::model;
    PropSoundPlan out;
    const uint64_t kZeroPose = cm::tokenizeBoneName("zeropose"), kOn = cm::tokenizeBoneName("on");
    // The top 4 bits of a name are its number (world/anim.cpp: `on` 4 leads in, `on` 8 loops), so a key is
    // looked up without them. A clip name that has a number itself takes its own key when there is one.
    constexpr uint64_t kBase = 0x0FFFFFFFFFFFFFFFull;
    bool exact = false;
    auto matches = [&](uint64_t trigger, uint64_t name) {
        return exact ? trigger == name : (trigger & kBase) == (name & kBase);
    };
    auto has = [&](uint64_t name) {
        if (!(name & kBase)) return false;
        for (const cm::SoundTrigger& t : script.triggers)
            if (matches(t.name, name)) return true;
        return false;
    };
    if (clipToken >> 60) {
        exact = true;
        exact = has(clipToken);
    }
    // A cue names a sound, or else a handler of the script; a handler that only plays one sound counts as it.
    auto cueSound = [&](uint64_t cue) {
        for (const cm::MetaSound& m : script.sounds)
            if (m.name == cue) return cue;
        for (const auto& [name, code] : handlers)
            if (name == cue)
                if (const uint64_t sound = handler_started_sound(code)) return sound;
        return cue;
    };
    uint64_t key = 0;
    if (script.triggers.empty()) out.by = "auto";
    else if (has(clipToken)) { key = clipToken; out.by = "clip"; }
    else if (has(kZeroPose)) { key = kZeroPose; out.by = "clip"; }
    else if (has(kOn)) { key = kOn; out.by = "on"; }
    else out.by = "auto";
    std::set<uint64_t> cued, cuedByAny;
    for (const cm::SoundTrigger& t : script.triggers)
        for (const cm::SoundMarker& m : t.markers) {
            const uint64_t sound = cueSound(m.cue);
            cuedByAny.insert(sound);
            if (key && matches(t.name, key)) cued.insert(sound);
        }
    for (size_t i = 0; i < script.sounds.size(); ++i) {
        const cm::MetaSound& m = script.sounds[i];
        const bool loop = m.loopMode == 1;
        const bool repeats = !loop && m.repeatTime.max > 0;
        if (m.files.empty()) { out.leftOut.emplace_back(i, "it has no sound file"); continue; }
        if (!loop && !repeats) {
            out.leftOut.emplace_back(i, cuedByAny.count(m.name) ? "a one-shot that one of the prop's other clips plays"
                                                                 : "a one-shot that the script's own code plays");
            continue;
        }
        const bool starts = key ? cued.count(m.name) > 0 : cuedByAny.count(m.name) == 0;
        if (starts) out.play.push_back(i);
        else out.leftOut.emplace_back(i, key ? "a clip the prop does not play starts it" : "one of the prop's other clips starts it");
    }
    return out;
}

uint32_t weather_sound_script(const MapDef& def, uint64_t token) {
    for (const MapWeatherSound& w : def.weatherSounds)
        if (w.token == token) return w.script;
    return 0;
}

} // namespace castlemist::world
