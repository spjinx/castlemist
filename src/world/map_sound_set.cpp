/// @file
/// @brief build_map_sound_set, the content pack reader and the picking rules (world/map_sound_set.h).
#include "castlemist/world/map_sound_set.h"

#include "castlemist/native/gw2model.hpp"
#include "castlemist/format/content_schema.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/script_start.h"
#include "castlemist/world/sound_curves.h"

#include "nlohmann/json.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <thread>
#include <tuple>

namespace castlemist::world {

namespace cm = castlemist::model;
namespace nd = castlemist::cntc;

namespace {

std::string files_key(const cm::MetaSound& m) {
    std::set<uint32_t> ids;
    for (const cm::SoundFile& f : m.files) ids.insert(f.fileId);
    std::string key = m.loopMode == 1 ? "loop" : "repeat";
    for (uint32_t id : ids) key += " " + std::to_string(id);
    return key;
}

/// The stored curve @p p as points of (what it follows, loudness). A plain value is one point: no change.
MapSoundCurve curve_points(const cm::SoundParam& p) {
    MapSoundCurve c;
    const cm::SoundEnvelope& e = p.envelope;
    if (p.type == 2 && p.hasEnvelope) {
        for (const auto& [o, v] : e.points) {
            const float x = e.inputOffset + e.inputScale * o, y = e.outputOffset + e.outputScale * v;
            if (std::isfinite(x) && std::isfinite(y)) c.points.emplace_back(x, std::clamp(y, 0.0f, 1.0f));
        }
        std::stable_sort(c.points.begin(), c.points.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    } else if (p.type != 2) {
        const auto [lo, hi] = sound_volume_range(p);
        c.points.emplace_back(0.0f, (lo + hi) * 0.5f);
    }
    return c;
}

/// The first x at which @p c is down to a twentieth; far away when it never is.
float reach_of(const MapSoundCurve& c) {
    constexpr float quiet = 0.05f;
    for (size_t i = 0; i < c.points.size(); ++i) {
        const auto& b = c.points[i];
        if (b.second > quiet) continue;
        if (i == 0) return std::max(b.first, 0.0f);
        const auto& a = c.points[i - 1];
        return a.first + (b.first - a.first) * (a.second - quiet) / (a.second - b.second);
    }
    return 1e9f;
}

struct Script {
    cm::SoundScript script;
    HandlerCode handlers;
    std::map<size_t, uint32_t> defs;   ///< sound index -> MapSoundSet::sounds
};

/// The sound flag that divides the distance by the size of the thing that sounds.
constexpr uint32_t kSoundBySize = 0x10000;
/// ... the one that makes it come back after its repeat time,
constexpr uint32_t kSoundRepeats = 4;
/// ... the one that says its own limit counts, and the one that takes it out of what walls do.
constexpr uint32_t kSoundOwnLimit = 0x4000, kSoundPassesWalls = 0x8000;
/// The game's limits of the kinds are for the middle of its five quality steps. This is for the best one, its start value.
constexpr float kBestQuality = 1.2f;
/// A sound is not started past so many times its reach.
constexpr float kPastReach = 1.1f;

/// How large a placed prop is: its longest side of a unit cube, as the client takes it.
float placed_size(const PropInstance& p) {
    float most = 0;
    for (int i = 0; i < 3; ++i) most = std::max(most, std::hypot(p.world[i], p.world[4 + i], p.world[8 + i]));
    return std::isfinite(most) ? most : 1.0f;
}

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
                                uint32_t audioSettings, const std::function<bool()>& stop, const std::vector<SoundArea>* areas) {
    MapSoundSet out;
    std::map<uint64_t, cm::Extractor::AudioSettings::Category> categories;
    std::map<uint64_t, uint32_t> kinds;
    castlemist::extract::EchoSettings echo;
    castlemist::extract::SoundMixes mixes;
    if (audioSettings) {
        try {
            const std::vector<uint8_t> bytes = readFile(audioSettings);
            if (!bytes.empty()) {
                for (auto& c : cm::Extractor(bytes, tpl).parseAudioSettings().categories) categories.emplace(c.name, std::move(c));
                echo = castlemist::extract::read_echo_settings(bytes, tpl);
                mixes = castlemist::extract::read_sound_mixes(bytes, tpl);
            }
        } catch (const std::exception&) {}   // no category ranges then
    }
    out.rooms = echo.rooms;
    // A change takes the shorter of the way into the new mix and the way out of the old one.
    if (const auto *water = mixes.find("underwtr"), *normal = mixes.find("default"); water && normal) {
        out.waterIn = std::min(water->in, normal->out);
        out.waterOut = std::min(normal->in, water->out);
    }
    for (const auto& [name, c] : categories) {
        kinds.emplace(name, static_cast<uint32_t>(out.kinds.size()));
        MapSoundGroup k{cm::detokenizeName64(name), c.priority};
        if (c.maxAudible) k.most = static_cast<size_t>(std::lround(static_cast<float>(std::min(c.maxAudible, 1000u)) * kBestQuality));
        out.kinds.push_back(std::move(k));
    }
    auto surface = [](const castlemist::extract::EchoMaterial* m) {
        return m ? EchoSurface{true, m->low, m->middle, m->high} : EchoSurface{};
    };
    for (const auto& a : scene.extras.surfaces.attributes) out.surfaces.push_back(surface(echo.material(a.sound)));
    for (const auto& m : echo.materials)
        if (m.label == "drt") out.ground = surface(&m);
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
        // With several languages, the ones for every language or English.
        for (const bool any : {false, true}) {
            for (const cm::SoundFile& f : m.files)
                if (f.fileId && (any || !f.language || cm::detokenizeName64(f.language).rfind("en", 0) == 0))
                    d.files.push_back({f.fileId, std::isfinite(f.weight) ? f.weight : 1.0f, std::isfinite(f.volume) ? f.volume : 1.0f});
            if (!d.files.empty()) break;
        }
        d.order = m.fileIterateMode;
        d.loop = m.loopMode == 1;
        d.bySize = (m.flags & kSoundBySize) != 0;
        if (!d.loop) {
            d.waitFromStart = m.repeatTimeFrom == 0;
            d.waitMin = std::isfinite(m.repeatTime.min) ? std::max(m.repeatTime.min, 0.0f) : 0.0f;
            d.waitMax = std::isfinite(m.repeatTime.max) ? std::max(m.repeatTime.max, d.waitMin) : d.waitMin;
        }
        const auto [vlo, vhi] = sound_volume_range(m.volume);
        const float whole = std::isfinite(s.script.volume) ? std::max(s.script.volume, 0.0f) : 1.0f;
        d.volume = vhi * whole;
        d.volumeLeast = vhi > 0 ? vlo / vhi : 1.0f;
        if (m.volume.type == 1) d.volumeBias = m.volume.randomValue.bias;
        std::tie(d.pitchMin, d.pitchMax) = sound_pitch_range(m.pitch);
        if (m.pitch.type == 1) d.pitchBias = m.pitch.randomValue.bias;
        d.fadeIn = std::isfinite(m.fadeIn) ? std::clamp(m.fadeIn, 0.0f, 60.0f) : 0.0f;
        d.fadeOut = std::isfinite(m.fadeOut) ? std::clamp(m.fadeOut, 0.0f, 60.0f) : 0.0f;
        set_under_water(d, mixes, m.category);
        const auto c = categories.find(m.category);
        const cm::Extractor::AudioSettings::Category* category = c != categories.end() ? &c->second : nullptr;
        // Inputs of an envelope: 1 the distance, 2 the angle, 4 a named value of the game. The rest have no value here.
        const auto take = [&](cm::SoundCurve which) {
            const cm::SoundParam* p = sound_curve(m, which, category);
            if (!p) return false;
            const cm::SoundEnvelope& e = p->envelope;
            MapSoundCurve got = curve_points(*p);
            if (p->type != 2) d.volume *= got.points.front().second;
            else if (!p->hasEnvelope) return true;
            else if (e.inputType == 1) d.byDistance = std::move(got);
            else if (e.inputType == 2) d.byAngle = std::move(got);
            else if (e.inputType == 4 && cm::detokenizeName64(e.inputParameter) == "timeofday") d.byHour = std::move(got);
            return true;
        };
        if (!take(cm::kCurveVolumeA)) d.byDistance.points = {{kDefaultSoundMin, 1.0f}, {kDefaultSoundMax, 0.0f}};
        take(cm::kCurveVolumeB);
        // The same for the filters and the place. One that goes by something not known here stays as usual.
        const auto drive = [&](cm::SoundCurve which, MapSoundDriven& to) {
            const cm::SoundParam* p = sound_curve(m, which, category);
            if (!p || (p->type == 2 && !p->hasEnvelope)) return;
            if (p == &m.attenuationData.curve[which] && !m.attenuationData.has[which]) return;   // an old file without it
            using By = MapSoundDriven::By;
            const cm::SoundEnvelope& e = p->envelope;
            const By by = p->type != 2 ? By::Nothing : e.inputType == 1 ? By::Metres : e.inputType == 2 ? By::Angle : e.inputType == 5 ? By::Size
                          : e.inputType == 4 && cm::detokenizeName64(e.inputParameter) == "timeofday" ? By::Hour : By::Nothing;
            if (p->type == 2 && by == By::Nothing) return;
            MapSoundCurve got = curve_points(*p);
            if (got.points.empty()) return;
            if (by == By::Nothing) to.usual = got.points.front().second;
            else to.curve = std::move(got), to.by = by;
        };
        drive(cm::kCurveLowPass, d.dull);
        drive(cm::kCurveHighPass, d.thin);
        drive(cm::kCurveSpread3D, d.around);
        drive(cm::kCurvePan3D, d.placed);
        d.reach = reach_of(d.byDistance);
        if (const auto k = kinds.find(m.category); k != kinds.end()) d.kind = k->second;
        d.rank = m.channelPriority;
        if ((m.flags & kSoundOwnLimit) && m.hasChannelLimit && m.channelMax) d.most = std::min(d.most, m.channelMax);
        d.passesWalls = (m.flags & kSoundPassesWalls) != 0;
        d.joinMetres = s.script.joinMetres;
        d.echo = m.hasAttenuation ? castlemist::extract::echo_curve(m.attenuationData.curve[cm::kCurveReverb]) : castlemist::extract::EchoCurve{};
        if (const auto* c = echo.category(m.category)) {
            if (!d.echo.any()) d.echo = c->curve;
            d.echoLevel = castlemist::audio::mb_gain(c->room);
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
        at.size = placed_size(p);
        for (int k = 0; k < 3; ++k) at.pos[k] = p.world[12 + k];
        if (!std::isfinite(at.pos[0]) || !std::isfinite(at.pos[1]) || !std::isfinite(at.pos[2])) continue;
        for (size_t i : prop_sound_plan(s->script, p.animSequence, s->handlers).play) {
            if (!playedAt[e.prop].insert(files_key(s->script.sounds[i])).second) continue;
            at.sound = def_of(e.script, *s, i);
            if (!out.sounds[at.sound].files.empty()) out.spots.push_back(at);
        }
    }

    // A layout's decorations: what each keeps sounding like in each of its states. The scripts ask for the size, so a
    // small and a large one of a kind differ.
    struct PieceScript {
        castlemist::extract::SoundScriptView view;
        castlemist::extract::SoundRunSet programs;
        std::map<std::string, std::shared_ptr<const PieceSounds>> bySize;
    };
    std::map<uint32_t, PieceScript> pieceScripts;
    std::map<std::tuple<uint32_t, size_t, float, float>, uint32_t> pieceDefs;
    for (size_t k = 0; k < scene.props.size(); ++k) {
        const PropInstance& p = scene.props[k];
        if (p.sound == 0) continue;
        if (stop && stop()) return out;
        Script* s = load(p.sound);
        if (!s) continue;
        const auto [it, fresh] = pieceScripts.try_emplace(p.sound);
        PieceScript& of = it->second;
        try {
            if (fresh) {
                const std::vector<uint8_t> bytes = readFile(p.sound);
                of.view = castlemist::extract::read_sound_script(bytes, tpl);
                of.programs = read_script_programs(bytes, readFile, tpl);
            }
            if (!of.view.ok) continue;
            std::string size;
            for (const auto& setting : castlemist::extract::sound_run_piece(of.programs, p.scale))
                if (setting.name == "size") size = setting.word;
            std::shared_ptr<const PieceSounds>& sounds = of.bySize[size];
            if (!sounds) sounds = std::make_shared<const PieceSounds>(piece_sounds(of.view, of.programs, p.scale));
            MapSoundSpot at;
            at.prop = static_cast<uint32_t>(k);
            at.size = placed_size(p);
            for (int a = 0; a < 3; ++a) at.pos[a] = p.world[12 + a];
            if (!std::isfinite(at.pos[0]) || !std::isfinite(at.pos[1]) || !std::isfinite(at.pos[2])) continue;
            at.piece = true;
            out.pieces[at.prop] = {sounds, p.sound, p.animSequence};
            const auto add = [&](uint64_t clip, const std::vector<PieceSounds::Play>& plays) {
                at.clip = clip;
                for (const PieceSounds::Play& play : plays) {
                    if (play.sound >= s->script.sounds.size()) continue;
                    const auto [def, first] = pieceDefs.try_emplace({p.sound, play.sound, play.gain, play.waitMax});
                    if (first) {
                        MapSoundDef d = out.sounds[def_of(p.sound, *s, play.sound)];
                        d.volume *= play.gain;
                        if (play.waitMax > 0) {
                            d.loop = false;
                            d.waitMin = play.waitMin;
                            d.waitMax = play.waitMax;
                            d.waitFromStart = true;
                        }
                        def->second = static_cast<uint32_t>(out.sounds.size());
                        out.sounds.push_back(std::move(d));
                    }
                    at.sound = def->second;
                    if (!out.sounds[at.sound].files.empty()) out.spots.push_back(at);
                }
            };
            add(0, sounds->always);
            for (const auto& [clip, plays] : sounds->byClip) add(clip, plays);
        } catch (const std::exception&) {}   // it stays silent then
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
            for (size_t r = 0; r < out.rooms.size() && s->script.reverbOverride; ++r)
                if (out.rooms[r].name == s->script.reverbOverride) b.room = static_cast<int>(r);
            if (!out.sounds[b.sound].files.empty()) out.beds.push_back(b);
        }
    }
    if (!areas) return out;

