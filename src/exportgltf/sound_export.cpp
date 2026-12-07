/// @file
/// @brief sound_sidecar_json / write_model_sounds: a model's AMSP sound script as
///        `<stem>_sounds.json` and its sound files (see sound_export.h).
#include "castlemist/exportgltf/sound_export.h"

#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/world/anim.h"

#include "internal.h"
#include "long_path.h"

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
    const char* ext = c->codec == castlemist::audio::CODEC_MP3 ? ".mp3"
                    : c->codec == castlemist::audio::CODEC_OGG ? ".ogg"
                    : c->codec == castlemist::audio::CODEC_WAV ? ".wav" : ".flac";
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

json sound_sidecar_json(const ModelPreview& model, const cm::SoundScript& script, uint32_t scriptId,
                        const std::map<uint32_t, std::string>& audioPaths) {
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

std::string write_model_sounds(const ModelPreview& model, const std::function<std::vector<uint8_t>(uint32_t)>& readFile,
                               const json& tpl, const std::string& folderUtf8, const std::string& stem,
                               std::vector<std::string>& warnings) {
    if (!model.soundScript) return {};
    const std::vector<uint8_t> bytes = readFile(model.soundScript);
    cm::SoundScript script;
    try {
        if (!bytes.empty()) script = cm::Extractor(bytes, tpl).parseSoundScript();
    } catch (const std::exception& e) {
        warnings.push_back("sound script " + std::to_string(model.soundScript) + ": " + e.what());
        return {};
    }
    if (!script.present) {
        warnings.push_back("sound script " + std::to_string(model.soundScript) + " did not read");
        return {};
    }
    if (script.sounds.empty()) return {};
    const fs::path folder = fs::u8path(folderUtf8);
    std::map<uint32_t, std::string> paths;
    std::set<uint32_t> seen;
    const std::u8string soundsU8 = (folder / "sounds").u8string();
    for (const cm::MetaSound& m : script.sounds)
        for (const cm::SoundFile& f : m.files) {
            if (!seen.insert(f.fileId).second) continue;
            const std::string name =
                write_audio_file(f.fileId, readFile, std::string(soundsU8.begin(), soundsU8.end()), warnings, "sounds/");
            if (!name.empty()) paths[f.fileId] = "sounds/" + name;
        }
    const std::string name = stem + "_sounds.json";
    const std::string text = sound_sidecar_json(model, script, model.soundScript, paths).dump(1);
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
