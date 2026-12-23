/// @file
/// @brief map_sounds_json / write_map_sounds (see map_sound_export.h).
#include "castlemist/exportgltf/map_sound_export.h"

#include "castlemist/exportgltf/sound_export.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/frame.h"
#include "castlemist/world/map_sounds.h"

#include "internal.h"
#include "long_path.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>

namespace castlemist::exportgltf {

namespace fs = std::filesystem;
using json = nlohmann::json;
namespace cm = castlemist::model;
namespace cw = castlemist::world;

namespace {

/// A {value, type, random} param as a [min, max] factor: type 1 its random range, else its value;
/// 0 (the "unset" value) is 1. The rule the Unity importer has used for model sounds since 2026-10-25.
json factor_range(const cm::SoundParam& p) {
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

json finite_pair(float lo, float hi) { return {std::isfinite(lo) ? lo : 0.0f, std::isfinite(hi) ? hi : 0.0f}; }

/// The files a sound plays and how, as one key: two sounds of a prop with the same key are the same sound.
std::string files_key(const cm::MetaSound& m) {
    std::set<uint32_t> ids;
    for (const cm::SoundFile& f : m.files) ids.insert(f.fileId);
    std::string key = m.loopMode == 1 ? "loop" : "repeat";
    for (uint32_t id : ids) key += " " + std::to_string(id);
    return key;
}

/// "day" / "night" / "dusk" / "dawn" when the sound's name says so (the ambience scripts' naming: ...day, ...ngt,
/// ...dsk, ...dwn), else "always".
const char* when_of(const std::string& name) {
    if (name.find("ngt") != std::string::npos || name.find("night") != std::string::npos) return "night";
    auto ends = [&](const char* w) { return name.size() >= 3 && name.compare(name.size() - 3, 3, w) == 0; };
    if (ends("day")) return "day";
    if (ends("dsk")) return "dusk";
    if (ends("dwn")) return "dawn";
    return "always";
}

struct ScriptUse {
    cm::SoundScript script;
    cw::HandlerCode handlers;
    bool read = false;
    std::string error;
    std::set<size_t> played;                    ///< sound indices some emitter or weather use plays
    std::map<size_t, std::string> leftOut;      ///< sound index -> why (when no use plays it)
    size_t emitters = 0;
};

using Categories = std::map<uint64_t, cm::Extractor::AudioSettings::Category>;

json sound_json(const cm::MetaSound& m, size_t index, const std::function<std::string(uint32_t)>& pathOf,
                const Categories& categories, MapSoundsReport& rep, std::set<uint32_t>& counted) {
    json files = json::array();
    for (const cm::SoundFile& f : m.files) {
        const std::string p = pathOf(f.fileId);
        if (counted.insert(f.fileId).second) {
            if (p.empty()) ++rep.filesMissing;
            else ++rep.files;
        }
        files.push_back({{"fileId", f.fileId}, {"path", p.empty() ? json(nullptr) : json(p)},
                         {"weight", std::isfinite(f.weight) ? f.weight : 1.0f},
                         {"volume", std::isfinite(f.volume) ? f.volume : 1.0f}});
    }
    const std::string name = cm::detokenizeName64(m.name);
    const bool loop = m.loopMode == 1;
    // The range: the sound's own falloff envelope, else its category's (the audio settings), else none.
    json range = nullptr, rolloff = nullptr, rangeFrom = nullptr;
    auto take = [&](float offset, float scale, const std::vector<std::pair<float, float>>& points, const char* from) {
        if (!std::isfinite(offset) || !std::isfinite(scale) || scale <= 0) return;
        range = {{"min", std::max(offset, 0.0f)}, {"max", std::max(offset, 0.0f) + scale}};
        rangeFrom = from;
        json pts = json::array();
        for (const auto& [o, v] : points)
            if (std::isfinite(o) && std::isfinite(v)) pts.push_back({o, v});
        if (pts.size() >= 2) rolloff = pts;
    };
    if (m.hasAttenuation && m.attenuationVolume.hasEnvelope) {
        const cm::SoundEnvelope& e = m.attenuationVolume.envelope;
        take(e.inputOffset, e.inputScale, e.points, "sound");
    }
    if (range.is_null()) {
        const auto it = categories.find(m.category);
        if (it != categories.end() && it->second.hasRange)
            take(it->second.rangeOffset, it->second.rangeScale, it->second.points, "category");
    }
    return {{"index", index},
            {"name", name},
            {"category", cm::detokenizeName64(m.category)},
            {"mode", loop ? "loop" : "repeat"},
            {"files", files},
            {"pick", m.files.size() > 1 ? "random" : "single"},
            {"fileIterateMode", m.fileIterateMode},
            {"volume", factor_range(m.volume)},
            {"pitch", factor_range(m.pitch)},
            {"range", range},
            {"rangeFrom", rangeFrom},
            {"rolloff", rolloff},
            {"fadeIn", std::isfinite(m.fadeIn) ? m.fadeIn : 0.0f},
            {"fadeOut", std::isfinite(m.fadeOut) ? m.fadeOut : 0.0f},
            {"repeatTime", loop ? json(nullptr) : finite_pair(m.repeatTime.min, m.repeatTime.max)},
            {"repeatCount", loop ? json(nullptr) : finite_pair(m.repeatCount.min, m.repeatCount.max)},
            {"initialDelay", finite_pair(m.initialDelay[0], m.initialDelay[1])},
            {"when", when_of(name)}};
}

} // namespace

json map_sounds_json(const cw::WorldScene& scene, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                     const json& tpl, const std::map<uint32_t, uint32_t>& modelScripts,
                     const std::function<std::string(uint32_t)>& pathOf, MapSoundsReport& rep,
                     const std::set<uint32_t>* keptProps) {
    // The sound categories' default falloff (the global audio settings script).
    Categories categories;
    if (scene.audioSettingsScript) {
        try {
            const std::vector<uint8_t> bytes = readFile(scene.audioSettingsScript);
            if (!bytes.empty())
                for (auto& c : cm::Extractor(bytes, tpl).parseAudioSettings().categories) categories.emplace(c.name, std::move(c));
        } catch (const std::exception&) {}
    }
    std::map<uint32_t, ScriptUse> uses;
    auto load = [&](uint32_t id) -> ScriptUse& {
        auto it = uses.find(id);
        if (it != uses.end()) return it->second;
        ScriptUse u;
        try {
            const std::vector<uint8_t> bytes = readFile(id);
            if (bytes.empty()) u.error = "the script is not in the archive";
            else {
                u.script = cm::Extractor(bytes, tpl).parseSoundScript();
                u.read = u.script.present;
                if (!u.read) u.error = "it is not a sound script";
                else if (!u.script.handlers.empty()) u.handlers = cm::Extractor(bytes, tpl).parseScriptLinks().handlerCode;
            }
        } catch (const std::exception& e) {
            u.error = e.what();
        }
        return uses.emplace(id, std::move(u)).first->second;
    };
    auto apply = [&](ScriptUse& u, const cw::PropSoundPlan& plan) {
        for (size_t i : plan.play) { u.played.insert(i); u.leftOut.erase(i); }
        for (const auto& [i, why] : plan.leftOut)
            if (!u.played.count(i)) u.leftOut.emplace(i, why);
    };

    // Prop sounds: one emitter per placed prop and script.
    std::set<std::pair<uint64_t, uint32_t>> bindings;
    std::map<uint32_t, std::set<std::string>> playedAt;   // prop -> files_key of what already plays there
    json emitters = json::array();
    std::map<std::string, size_t> silentWhy;
    for (const cw::PropSoundEmitter& e : cw::prop_sound_emitters(scene)) {
        if (keptProps && !keptProps->count(e.prop)) { ++rep.outside; continue; }
        const cw::PropInstance& p = scene.props[e.prop];
        bindings.emplace(p.guid, e.script);
        ScriptUse& u = load(e.script);
        if (!u.read) { ++rep.silentEmitters; ++silentWhy["script " + std::to_string(e.script) + ": " + u.error]; continue; }
        cw::PropSoundPlan plan = cw::prop_sound_plan(u.script, p.animSequence, u.handlers);
        if (plan.play.empty()) {
            apply(u, plan);
            ++rep.silentEmitters;
            ++silentWhy["script " + std::to_string(e.script) + ": " +
                        (u.script.sounds.empty() ? std::string("it holds no sounds") : "none of its sounds plays by itself")];
            continue;
        }
        const float mp[3] = {p.world[12], p.world[13], p.world[14]};
        if (!std::isfinite(mp[0]) || !std::isfinite(mp[1]) || !std::isfinite(mp[2])) {
            ++rep.silentEmitters;
            ++silentWhy["a prop with a position that is not a number"];
            continue;
        }
        std::vector<size_t> play;
        for (size_t i : plan.play) {
            if (playedAt[e.prop].insert(files_key(u.script.sounds[i])).second) { play.push_back(i); continue; }
            ++rep.repeated;
            plan.leftOut.emplace_back(i, "another sound of the same prop plays the same files");
        }
        plan.play = std::move(play);
        apply(u, plan);
        if (plan.play.empty()) continue;   // the prop is not silent: its other script plays these files
        float up[3];
        cw::map_to_unity(mp, up);
        const uint32_t model = p.model < scene.models.size() ? scene.models[p.model].fileId : 0;
        json ej = {{"prop", e.prop},
                   {"guid", std::to_string(p.guid)},
                   {"model", model},
                   {"script", e.script},
                   {"play", plan.play},
                   {"by", plan.by},
                   {"map", {mp[0], mp[1], mp[2]}},
                   {"unity", {up[0] * cw::kMetresPerMapUnit, up[1] * cw::kMetresPerMapUnit, up[2] * cw::kMetresPerMapUnit}}};
        const auto ms = modelScripts.find(model);
        if (ms != modelScripts.end() && ms->second == e.script) ej["alsoModelScript"] = true;
        emitters.push_back(std::move(ej));
        ++u.emitters;
        ++rep.emitters;
    }
    rep.bindings = bindings.size();
    for (const auto& [id, u] : uses) rep.scripts += u.played.empty() ? 0 : 1;

    // Weather sounds: each env block's audio tokens.
    json weather = json::array();
    std::set<uint32_t> weatherScripts;
    std::map<std::string, size_t> unknownTokens;
    for (const auto& b : scene.extras.spawns.blocks) {
        std::set<uint64_t> seen;   // a block that names a word twice gets it once
        for (uint64_t t : b.audio) {
            if (!t || !seen.insert(t).second) continue;
            const std::string word = cm::detokenizeName64(t);
            const uint32_t script = cw::weather_sound_script(scene.mapDef, t);
            if (!script) { ++rep.weatherUnknown; ++unknownTokens[word]; continue; }
            ScriptUse& u = load(script);
            json wj = {{"block", b.kind}, {"index", b.index}, {"name", b.name}, {"token", word},
                       {"tokenId", std::to_string(t)}, {"script", script}, {"play", json::array()}};
            if (u.read) {
                const cw::PropSoundPlan plan = cw::prop_sound_plan(u.script, 0, u.handlers);
                apply(u, plan);
                wj["play"] = plan.play;
            }
            weatherScripts.insert(script);
            weather.push_back(std::move(wj));
            ++rep.weather;
        }
    }

    // The scripts, with only the sounds that play.
    json scripts = json::object();
    std::set<uint32_t> counted;
    for (auto& [id, u] : uses) {
        json sounds = json::array(), left = json::array();
        for (size_t i : u.played) sounds.push_back(sound_json(u.script.sounds[i], i, pathOf, categories, rep, counted));
        for (const auto& [i, why] : u.leftOut)
            left.push_back({{"index", i}, {"name", cm::detokenizeName64(u.script.sounds[i].name)}, {"why", why}});
        rep.soundsLeftOut += u.leftOut.size();
        json sj = {{"read", u.read}, {"volume", std::isfinite(u.script.volume) ? u.script.volume : 1.0f},
                   {"emitters", u.emitters}, {"weather", weatherScripts.count(id) > 0}, {"sounds", sounds}, {"leftOut", left}};
        if (!u.read) sj["error"] = u.error;
        scripts[std::to_string(id)] = std::move(sj);
    }

    // The log: plain lines, nothing left out silently.
    rep.log.push_back("map sounds: " + std::to_string(rep.emitters) + " props with a sound (" +
                      std::to_string(rep.scripts) + " scripts, " + std::to_string(rep.bindings) +
                      " prop sound objects name the exported props), " + std::to_string(rep.weather) + " weather sounds, " +
                      std::to_string(rep.files) + " sound files");
    if (rep.outside)
        rep.log.push_back("map sounds: " + std::to_string(rep.outside) + " sounds of props outside this export were left out");
    if (rep.repeated)
        rep.log.push_back("map sounds: " + std::to_string(rep.repeated) +
                          " sounds were left out because another sound of the same prop plays the same files");
    if (rep.silentEmitters) {
        rep.log.push_back("map sounds: " + std::to_string(rep.silentEmitters) + " props with a sound script stay silent:");
        for (const auto& [why, n] : silentWhy) rep.log.push_back("map sounds:   " + std::to_string(n) + " x " + why);
    }
    if (rep.soundsLeftOut) {
        std::map<std::string, size_t> byWhy;
        for (const auto& [id, u] : uses)
            for (const auto& [i, why] : u.leftOut) ++byWhy[why];
        rep.log.push_back("map sounds: " + std::to_string(rep.soundsLeftOut) + " sounds of these scripts are not played:");
        for (const auto& [why, n] : byWhy) rep.log.push_back("map sounds:   " + std::to_string(n) + " x " + why);
    }
    if (rep.filesMissing)
        rep.log.push_back("map sounds: " + std::to_string(rep.filesMissing) + " sound files did not read or decode (their path is null)");
    for (const auto& [word, n] : unknownTokens)
        rep.log.push_back("map sounds: weather word '" + word + "' (" + std::to_string(n) +
                          " uses) has no sound in the archive: left out");

    return {{"format", "castlemist-map-sounds"},
            {"version", 1},
            {"map", scene.mapFileId},
            {"units", {{"range", "metres"}, {"unity", "metres, Unity axes"}, {"map", "map units"}}},
            {"note", "Prop sounds: a sound script bound to a placed prop (content type 108). Weather sounds: the "
                     "sound an env block's audio token names (content type 266). Only sounds that keep going by "
                     "themselves are listed (mode loop: loopMode 1; mode repeat: a repeat time); leftOut names the "
                     "others. That the game plays a script at its prop, and which sounds start (emitters[].by), is "
                     "likely, not proven. range is metres as stored, the sound's own or else its category's "
                     "(rangeFrom); null = none stored."},
            {"scripts", scripts},
            {"emitters", emitters},
            {"weather", weather},
            {"counts", {{"propSoundObjects", rep.bindings}, {"emitters", rep.emitters}, {"silentEmitters", rep.silentEmitters},
                        {"scripts", rep.scripts}, {"weather", rep.weather}, {"weatherUnknown", rep.weatherUnknown},
                        {"files", rep.files}, {"filesMissing", rep.filesMissing}, {"soundsLeftOut", rep.soundsLeftOut},
                        {"outside", rep.outside}, {"repeated", rep.repeated}}}};
}

MapSoundsReport write_map_sounds(const cw::WorldScene& scene, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                                 const json& tpl, const std::string& dirUtf8, const std::map<uint32_t, uint32_t>& modelScripts,
                                 const std::set<uint32_t>* keptProps) {
    MapSoundsReport rep;
    try {
        const fs::path dir = fs::u8path(dirUtf8);
        const fs::path folder = dir / fs::u8path(kMapSoundsFolder);
        const std::u8string folderU8 = folder.u8string();
        std::map<uint32_t, std::string> written;   // fileId -> path ("" = failed), each file once
        std::vector<std::string> fileWarnings;
        auto pathOf = [&](uint32_t fileId) -> std::string {
            const auto it = written.find(fileId);
            if (it != written.end()) return it->second;
            std::string path;
            const std::string name =
                write_audio_file(fileId, readFile, std::string(folderU8.begin(), folderU8.end()), fileWarnings);
            if (!name.empty()) {
                path = std::string(kMapSoundsFolder) + "/" + name;
                std::error_code ec;
                const auto size = fs::file_size(long_path(folder / name), ec);
                if (!ec) rep.bytes += size;
            }
            written[fileId] = path;
            return path;
        };
        const json doc = map_sounds_json(scene, readFile, tpl, modelScripts, pathOf, rep, keptProps);
        for (const std::string& w : fileWarnings) rep.log.push_back("map sounds: " + w);
        if (rep.emitters == 0 && rep.weather == 0) {
            if (rep.bindings == 0 && rep.weatherUnknown == 0 && rep.silentEmitters == 0 && rep.outside == 0)
                rep.log = {"map sounds: this map has no prop sounds and no weather sounds"};
        } else {
            std::error_code ec;
            make_dirs(dir / "audio", ec);
            std::ofstream out(long_path(dir / fs::u8path(kMapSoundsFile)), std::ios::binary);
            const std::string text = doc.dump(1);
            if (out) out.write(text.data(), static_cast<std::streamsize>(text.size()));
            out.close();
            rep.written = !ec && !out.fail();
            if (!rep.written) rep.log.push_back(std::string("map sounds: cannot write ") + kMapSoundsFile);
        }
        rep.manifest = {{"file", rep.written ? json(kMapSoundsFile) : json(nullptr)},
                        {"emitters", rep.emitters},
                        {"silentEmitters", rep.silentEmitters},
                        {"scripts", rep.scripts},
                        {"weather", rep.weather},
                        {"weatherUnknown", rep.weatherUnknown},
                        {"files", rep.files},
                        {"filesMissing", rep.filesMissing},
                        {"bytes", rep.bytes},
                        {"status", "likely"}};
    } catch (const std::exception& e) {
        rep.log.push_back(std::string("map sounds: not written: ") + e.what());
    }
    return rep;
}

} // namespace castlemist::exportgltf