    // The sound areas. The indoor shapes only matter to them.
    out.areas = *areas;
    out.indoors = scene.extras.areas.areas;
    out.areaRooms.assign(out.areas.size(), -1);
    std::map<uint32_t, std::vector<MapBedSound>> startedBy;
    // What the script @p id plays once it is started: its programs decide. A sound they bring back now and then gets their pace.
    auto start = [&](uint32_t id) -> const std::vector<MapBedSound>& {
        const auto [it, fresh] = startedBy.try_emplace(id);
        Script* own = fresh && id ? load(id) : nullptr;
        if (!own) return it->second;
        castlemist::extract::SoundRunSet programs;
        try {
            programs = read_script_programs(readFile(id), readFile, tpl);
        } catch (const std::exception&) {}   // it stays silent then
        auto sound_of = [&](uint32_t script, uint32_t i) -> const cm::MetaSound* {
            Script* s = load(script);
            return s && i < s->script.sounds.size() ? &s->script.sounds[i] : nullptr;
        };
        for (const StartedSound& p : started_sounds(programs, id, [&](uint32_t script, uint32_t i) {
                 const cm::MetaSound* m = sound_of(script, i);
                 return m && (m->flags & kSoundRepeats) && m->repeatTime.max > 0;
             })) {
            const cm::MetaSound* m = sound_of(p.script, p.sound);
            if (!m || m->files.empty()) continue;
            MapBedSound got;
            got.sound = def_of(p.script, *load(p.script), p.sound);
            if (p.every > 0 || p.volume != 1) {
                MapSoundDef d = out.sounds[got.sound];
                d.volume *= p.volume;
                if (p.every > 0) {
                    d.waitMin = p.every * 0.5f;
                    d.waitMax = p.every * 1.5f;
                    d.waitFromStart = true;
                }
                got.sound = static_cast<uint32_t>(out.sounds.size());
                out.sounds.push_back(std::move(d));
            }
            if (out.sounds[got.sound].files.empty()) continue;
            got.when = p.day && p.night ? SoundTime::Always : p.day ? SoundTime::Day : SoundTime::Night;
            it->second.push_back(got);
        }
        return it->second;
    };
    for (uint32_t i = 0; i < out.areas.size(); ++i) {
        const SoundArea& a = (*areas)[i];
        if (a.offAtStart && !a.switched) continue;
        if (stop && stop()) return out;
        if (!a.region) {
            for (const MapBedSound& b : start(a.script)) out.sources.push_back({b.sound, i, b.when});
            continue;
        }
        auto add = [&](uint32_t script, MapAreaBed::Part part, float volume) {
            for (const MapBedSound& b : start(script)) out.areaBeds.push_back({b, i, part, volume});
            const Script* s = script ? load(script) : nullptr;
            for (size_t r = 0; s && s->script.reverbOverride && out.areaRooms[i] < 0 && r < out.rooms.size(); ++r)
                if (out.rooms[r].name == s->script.reverbOverride) out.areaRooms[i] = static_cast<int>(r);
        };
        add(a.script, MapAreaBed::Part::Outside, a.volume);
        add(a.inside, MapAreaBed::Part::Inside, a.volume);
        for (const SoundAreaExtra& x : a.extras) add(x.script, MapAreaBed::Part::Outside, x.volume);
    }
    return out;
}

MapSoundSet shown_sounds(const MapSoundSet& all, const MapShown& shown) {
    MapSoundSet out = all;
    for (MapSoundSpot& s : out.spots) s.away = !shown.shows(s.prop);
    for (SoundArea& a : out.areas)
        if (const auto it = shown.areas.find(a.dataId); it != shown.areas.end()) a.offAtStart = !it->second;
    return out;
}

void set_under_water(MapSoundDef& d, const castlemist::extract::SoundMixes& mixes, uint64_t category) {
    if (!mixes.find("underwtr")) return;
    const auto usual = mixes.of("default", category), below = mixes.of("underwtr", category);
    d.waterGain = usual.volume > 0 ? std::clamp(below.volume / usual.volume, 0.0f, 4.0f) : 1.0f;
    d.waterDull = std::clamp(below.low, 0.0f, 0.99f);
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
                                 const std::function<bool()>& stop, SoundAreaTable* areas) {
    std::vector<std::optional<nd::Pack>> got(packBaseIds.size());
    std::vector<std::vector<FoundSoundArea>> found(packBaseIds.size());
    std::vector<size_t> lost(packBaseIds.size(), 0);
    std::vector<std::vector<castlemist::cschema::ContentNamespace>> folders(packBaseIds.size());   // only the root pack has them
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
                if (p && areas) {
                    found[i] = find_sound_areas(*p, &lost[i]);
                    if (!p->file_refs.empty())
                        if (auto meta = castlemist::cschema::parse_content_metadata(bytes); meta && meta->namespaces) folders[i] = std::move(*meta->namespaces);
                }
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
    if (areas) {
        std::vector<FoundSoundArea> all;
        size_t unread = 0;
        for (size_t i = 0; i < found.size(); ++i) {
            std::move(found[i].begin(), found[i].end(), std::back_inserter(all));
            unread += lost[i];
        }
        const auto root = std::find_if(folders.begin(), folders.end(), [](const auto& f) { return !f.empty(); });
        *areas = root == folders.end() ? SoundAreaTable{} : join_sound_areas(std::move(all), set.shared_file_refs(), *root);
        areas->lost += unread;
    }
    return set;
}

// ---- picking -----------------------------------------------------------------

float MapSoundCurve::at(float x) const {
    if (points.empty()) return 1;
    if (std::isnan(x)) return 0;
    if (!(x > points.front().first)) return points.front().second;
    for (size_t i = 1; i < points.size(); ++i) {
        const auto& a = points[i - 1];
        const auto& b = points[i];
        if (x <= b.first) return b.first > a.first ? a.second + (b.second - a.second) * (x - a.first) / (b.first - a.first) : b.second;
    }
    return points.back().second;
}

float MapSoundDriven::at(const MapSoundMoment& m) const {
    if (curve.points.empty()) return usual;
    switch (by) {
    case By::Metres: return curve.at(m.metres);
    case By::Angle: return curve.at(m.angle);
    case By::Hour: return curve.at(m.hour);
    case By::Size: return curve.at(m.size);
    default: return usual;
    }
}

float map_sound_echo(const MapSoundDef& s, float metres) { return std::clamp(s.echo.at(metres) * s.echoLevel, 0.0f, 1.0f); }

int heard_room(const MapSoundSet& set, const std::vector<HeardBed>& beds) {
    for (const HeardBed& b : beds)
        if (set.beds[b.bed].room >= 0) return set.beds[b.bed].room;
    return -1;
}

namespace {

float metres_between(const float a[3], const float b[3]) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) * static_cast<float>(kMetresPerMapUnit);
}

