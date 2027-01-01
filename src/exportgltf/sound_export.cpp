/// @file
/// @brief sound_sidecar_json / write_model_sounds: a model's AMSP sound script as
///        `<stem>_sounds.json` and its sound files (see sound_export.h).
#include "castlemist/exportgltf/sound_export.h"

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/sound_code.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/world/anim.h"

#include "internal.h"
#include "long_path.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>

namespace castlemist::exportgltf {

namespace fs = std::filesystem;
using json = nlohmann::json;
namespace cm = castlemist::model;

namespace {

std::string tok(uint64_t t) { return std::to_string(t); }

bool write_bytes(const fs::path& p, const std::vector<uint8_t>& b) {
    std::ofstream out(long_path(p), std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    out.close();   // the final buffered flush can fail (disk full): check after it
    return !out.fail();
}

json envelope_json(const cm::SoundEnvelope& e) {
    json pts = json::array();
    for (const auto& [o, v] : e.points) pts.push_back({o, v});
    return {{"inputType", e.inputType}, {"inputScale", e.inputScale}, {"inputOffset", e.inputOffset},
            {"outputScale", e.outputScale}, {"outputOffset", e.outputOffset}, {"points", pts}};
}

json param_json(const cm::SoundParam& p) {
    return {{"value", p.value}, {"type", p.type},
            {"random", p.type == 1 ? json{p.randomMin, p.randomMax} : json(nullptr)},
            {"envelope", p.hasEnvelope ? envelope_json(p.envelope) : json(nullptr)}};
}

// {min, max, bias}: the bias is the byte the template names `min` a second time.
json range_json(const cm::SoundRange& r) { return {r.min, r.max, r.bias}; }

// A parameter whole (2026-12-22): param_json plus what it leaves out. The keys `volume`,
// `pitch` and `rolloff` keep param_json / envelope_json, so files written before read the same.
json param_full_json(const cm::SoundParam& p) {
    json j = param_json(p);
    if (p.hasRandom) {
        j["randomBias"] = p.randomValue.bias;
        j["randomTime"] = range_json(p.randomTime);
    }
    if (p.hasEnvelope) {
        j["envelope"]["inputParameter"] = p.envelope.inputParameter ? json(cm::labelName64(p.envelope.inputParameter)) : json(nullptr);
        if (p.envelope.legacy) j["envelope"]["legacy"] = true;
    }
    return j;
}

// What a sound carries beyond the keys of 2026-10-25, under `more` (see sound_export.h).
json more_json(const cm::MetaSound& m) {
    json j = {{"channel", {{"priority", m.channelPriority}, {"max", m.channelMax}, {"mode", m.channelMode},
                           {"fadeIn", m.channelFadeIn}, {"fadeOut", m.channelFadeOut}}},
              {"startOffset", range_json(m.startTimeOffset)},
              {"repeat", {{"count", range_json(m.repeatCount)}, {"time", range_json(m.repeatTime)}, {"from", m.repeatTimeFrom}}},
              {"bias", {{"playLength", m.playLengthBias}, {"replayDelay", m.replayDelayBias}, {"initialDelay", m.initialDelayBias}}},
              {"position", {{"mode", m.positionMode}, {"offset", {m.positionOffset[0], m.positionOffset[1], m.positionOffset[2]}},
                            {"angle", range_json(m.positionOffsetAngle)}, {"range", range_json(m.positionRange)}}},
              {"volume", param_full_json(m.volume)}, {"pitch", param_full_json(m.pitch)}, {"pan", param_full_json(m.pan)}};
    if (m.hasAttenuation) {
        json c = json::object();
        if (m.attenuationData.hasDoppler) c["doppler"] = m.attenuationData.doppler;
        for (int k = 0; k < cm::kSoundCurveCount; ++k)
            if (m.attenuationData.has[k]) c[cm::soundCurveField(k)] = param_full_json(m.attenuationData.curve[k]);
        j["curves"] = std::move(c);
    } else {
        j["curves"] = nullptr;
    }
    return j;
}

} // namespace

namespace {

/// write_audio_file with the warning's folder prefix ("cannot write sounds/<file>", as before WP13).
std::string write_audio_file(uint32_t fileId, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                             const std::string& folderUtf8, std::vector<std::string>& warnings, const std::string& rel) {
    const std::vector<uint8_t> a = readFile(fileId);
    const std::vector<castlemist::audio::Clip> clips = a.empty() ? std::vector<castlemist::audio::Clip>()
                                                                 : castlemist::audio::extract(a.data(), a.size());
    const castlemist::audio::Clip* c = nullptr;
    for (const auto& k : clips)
        if (!k.data.empty() && k.codec != castlemist::audio::CODEC_UNKNOWN) { c = &k; break; }
    if (!c) {
        warnings.push_back("sound file " + std::to_string(fileId) + " has no MP3 / Ogg / WAV audio");
        return {};
    }
    const char* ext = castlemist::audio::fileExtension(c->codec);
    const fs::path folder = fs::u8path(folderUtf8);
    const std::string name = std::to_string(fileId) + ext;
    std::error_code ec;
    make_dirs(folder, ec);
    if (ec || !write_bytes(folder / name, c->data)) {
        warnings.push_back("cannot write " + rel + name);
        return {};
    }
    return name;
}

} // namespace

std::string write_audio_file(uint32_t fileId, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                             const std::string& folderUtf8, std::vector<std::string>& warnings) {
    return write_audio_file(fileId, readFile, folderUtf8, warnings, std::string());
}

int sound_bone_joint(const ModelPreview& model, uint64_t boneToken) {
    if (!boneToken) return -1;
    // The engine keys a bone on its leaf name's token ("bone:Spine03" and "spine03" pack
    // alike, case and prefix gone): the same compare. A `bone:` joint wins over an
    // `actionpoint:` one of the same leaf, else the first in skeleton order.
    int found = -1;
    for (size_t i = 0; i < model.joints.size(); ++i) {
        const std::string& n = model.joints[i].name;
        if (n.empty() || cm::tokenizeBoneName(n) != boneToken) continue;
        if (n.rfind("bone:", 0) == 0 || n.find(":bone:") != std::string::npos) return static_cast<int>(i);
        if (found < 0) found = static_cast<int>(i);
    }
    return found;
}

json sound_sidecar_json(const ModelPreview& model, const cm::SoundScript& script, uint32_t scriptId,
                        const std::map<uint32_t, std::string>& audioPaths, std::vector<std::string>* warnings) {
    json sounds = json::array();
    for (const cm::MetaSound& m : script.sounds) {
        json files = json::array();
        for (const cm::SoundFile& f : m.files) {
            const auto it = audioPaths.find(f.fileId);
            files.push_back({{"fileId", f.fileId}, {"path", it != audioPaths.end() ? json(it->second) : json(nullptr)},
                             {"weight", f.weight}, {"volume", f.volume}, {"language", tok(f.language)}});
        }
        sounds.push_back({{"id", tok(m.name)}, {"name", cm::detokenizeName64(m.name)},
                          {"category", cm::detokenizeName64(m.category)}, {"files", files},
                          {"volume", param_json(m.volume)}, {"pitch", param_json(m.pitch)},
                          {"rolloff", m.hasAttenuation && m.attenuationVolume.hasEnvelope
                                          ? envelope_json(m.attenuationVolume.envelope) : json(nullptr)},
                          {"fadeIn", m.fadeIn}, {"fadeOut", m.fadeOut},
                          {"playLength", {m.playLength[0], m.playLength[1]}},
                          {"replayDelay", {m.replayDelay[0], m.replayDelay[1]}},
                          {"initialDelay", {m.initialDelay[0], m.initialDelay[1]}},
                          {"loopMode", m.loopMode}, {"loopCount", m.loopCount}, {"playbackMode", m.playbackMode},
                          {"fileIterateMode", m.fileIterateMode}, {"flags", m.flags}});
        json& so = sounds.back();
        so["more"] = more_json(m);
        // A sound on a bone (2026-12-22). A sound without one gets neither key, and sits
        // where it sat before: at the model's origin.
        if (m.offsetBone) {
            const std::string word = cm::labelName64(m.offsetBone);
            const int joint = sound_bone_joint(model, m.offsetBone);
            so["boneWord"] = word;
            so["bone"] = joint >= 0 ? json(model.joints[static_cast<size_t>(joint)].name) : json(nullptr);
            if (joint < 0 && warnings)
                warnings->push_back("sound " + cm::detokenizeName64(m.name) + ": bone \"" + word +
                                    "\" is not in this skeleton; the sound stays at the model's origin");
        }
    }
    json triggers = json::array();
    for (const cm::SoundTrigger& t : script.triggers) {
        const int c = castlemist::world::resolve_prop_clip(model.animClipTokens, t.name);
        json markers = json::array();
        for (const cm::SoundMarker& mk : t.markers) markers.push_back({{"sound", tok(mk.cue)}, {"time", mk.time}, {"type", mk.type}});
        triggers.push_back({{"id", tok(t.name)}, {"name", cm::detokenizeName64(t.name)},
                            {"clip", c >= 0 && static_cast<size_t>(c) < model.animClips.size()
                                         ? json(model.animClips[static_cast<size_t>(c)].name) : json(nullptr)},
                            {"markers", markers}});
    }
    json handlers = json::array();
    for (uint64_t h : script.handlers) handlers.push_back(cm::detokenizeName64(h));
    return {{"script", scriptId}, {"volume", script.volume}, {"sounds", sounds}, {"triggers", triggers}, {"handlers", handlers}};
}

void add_sound_plays(json& j, const castlemist::extract::SoundScriptView& script, const castlemist::extract::SoundRunSet& programs) {
    namespace ex = castlemist::extract;
    ex::SoundRunOptions o;
    o.maxSeconds = 10.0f;
    // An exported model stands in someone else's world: the sounds others hear.
    o.properties = ex::merge_sound_settings(ex::sound_run_defaults(programs), {ex::SoundRunSetting{"chartype", "monster", 0.0f}});
    json& triggers = j["triggers"];
    for (size_t t = 0; t < script.triggers.size() && t < triggers.size(); ++t) {
        json& markers = triggers[t]["markers"];
        for (size_t m = 0; m < script.triggers[t].markers.size() && m < markers.size(); ++m) {
            const ex::ScriptMarker& mk = script.triggers[t].markers[m];
            if (mk.handler < 0 && mk.sound >= 0) continue;
            ++o.seed;
            const ex::SoundRunResult run = ex::run_sound_cue(programs, mk.cue, o);
            if (!run.found) continue;
            json plays = json::array();
            for (const ex::SoundRunPlay& p : run.plays) {
                plays.push_back({{"sound", tok(p.name)}, {"name", ex::script_token_label(p.name)}, {"time", mk.time + p.delay},
                                 {"volume", p.volumeDb}, {"pitch", p.pitch}});
                if (p.script > 0) plays.back()["script"] = programs.scripts[static_cast<size_t>(p.script)].fileId;
            }
            markers[m]["plays"] = std::move(plays);
        }
    }
}

json sound_footsteps_json(const cm::SoundScript& script, const std::vector<std::vector<uint8_t>>& handlerCode) {
    namespace ex = castlemist::extract;
    std::vector<std::string> names;
    names.reserve(script.sounds.size());
    for (const cm::MetaSound& m : script.sounds) names.push_back(cm::labelName64(m.name));
    ex::ScriptFootsteps f = ex::script_footsteps(names);
    if (f.empty()) return nullptr;
    for (const std::vector<uint8_t>& code : handlerCode) ex::script_terrain_lines(code, f.terrain);
    json grounds = json::array(), steps = json::array(), terrain = json::array();
    for (const std::string& g : f.grounds) {
        const ex::ScriptWord w = ex::script_ground(g);
        grounds.push_back({{"word", g}, {"name", w.sure ? json(w.name) : json(nullptr)}});
    }
    for (const ex::ScriptStep& st : f.steps) {
        const cm::MetaSound& m = script.sounds[static_cast<size_t>(st.sound)];
        steps.push_back({{"sound", tok(m.name)}, {"name", names[static_cast<size_t>(st.sound)]}, {"ground", st.ground},
                         {"size", st.size}, {"part", st.part}, {"foot", st.foot}, {"action", st.action},
                         {"who", st.who == 'l' ? "own" : st.who == 'n' ? "others" : ""}});
    }
    for (const ex::ScriptTerrain& t : f.terrain) terrain.push_back({{"terrain", t.terrain}, {"ground", t.ground}});
    return {{"grounds", grounds}, {"steps", steps}, {"terrain", terrain}};
}

std::string write_model_sounds(const ModelPreview& model, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                               const json& tpl, const std::string& folderUtf8, const std::string& stem,
                               std::vector<std::string>& warnings) {
    if (!model.soundScript) return {};
    const std::vector<uint8_t> bytes = readFile(model.soundScript);
    cm::SoundScript script;
    std::vector<std::vector<uint8_t>> handlerCode;
    try {
        if (!bytes.empty()) {
            cm::Extractor ex(bytes, tpl);
            script = ex.parseSoundScript();
            for (auto& h : ex.parseScriptLinks().handlerCode) handlerCode.push_back(std::move(h.second));
        }
    } catch (const std::exception& e) {
        warnings.push_back("sound script " + std::to_string(model.soundScript) + ": " + e.what());
        return {};
    }
    if (!script.present) {
        warnings.push_back("sound script " + std::to_string(model.soundScript) + " did not read");
        return {};
    }
    // The scripts it shares with others of its kind. 72 models have all their sounds there.
    struct Shared {
        const castlemist::extract::ScriptReference* from;
        cm::SoundScript script;
    };
    const castlemist::extract::SoundScriptView own = castlemist::extract::read_sound_script(bytes, tpl);
    const std::vector<castlemist::extract::SharedSoundScript> reached =
        castlemist::extract::read_shared_scripts(own, bytes, readFile, tpl);
    std::vector<Shared> shared;
    for (const castlemist::extract::SharedSoundScript& s : reached) {
        try {
            cm::SoundScript r = cm::Extractor(s.bytes, tpl).parseSoundScript();
            if (r.present && !r.sounds.empty()) shared.push_back({&s.from, std::move(r)});
        } catch (const std::exception& e) {
            warnings.push_back("shared sound script " + std::to_string(s.from.fileId) + ": " + e.what());
        }
    }
    if (script.sounds.empty() && shared.empty()) return {};
    const fs::path folder = fs::u8path(folderUtf8);
    std::map<uint32_t, std::string> paths;
    std::set<uint32_t> seen;
    const std::u8string soundsU8 = (folder / "sounds").u8string();
    const auto write_files = [&](const cm::SoundScript& of) {
        for (const cm::MetaSound& m : of.sounds)
            for (const cm::SoundFile& f : m.files) {
                if (!seen.insert(f.fileId).second) continue;
                const std::string file =
                    write_audio_file(f.fileId, readFile, std::string(soundsU8.begin(), soundsU8.end()), warnings, "sounds/");
                if (!file.empty()) paths[f.fileId] = "sounds/" + file;
            }
    };
    write_files(script);
    for (const Shared& s : shared) write_files(s.script);
    const std::string name = stem + "_sounds.json";
    json root = sound_sidecar_json(model, script, model.soundScript, paths, &warnings);
    // What the handlers start: with every script they reach, also those whose sounds are not written.
    if (own.ok && std::any_of(own.triggers.begin(), own.triggers.end(), [](const auto& t) {
            return std::any_of(t.markers.begin(), t.markers.end(), [](const auto& m) { return m.handler >= 0 || m.sound < 0; });
        })) {
        const auto uses = castlemist::extract::read_shared_scripts(own, bytes, readFile, tpl, true);
        std::vector<std::pair<uint32_t, const castlemist::extract::SoundScriptView*>> others;
        for (const auto& s : uses) others.emplace_back(s.from.fileId, &s.view);
        add_sound_plays(root, own, castlemist::extract::sound_run_set(own, others));
    }
    // Footsteps by ground: only a script with step sounds gets the key.
    if (json steps = sound_footsteps_json(script, handlerCode); !steps.is_null()) root["footsteps"] = std::move(steps);
    // Apart from the script's own sounds: a reader that plays every loop must not start a library's.
    for (const Shared& s : shared) {
        json part = sound_sidecar_json(model, s.script, s.from->fileId, paths);
        part["name"] = s.from->label;
        root["shared"].push_back(std::move(part));
    }
    const std::string text = root.dump(1);
    if (!write_bytes(folder / name, std::vector<uint8_t>(text.begin(), text.end()))) {
        warnings.push_back("cannot write " + name);
        return {};
    }
    return name;
}

ScriptSounds write_script_sounds(uint32_t scriptId, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                                 const json& tpl, const std::string& folderUtf8, std::vector<std::string>& warnings) {
    ScriptSounds out;
    const std::vector<uint8_t> bytes = readFile(scriptId);
    if (bytes.empty()) {
        warnings.push_back("audio: script " + std::to_string(scriptId) + " not in the dat");
        return out;
    }
    try {
        cm::Extractor ex(bytes, tpl);
        const cm::SoundScript script = ex.parseSoundScript();
        out.links = ex.parseScriptLinks();
        out.read = script.present;
        out.sounds = script.sounds.size();
    } catch (const std::exception& e) {
        warnings.push_back("audio: script " + std::to_string(scriptId) + ": " + e.what());
        return out;
    }
    if (!out.read) {
        warnings.push_back("audio: script " + std::to_string(scriptId) + " is not an AMSP sound script");
        return out;
    }
    ModelPreview none;   // no clips: triggers resolve to none (the particle-browser sound-folder rule)
    none.soundScript = scriptId;
    out.sidecar = write_model_sounds(none, readFile, tpl, folderUtf8, std::to_string(scriptId), warnings);
    return out;
}

uint64_t tokenize_name64(const std::string& name) {
    uint64_t v = 0;
    int sh = 0;
    for (char ch : name) {
        if (sh >= 60) break;
        if (ch >= 'a' && ch <= 'z') v |= uint64_t(ch - 'a' + 1) << sh;
        sh += 5;
    }
    return v;
}

std::vector<MusicPick> resolve_map_music(const cm::Extractor::AudioSettings& settings,
                                         const std::vector<cm::Extractor::ScriptLinks>& scripts,
                                         const std::vector<std::string>& names) {
    std::vector<MusicPick> out;
    std::set<size_t> picked;
    auto add = [&](size_t k, std::string when, const char* how) {
        if (picked.insert(k).second) out.push_back({k, std::move(when), how});
    };
    auto when_of = [&](size_t k) -> std::string {
        const std::string n = cm::detokenizeName64(settings.playlists[k].name);
        if (n.size() > 3 && n.compare(n.size() - 3, 3, "day") == 0) return "day";
        if (n.size() > 3 && n.compare(n.size() - 3, 3, "ngt") == 0) return "night";
        return "always";
    };
    // (1) musicCue
    for (const auto& s : scripts)
        for (size_t k = 0; s.musicCue && k < settings.playlists.size(); ++k)
            if (settings.playlists[k].name == s.musicCue) add(k, when_of(k), "musicCue");
    if (!out.empty()) return out;
    // (2) a playlist token in a handler's byteCode (low 56 bits + the eighth byte's low nibble)
    for (size_t k = 0; k < settings.playlists.size(); ++k) {
        const uint64_t t = settings.playlists[k].name;
        if (!t) continue;
        uint8_t pat[7];
        for (int q = 0; q < 7; ++q) pat[q] = uint8_t(t >> (8 * q));
        bool hit = false;
        for (const auto& s : scripts)
            for (const auto& hc : s.handlerCode) {
                const std::vector<uint8_t>& code = hc.second;
                for (size_t i = 0; !hit && i + 8 <= code.size(); ++i)
                    hit = std::memcmp(&code[i], pat, 7) == 0 && (code[i + 7] & 0x0f) == uint8_t((t >> 56) & 0x0f);
            }
        if (hit) add(k, when_of(k), "handlerToken");
    }
    if (!out.empty()) return out;
    // (3) <stem>day / <stem>ngt whose stem starts one of the map's names
    std::vector<std::string> lower;
    for (const std::string& n : names) {
        std::string l;
        for (char ch : n) {
            if (ch >= 'a' && ch <= 'z') l.push_back(ch);
            else if (ch >= 'A' && ch <= 'Z') l.push_back(char(ch - 'A' + 'a'));
        }
        if (!l.empty()) lower.push_back(l);
    }
    for (size_t k = 0; k < settings.playlists.size(); ++k) {
        const std::string w = when_of(k);
        if (w == "always") continue;
        const std::string n = cm::detokenizeName64(settings.playlists[k].name);
        const std::string stem = n.substr(0, n.size() - 3);
        if (stem.size() < 5) continue;
        for (const std::string& l : lower)
            if (l.compare(0, stem.size(), stem) == 0) { add(k, w, "namePair"); break; }
    }
    return out;
}

} // namespace castlemist::exportgltf
