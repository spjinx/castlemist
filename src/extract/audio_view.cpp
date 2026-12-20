/// @file
/// @brief The audio viewers' reading side (castlemist/extract/audio_view.h): a bank
///        index, a voice bank, one sound and a sound script, each as one view.

#include "castlemist/extract/audio_view.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "castlemist/core/packfile.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/native/gw2model.hpp"
#include "internal.h"

namespace castlemist::extract {
namespace {

namespace au = castlemist::audio;
namespace cm = castlemist::model;

std::string narrow(const wchar_t* w) {
    std::string s;
    for (; w && *w; ++w) s.push_back(static_cast<char>(*w));  // the language names are ASCII
    return s;
}

std::string number(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

ScriptParam param_of(const cm::SoundParam& p) {
    ScriptParam out;
    out.type = p.type;
    if (p.type == 1) {
        out.lo = std::min(p.randomMin, p.randomMax);
        out.hi = std::max(p.randomMin, p.randomMax);
    } else if (p.type == 2 && p.hasEnvelope) {
        out.points = static_cast<int>(p.envelope.points.size());
        bool first = true;
        for (const auto& pt : p.envelope.points) {
            const float v = pt.second * p.envelope.outputScale + p.envelope.outputOffset;
            out.lo = first ? v : std::min(out.lo, v);
            out.hi = first ? v : std::max(out.hi, v);
            first = false;
        }
    } else {
        out.lo = out.hi = p.value;
    }
    return out;
}

ScriptField field_of(const cm::Extractor::ScriptField& f) {
    ScriptField out;
    out.name = f.name;
    out.kind = f.kind;
    if (f.numbers > 0) {
        for (int i = 0; i < f.numbers; ++i) out.value += (i ? ", " : "") + number(f.number[i]);
    } else if (f.kind == "array") {
        out.value = std::to_string(f.bits) + (f.bits == 1 ? " entry" : " entries");
    } else if (f.kind == "ptr") {
        out.value = f.bits ? "set" : "none";
    } else if (f.kind == "filename") {
        out.value = f.bits ? "file " + std::to_string(f.bits) : "none";
    } else if (f.kind == "qword" || f.kind == "token64") {
        if (!f.bits) {
            out.value = "0";
        } else {
            char hex[24];
            std::snprintf(hex, sizeof hex, "0x%llX", static_cast<unsigned long long>(f.bits));
            out.value = script_token_is_name(f.bits) ? script_token_label(f.bits) + "  (" + hex + ")" : std::string(hex);
        }
    } else {
        out.value = std::to_string(f.bits);
    }
    return out;
}

std::vector<ScriptField> fields_of(const std::vector<cm::Extractor::ScriptField>& in) {
    std::vector<ScriptField> out;
    out.reserve(in.size());
    for (const auto& f : in) out.push_back(field_of(f));
    return out;
}

ScriptFile file_of(uint32_t fileId, float weight, float volume, uint64_t language, uint64_t condition) {
    ScriptFile f;
    f.fileId = fileId;
    f.weight = weight;
    f.volume = volume;
    f.language = language;
    f.condition = condition;
    f.languageLabel = script_token_label(language);
    f.conditionLabel = script_token_label(condition);
    return f;
}

std::atomic<bool> g_script_viewer{false};
thread_local int t_light_scopes = 0;

} // namespace

// -------------------------------------------------------- bank index (ABIX) --

uint32_t BankIndexView::bank_file(uint32_t language, uint32_t bank) const {
    if (language >= languages.size()) return 0;
    const std::vector<uint32_t>& b = languages[language].banks;
    return bank < b.size() ? b[bank] : 0;
}

BankIndexView read_bank_index(const uint8_t* data, size_t size) {
    BankIndexView out;
    au::BankIndex ix;
    if (!data || !au::openBankIndex(data, size, ix, out.error)) {
        if (out.error.empty()) out.error = "not a bank index";
        return out;
    }
    out.ok = true;
    out.pointerSize = ix.v.ps;
    std::vector<uint8_t> any;
    const uint32_t slots = std::min(ix.languages, kBankIndexMaxLanguages);
    if (slots < ix.languages)
        out.note = "The index has " + std::to_string(ix.languages) + " language slots; the first " + std::to_string(slots) +
                   " are read.";
    uint64_t entries = 0;   // over every list read: the slots may all share one
    for (uint32_t i = 0; i < slots; ++i) {
        BankIndexLanguage lang;
        lang.slot = i;
        lang.name = narrow(castlemist::core::language_name(i));
        if (lang.name == "?") {
            lang.name = "Language " + std::to_string(i);
            lang.named = false;
        }
        uint32_t count = 0;
        size_t names = 0;
        if (!au::bankIndexList(ix, i, count, names, lang.error)) {
            out.languages.push_back(std::move(lang));
            continue;
        }
        if (entries + count > kBankIndexMaxEntries) {
            lang.error = "its bank list (" + std::to_string(count) + " entries) is past what the viewer reads";
            if (out.note.empty()) out.note = "Some bank lists are past what the viewer reads.";
            out.languages.push_back(std::move(lang));
            continue;
        }
        entries += count;
        lang.banks.assign(count, 0);
        for (uint32_t b = 0; b < count; ++b) {
            uint32_t file = 0;
            if (au::bankIndexFileId(ix, names, b, file) && file) {
                lang.banks[b] = file;
                ++lang.filled;
            }
        }
        out.bankSlots = std::max(out.bankSlots, count);
        if (any.size() < count) any.resize(count, 0);
        for (uint32_t b = 0; b < count; ++b)
            if (lang.banks[b]) any[b] = 1;
        out.languages.push_back(std::move(lang));
    }
    for (uint32_t b = 0; b < any.size(); ++b)
        if (any[b]) out.used.push_back(b);
    return out;
}

// --------------------------------------------------------- voice bank (ABNK) --

BankView read_bank(const uint8_t* data, size_t size) {
    BankView out;
    if (!data) {
        out.error = "no data";
        return out;
    }
    const au::BankWalk w = au::walkBank(data, size);
    if (!w.ok) {
        out.error = w.error.empty() ? std::string("not a voice bank") : w.error;
        return out;
    }
    out.ok = true;
    out.version = w.version;
    out.pointerSize = w.pointerSize;
    out.slots = static_cast<uint32_t>(w.entries.size());
    for (const au::BankEntry& e : w.entries) {
        if (e.state == au::BankEntry::Empty) continue;
        BankSound s;
        s.slot = e.slot;
        s.voiceId = e.voiceId;
        s.flags = e.flags;
        s.length = std::max(0.0f, e.length - e.offset);
        s.status = au::bankEntryStatus(e);
        switch (e.state) {
        case au::BankEntry::Audio:
            s.state = au::playableCodec(e.codec) ? BankSoundState::Playable : BankSoundState::ExportOnly;
            s.codec = au::codecName(e.codec);
            s.offset = e.audioOff;
            s.size = e.audioLen;
            break;
        case au::BankEntry::Encrypted:
            s.state = BankSoundState::Encrypted;
            s.offset = e.audioOff;
            s.size = e.audioLen;
            break;
        case au::BankEntry::Unsupported:
            s.state = BankSoundState::Unsupported;
            s.offset = e.audioOff;
            s.size = e.audioLen;
            break;
        default:
            s.state = BankSoundState::Unreadable;
            s.offset = e.dataOff;
            s.size = e.dataLen;
            break;
        }
        if (s.state == BankSoundState::Playable) ++out.playable;
        if (s.state == BankSoundState::Encrypted) ++out.encrypted;
        out.sounds.push_back(std::move(s));
    }
    return out;
}

std::vector<BankVoiceLine> bank_voice_lines(const uint8_t* data, size_t size, const std::string& datPath) {
    std::vector<BankVoiceLine> out;
    if (!data || !size || datPath.empty()) return out;
    ExtractedEntry entry;
    if (!build_bank_audio(std::vector<uint8_t>(data, data + size), datPath, entry)) return out;
    for (AudioClipCPU& c : entry.audio_clips) {
        if (!c.voice_id || !c.text_id) continue;
        BankVoiceLine line;
        line.voiceId = c.voice_id;
        line.textId = c.text_id;
        line.text = std::move(c.text);
        out.push_back(std::move(line));
    }
    return out;
}

// --------------------------------------------------------------- sound (ASND) --

SoundFileInfo read_sound_file(const uint8_t* data, size_t size, std::vector<uint8_t>* audio) {
    SoundFileInfo out;
    if (audio) audio->clear();
    if (!data || size < 4) {
        out.status = "unreadable: no data";
        return out;
    }
    au::AsndInfo info;
    std::string why;
    const bool asnd = size >= 12 && data[0] == 'P' && data[1] == 'F' && std::memcmp(data + 8, "ASND", 4) == 0;
    if (asnd && au::parseAsnd(data, size, info, &why)) {
        out.length = std::max(0.0f, info.length - info.offset);
        out.channels = info.channels;
        if (!info.whole()) {
            out.status = au::audioCheckStatus(info.check);
            out.size = info.dataLen;
            return out;
        }
        out.found = true;
        out.playable = info.playable();
        out.codec = au::codecName(info.codec);
        out.size = info.audioLen;
        out.status = au::exportOnlyStatus(info.codec);
        if (audio) audio->assign(data + info.audioOff, data + info.audioOff + info.audioLen);
        return out;
    }
    // Anything else the player's own reader makes one sound of: a bare audio file, a raw
    // `asnd` blob, or an ASND the struct walk cannot read (castlemist::audio::extract).
    std::vector<au::Clip> clips = au::extract(data, size);
    if (clips.empty()) {
        out.status = asnd ? "unreadable: " + why : std::string("unsupported: no audio stream");
        return out;
    }
    au::Clip& c = clips.front();
    out.found = true;
    out.playable = au::playableCodec(c.codec);
    out.codec = au::codecName(c.codec);
    out.size = c.data.size();
    out.status = au::exportOnlyStatus(c.codec);
    if (audio) *audio = std::move(c.data);
    return out;
}

// ------------------------------------------------------- sound script (AMSP) --

std::string script_token_label(uint64_t token) { return token ? cm::labelName64(token) : std::string(); }

bool script_token_is_name(uint64_t token) {
    if (!token) return false;
    int letters = 0, gap = 0;
    for (int i = 0; i < 60; i += 5) {
        const uint64_t v = (token >> i) & 0x1F;
        if (v > 26) return false;
        if (v == 0) {
            ++gap;
            continue;
        }
        if (gap > 1) return false;   // letters after more than one lost character in a row
        gap = 0;
        ++letters;
    }
    return letters >= 2;
}

SoundScriptView read_sound_script(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl) {
    SoundScriptView out;
    if (!castlemist::core::is_packfile(bytes, "AMSP")) {
        out.error = "not a sound script";
        return out;
    }
    out.pointerSize = (bytes.size() >= 4 && ((bytes[2] | (bytes[3] << 8)) & 4)) ? 8 : 4;
    cm::SoundScript script;
    cm::Extractor::ScriptLinks links;
    cm::Extractor::ScriptDetails details;
    cm::Extractor::AudioSettings settings;
    try {
        cm::Extractor ex(bytes, tpl);
        details = ex.parseScriptDetails();
        script = ex.parseSoundScript();
        links = ex.parseScriptLinks();
        if (details.audioSettings) {
            try {
                settings = ex.parseAudioSettings();
            } catch (const std::exception&) {
                settings = {};   // the playlists stay empty; the rest of the script still shows
            }
        }
        out.truncated = ex.scriptBudgetHit();
    } catch (const std::exception& e) {
        out.error = std::string("the struct template could not read this script (") + e.what() + ")";
        return out;
    }
    out.version = details.version;
    out.rootType = details.rootType;
    if (!details.present) {
        out.error = "no AMSP chunk in this file";
        return out;
    }
    if (details.rootType.empty() || !script.present) {
        out.error = "the struct template has no layout for AMSP version " + std::to_string(details.version);
        return out;
    }
    out.ok = true;
    out.volume = script.volume;
    out.fields = fields_of(details.fields);
    out.audioSettings = details.audioSettings;
    out.settings = fields_of(details.settings);

    std::unordered_map<uint64_t, int> soundByName, handlerByName;
    for (size_t i = 0; i < script.sounds.size(); ++i) {
        const cm::MetaSound& m = script.sounds[i];
        ScriptSound s;
        s.name = m.name;
        s.category = m.category;
        s.label = script_token_label(m.name);
        s.categoryLabel = script_token_label(m.category);
        for (const cm::SoundFile& f : m.files) s.files.push_back(file_of(f.fileId, f.weight, f.volume, f.language, f.condition));
        s.volume = param_of(m.volume);
        s.pitch = param_of(m.pitch);
        s.attenuation = m.hasAttenuation;
        s.fadeIn = m.fadeIn;
        s.fadeOut = m.fadeOut;
        s.loopCount = m.loopCount;
        s.flags = m.flags;
        s.loopMode = m.loopMode;
        s.playbackMode = m.playbackMode;
        s.fileIterateMode = m.fileIterateMode;
        if (i < details.sounds.size()) s.fields = fields_of(details.sounds[i]);
        out.fileCount += s.files.size();
        if (m.name) soundByName.emplace(m.name, static_cast<int>(i));
        out.sounds.push_back(std::move(s));
    }

    // Which handler last listed each sound: one pass over each handler's code.
    std::vector<size_t> listedBy(script.sounds.size(), SIZE_MAX);
    for (size_t i = 0; i < links.handlerCode.size(); ++i) {
        ScriptHandler h;
        h.name = links.handlerCode[i].first;
        h.label = script_token_label(h.name);
        h.code = links.handlerCode[i].second;
        if (i < details.handlerFlags.size()) h.flags = details.handlerFlags[i];
        // Token literals: the byte pair 04 02, then the token (see the file comment; UNPROVEN).
        for (size_t p = 0; p + 10 <= h.code.size(); ++p) {
            if (h.code[p] != 0x04 || h.code[p + 1] != 0x02) continue;
            uint64_t tok = 0;
            std::memcpy(&tok, h.code.data() + p + 2, 8);
            auto it = soundByName.find(tok);
            if (it == soundByName.end() || listedBy[static_cast<size_t>(it->second)] == i) continue;
            listedBy[static_cast<size_t>(it->second)] = i;
            h.sounds.push_back(it->second);
        }
        if (h.name) handlerByName.emplace(h.name, static_cast<int>(i));
        out.handlers.push_back(std::move(h));
    }

    for (const cm::SoundTrigger& t : script.triggers) {
        ScriptTrigger tr;
        tr.name = t.name;
        tr.label = script_token_label(t.name);
        for (const cm::SoundMarker& mk : t.markers) {
            ScriptMarker m;
            m.cue = mk.cue;
            m.end = mk.end;
            m.label = script_token_label(mk.cue);
            m.endLabel = script_token_label(mk.end);
            m.time = mk.time;
            m.type = mk.type;
            if (auto it = handlerByName.find(mk.cue); it != handlerByName.end()) m.handler = it->second;
            if (auto it = soundByName.find(mk.cue); it != soundByName.end()) m.sound = it->second;
            tr.markers.push_back(std::move(m));
        }
        out.markerCount += tr.markers.size();
        out.triggers.push_back(std::move(tr));
    }

    for (const auto& r : links.scriptRefs) {
        ScriptReference ref;
        ref.name = r.first;
        ref.label = script_token_label(r.first);
        ref.fileId = r.second;
        out.references.push_back(std::move(ref));
    }
    for (const auto& p : details.properties) {
        ScriptProperty prop;
        prop.name = p.name;
        prop.label = script_token_label(p.name);
        prop.tokenValue = p.tokenValue;
        prop.tokenLabel = script_token_label(p.tokenValue);
        prop.floatValue = p.floatValue;
        out.properties.push_back(std::move(prop));
    }
    for (const auto& p : settings.playlists) {
        ScriptPlaylist pl;
        pl.name = p.name;
        pl.category = p.category;
        pl.label = script_token_label(p.name);
        pl.categoryLabel = script_token_label(p.category);
        for (const auto& f : p.files) pl.files.push_back(file_of(f.fileId, f.weight, f.volume, 0, 0));
        pl.volume = p.volume;
        pl.fadeIn = p.fadeIn;
        pl.fadeOut = p.fadeOut;
        pl.flags = p.flags;
        pl.iterateMode = p.iterateMode;
        out.playlists.push_back(std::move(pl));
    }
    return out;
}

// ----------------------------------------------- the script viewer's opening --

void set_sound_script_viewer(bool on) { g_script_viewer.store(on); }
bool sound_script_viewer() { return g_script_viewer.load(); }
LightSoundScripts::LightSoundScripts() { ++t_light_scopes; }
LightSoundScripts::~LightSoundScripts() { --t_light_scopes; }
bool sound_scripts_light() { return t_light_scopes > 0 && g_script_viewer.load(); }

} // namespace castlemist::extract