/// The camera, and what is heard from it.
struct Listener {
    const float *ear, *right, *ahead;
    float hour;
    std::vector<HeardSpot> inRange;

    void hear(uint32_t index, const MapSoundDef& d, const float pos[3], float size, float volume, bool joined = false) {
        const float v[3] = {pos[0] - ear[0], pos[1] - ear[1], pos[2] - ear[2]};
        const float units = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        const float metres = units * static_cast<float>(kMetresPerMapUnit);
        MapSoundMoment now;
        now.metres = d.bySize ? metres / std::max(size, 0.001f) : metres;
        if (!(now.metres <= d.reach * kPastReach)) return;
        float gain = d.byDistance.at(now.metres) * d.volume * volume;
        if (!(gain > 0.001f)) return;
        const float front = units > 0 ? std::clamp((v[0] * ahead[0] + v[1] * ahead[1] + v[2] * ahead[2]) / units, -1.0f, 1.0f) : 0.0f;
        now.angle = 90.0f * (1.0f - front);
        now.hour = hour;
        now.size = size;
        gain = std::min(gain * d.byAngle.at(now.angle) * d.byHour.at(hour), 1.0f);
        if (!(gain > 0.001f)) return;
        HeardSpot h;
        h.spot = index;
        h.joined = joined;
        h.metres = now.metres;
        h.away = metres;
        h.gain = gain;
        std::copy_n(pos, 3, h.pos);
        // Within a metre a sound has no side: it would jump from ear to ear when walked through.
        const float side = units > 0 ? (v[0] * right[0] + v[1] * right[1] + v[2] * right[2]) / units : 0.0f;
        h.pan = std::clamp(side, -1.0f, 1.0f) * std::min(metres, 1.0f);
        h.around = 1.0f - (1.0f - std::clamp(d.around.at(now), 0.0f, 1.0f)) * std::clamp(d.placed.at(now), 0.0f, 1.0f);
        h.dull = std::clamp(d.dull.at(now), 0.0f, 0.99f);
        h.thin = std::clamp(d.thin.at(now), 0.0f, 0.99f);
        inRange.push_back(h);
    }

    std::vector<HeardSpot> nearest_first() {
        std::sort(inRange.begin(), inRange.end(), [](const HeardSpot& a, const HeardSpot& b) { return a.away != b.away ? a.away < b.away : a.spot < b.spot; });
        return std::move(inRange);
    }
};

bool heard_at(SoundTime when, float hour) {
    return when == SoundTime::Always || when == (hour >= 21.0f || hour < 5.0f ? SoundTime::Night : SoundTime::Day);
}

} // namespace

void joined_place(const float ear[3], const float nearest[3], const float second[3], float out[3]) {
    float along = 0, whole = 0;
    for (int k = 0; k < 3; ++k) {
        const float way = second[k] - nearest[k];
        along += (ear[k] - nearest[k]) * way;
        whole += way * way;
    }
    const float t = whole > 0 ? std::clamp(along / whole, 0.0f, 1.0f) : 0.0f;
    for (int k = 0; k < 3; ++k) out[k] = nearest[k] + (second[k] - nearest[k]) * t;
}

std::vector<HeardSpot> hear_spots(const MapSoundSet& set, const float ear[3], const float right[3], const float ahead[3], float hour,
                                  const std::map<uint32_t, uint64_t>& states) {
    Listener l{ear, right, ahead, hour, {}};
    std::map<uint32_t, uint64_t> now;   // by decoration: the entry of its sounds that goes with what it plays
    for (const auto& [prop, piece] : set.pieces) {
        const auto state = states.find(prop);
        now[prop] = piece.sounds->key(state == states.end() ? piece.clip : state->second);
    }
    struct Row { uint32_t spot[2]; float metres[2]; };   // the two nearest places of a joined sound
    std::map<uint32_t, Row> rows;
    for (size_t i = 0; i < set.spots.size(); ++i) {
        const MapSoundSpot& s = set.spots[i];
        if (s.away) continue;
        if (s.piece)
            if (const auto it = now.find(s.prop); it == now.end() || it->second != s.clip) continue;
        const MapSoundDef& d = set.sounds[s.sound];
        const auto spot = static_cast<uint32_t>(i);
        if (d.joinMetres <= 0) {
            l.hear(spot, d, s.pos, s.size, 1);
            continue;
        }
        const float metres = metres_between(s.pos, ear);
        if (!(metres < d.joinMetres)) continue;
        const auto [it, first] = rows.try_emplace(s.sound, Row{{spot, spot}, {metres, 1e9f}});
        if (first) continue;
        Row& r = it->second;
        if (metres < r.metres[0]) r = {{spot, r.spot[0]}, {metres, r.metres[0]}};
        else if (metres < r.metres[1]) r.spot[1] = spot, r.metres[1] = metres;
    }
    for (const auto& [sound, r] : rows) {
        float at[3];
        joined_place(ear, set.spots[r.spot[0]].pos, set.spots[r.spot[1]].pos, at);
        l.hear(r.spot[0], set.sounds[sound], at, set.spots[r.spot[0]].size, 1, true);
    }
    return l.nearest_first();
}

std::vector<HeardSpot> hear_sources(const MapSoundSet& set, const float ear[3], const float right[3], const float ahead[3], float hour,
                                    bool underwater) {
    Listener l{ear, right, ahead, hour, {}};
    float pos[3] = {0, 0, 0};
    uint32_t at = UINT32_MAX;   // the area pos belongs to: an area's sounds follow each other
    for (size_t i = 0; i < set.sources.size(); ++i) {
        const MapAreaSource& s = set.sources[i];
        const SoundArea& a = set.areas[s.area];
        if (a.offAtStart || (underwater && !a.underwater) || !heard_at(s.when, hour)) continue;
        if (s.area != at) nearest_of_source(a.shape, ear, pos), at = s.area;
        l.hear(static_cast<uint32_t>(i), set.sounds[s.sound], pos, 1, a.volume);
    }
    return l.nearest_first();
}

std::vector<HeardBed> pick_heard_beds(const MapSoundSet& set, float hour, bool underwater, size_t most) {
    std::vector<HeardBed> out;
    for (const bool loops : {true, false})
        for (size_t i = 0; i < set.beds.size(); ++i) {
            const MapBedSound& b = set.beds[i];
            const MapSoundDef& d = set.sounds[b.sound];
            if (d.loop != loops || b.underwater != underwater || out.size() >= most) continue;
            if (d.byHour.points.empty() && !heard_at(b.when, hour)) continue;
            const float gain = std::min(d.volume * d.byHour.at(hour), 1.0f);
            if (gain > 0.001f) out.push_back({static_cast<uint32_t>(i), gain});
        }
    return out;
}

void AreaListener::step(const MapSoundSet& set, const float ear[3], bool underwater, float seconds) {
    if (set.areas.empty()) return;
    const SoundAreaMix mix = mix_sound_areas(set.areas, ear, ear_indoors(set.indoors, ear), underwater);
    in_ = mix.in;
    for (const SoundAreaMix::Level& l : mix.levels) now_.try_emplace(l.area);
    // A long pause is one step: the spring lands on its goal and does not pass it.
    auto go = [&](SoundGlide& g, float to) {
        if (started_) g.step(seconds, to);
        else g = {to, 0};
    };
    for (auto it = now_.begin(); it != now_.end();) {
        const auto l = std::find_if(mix.levels.begin(), mix.levels.end(), [&](const auto& x) { return x.area == it->first; });
        const bool heard = l != mix.levels.end();
        go(it->second.outside, heard ? l->outside : 0.0f);
        go(it->second.inside, heard ? l->inside : 0.0f);
        if (!heard && it->second.outside.at < 0.001f && it->second.inside.at < 0.001f) it = now_.erase(it);
        else ++it;
    }
    go(map_, mix.map);
    started_ = true;
}

int AreaListener::room(const MapSoundSet& set) const {
    int room = -1;
    float most = 0;
    for (const auto& [area, now] : now_) {
        const float level = std::max(now.outside.at, now.inside.at);
        if (area < set.areaRooms.size() && set.areaRooms[area] >= 0 && level > most) most = level, room = set.areaRooms[area];
    }
    return room;
}

std::vector<HeardBed> AreaListener::beds(const MapSoundSet& set, float hour, size_t most) const {
    std::vector<HeardBed> out;
    for (size_t i = 0; i < set.areaBeds.size(); ++i) {
        const MapAreaBed& b = set.areaBeds[i];
        const auto it = now_.find(b.area);
        if (it == now_.end() || !heard_at(b.bed.when, hour)) continue;
        const MapSoundDef& d = set.sounds[b.bed.sound];
        const float level = b.part == MapAreaBed::Part::Inside ? it->second.inside.at : it->second.outside.at;
        const float gain = std::min(d.volume * d.byHour.at(hour) * b.volume * level, 1.0f);
        if (gain > 0.001f) out.push_back({static_cast<uint32_t>(i), gain});
    }
    auto loops = [&](const HeardBed& h) { return set.sounds[set.areaBeds[h.bed].bed.sound].loop; };
    std::stable_sort(out.begin(), out.end(), [&](const HeardBed& a, const HeardBed& b) { return loops(a) != loops(b) ? loops(a) : a.gain > b.gain; });
    if (out.size() > most) out.resize(most);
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
