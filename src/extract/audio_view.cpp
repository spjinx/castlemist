/// @file
/// @brief The audio viewers' reading side (castlemist/extract/audio_view.h): a bank
///        index, a voice bank, one sound and a sound script, each as one view.

#include "castlemist/extract/audio_view.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iterator>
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

ScriptRange range_of(const cm::SoundRange& r) {
    ScriptRange out;
    out.lo = r.min;
    out.hi = r.max;
    out.bias = r.bias;
    return out;
}

ScriptRange range_of(const float mm[2], uint8_t bias) {
    ScriptRange out;
    out.lo = mm[0];
    out.hi = mm[1];
    out.bias = bias;
    return out;
}

ScriptParam param_of(const cm::SoundParam& p) {
    ScriptParam out;
    out.type = p.type;
    out.value = p.value;
    out.random = p.hasRandom;
    out.bias = p.randomValue.bias;
    out.time = range_of(p.randomTime);
    out.envelope = p.hasEnvelope;
    if (p.hasEnvelope) {
        out.env.inputType = p.envelope.inputType;
        out.env.input = script_token_label(p.envelope.inputParameter);
        out.env.inputScale = p.envelope.inputScale;
        out.env.inputOffset = p.envelope.inputOffset;
        out.env.outputScale = p.envelope.outputScale;
        out.env.outputOffset = p.envelope.outputOffset;
        out.env.points = p.envelope.points;
        out.env.legacy = p.envelope.legacy;
    }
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

/// A value with its name: `proven` values were read off the tool beside this stored number.
ScriptEnum enum_of(int v, std::initializer_list<std::pair<int, const char*>> proven,
                   std::initializer_list<std::pair<int, const char*>> guessed) {
    ScriptEnum e;
    e.value = v;
    for (const auto& [k, name] : proven)
        if (k == v) {
            e.text = name;
            e.guess = false;
            e.named = true;
            return e;
        }
    for (const auto& [k, name] : guessed)
        if (k == v) {
            e.text = name;
            e.named = true;
            return e;
        }
    e.text = std::to_string(v);
    return e;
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
        // BKCK stores both timestamps in seconds, including for encrypted slots.
        const float duration = e.length - e.offset;
        if (e.offset >= 0 && std::isfinite(duration) && duration > 0) s.length = duration;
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

// The names below: docs/research/gw2-sound-scripts.md, "Proven and guessed". Proven = the tool's
// screenshot shows the label for a sound whose shipped script (84846) stores that value.
// Every other name is a GUESS and comes back with `guess` set.
// Loop mode 0 is a guess too: the tool's picture of "sails" says "Looping", its shipped
// script stores 0 (the same script's "fabric" stores 0 and says "No Looping"). 1 is proven by
// count: 97% of the sounds named "loop" store it, 23% of all (gw2-proofs.md 2.11).
ScriptEnum script_loop_mode(int v) { return enum_of(v, {{1, "Looping"}}, {{0, "No looping"}}); }

ScriptEnum script_position_mode(int v) {
    // 1: 8 sounds, all of category "ui". 2: 5,242 sounds, 98% "ambient", with an offset range.
    return enum_of(v, {{0, "World relative"}}, {{1, "Listener relative"}, {2, "Random spot nearby"}});
}

ScriptEnum script_channel_priority(int v) {
    return enum_of(v, {{2, "Normal priority"}}, {{0, "Lowest priority"}, {1, "Low priority"}, {3, "High priority"}, {4, "Highest priority"}});
}

ScriptEnum script_param_type(int v) { return enum_of(v, {{0, "Simple"}, {1, "Randomized"}, {2, "Envelope"}}, {}); }

ScriptEnum script_envelope_input(int v) {
    // 3 and 4 always come with a named value (3: localplayer, smoothspeed, speed; 4: timeofday,
    // uwdepth, intensity). 0, 2 and 5 have no name here.
    return enum_of(v, {{1, "Target distance"}}, {{3, "Named value"}, {4, "Named value (global)"}});
}

ScriptEnum script_bias(int v) { return enum_of(v, {}, {}); }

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
        s.bone = m.offsetBone;
        s.boneLabel = script_token_label(m.offsetBone);
        s.positionMode = m.positionMode;
        s.channelPriority = m.channelPriority;
        s.channelMode = m.channelMode;
        s.channelMax = m.channelMax;
        s.channelFadeIn = m.channelFadeIn;
        s.channelFadeOut = m.channelFadeOut;
        for (int k = 0; k < 3; ++k) s.positionOffset[k] = m.positionOffset[k];
        s.positionAngle = range_of(m.positionOffsetAngle);
        s.positionRange = range_of(m.positionRange);
        s.startOffset = range_of(m.startTimeOffset);
        s.playLength = range_of(m.playLength, m.playLengthBias);
        s.replayDelay = range_of(m.replayDelay, m.replayDelayBias);
        s.initialDelay = range_of(m.initialDelay, m.initialDelayBias);
        s.repeatCount = range_of(m.repeatCount);
        s.repeatTime = range_of(m.repeatTime);
        s.repeatTimeFrom = m.repeatTimeFrom;
        s.pan = param_of(m.pan);
        s.endCueLabel = script_token_label(m.endCue);
        if (m.hasAttenuation) {
            s.doppler = m.attenuationData.doppler;
            for (int c = 0; c < cm::kSoundCurveCount; ++c)
                if (m.attenuationData.has[c]) s.curves.push_back({cm::soundCurveField(c), param_of(m.attenuationData.curve[c])});
        }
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
        // Two literals joined: 04 02 A, 04 02 B, 06 names the sound A + B ("l" + "footlgsnd").
        // 50,845 such pairs name a sound of their own script (scan of 2026-12-22). UNPROVEN.
        for (size_t p = 0; p + 21 <= h.code.size(); ++p) {
            if (h.code[p] != 0x04 || h.code[p + 1] != 0x02 || h.code[p + 10] != 0x04 || h.code[p + 11] != 0x02 || h.code[p + 20] != 0x06) continue;
            uint64_t a = 0, b = 0;
            std::memcpy(&a, h.code.data() + p + 2, 8);
            std::memcpy(&b, h.code.data() + p + 12, 8);
            // Letters only on both sides ("l" is one letter: no script_token_is_name here).
            const std::string joined = script_token_label(a) + script_token_label(b);
            if (!a || !b || joined.size() > 12 ||
                !std::all_of(joined.begin(), joined.end(), [](char ch) { return ch >= 'a' && ch <= 'z'; })) continue;
            auto it = soundByName.find(cm::tokenizeBoneName(joined));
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
    // Footsteps: the step sounds by their names, the terrain table of the handlers'
    // code, and the properties that pick a step.
    {
        std::vector<std::string> names;
        names.reserve(out.sounds.size());
        for (const ScriptSound& snd : out.sounds) names.push_back(snd.label);
        out.footsteps = script_footsteps(names);
        ScriptFootsteps& f = out.footsteps;
        if (!f.empty()) {
            std::unordered_map<std::string, int> handlerByLabel;
            for (size_t i = 0; i < out.handlers.size(); ++i) handlerByLabel.emplace(out.handlers[i].label, static_cast<int>(i));
            for (ScriptStep& st : f.steps) {
                if (st.size.empty()) continue;
                if (auto it = handlerByLabel.find("foot" + st.size + st.part + st.ground); it != handlerByLabel.end()) st.handler = it->second;
            }
            for (const ScriptHandler& h : out.handlers) script_terrain_lines(h.code, f.terrain);
        }
        for (const ScriptProperty& pr : out.properties) {
            std::string* to = pr.label == "foottype" ? &f.footType : pr.label == "surfacetype" ? &f.surfaceType
                            : pr.label == "armortype" ? &f.armorType : pr.label == "sizetype" ? &f.sizeType
                            : pr.label == "materialtype" ? &f.materialType : pr.label == "blingtype" ? &f.blingType : nullptr;
            if (to && to->empty()) *to = pr.tokenLabel;
        }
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

// ---------------------------------------------------------- shared scripts --

bool script_shared_name(const std::string& n) {
    return n.size() >= 4 && (n.compare(0, 4, "root") == 0 || n.compare(n.size() - 4, 4, "root") == 0);
}

std::vector<ScriptReference> script_shared_refs(const SoundScriptView& script) {
    std::vector<ScriptReference> out;
    for (const ScriptReference& r : script.references) {
        if (!r.fileId || !script_shared_name(r.label)) continue;
        if (std::none_of(out.begin(), out.end(), [&](const ScriptReference& o) { return o.fileId == r.fileId; })) out.push_back(r);
    }
    return out;
}

std::vector<SharedSoundScript> read_shared_scripts(const SoundScriptView& own, const std::vector<uint8_t>& ownBytes,
                                                   const std::function<std::vector<uint8_t>(uint32_t)>& read, const nlohmann::json& tpl) {
    std::vector<SharedSoundScript> out;
    std::vector<ScriptReference> next = script_shared_refs(own);
    for (size_t i = 0; i < next.size(); ++i) {   // grows as it goes; a file is asked for once
        try {
            SharedSoundScript s;
            s.from = next[i];
            s.bytes = read(s.from.fileId);
            // A file can have more than one id: the bytes tell.
            if (s.bytes.empty() || s.bytes == ownBytes ||
                std::any_of(out.begin(), out.end(), [&](const SharedSoundScript& o) { return o.bytes == s.bytes; }))
                continue;
            s.view = read_sound_script(s.bytes, tpl);
            if (!s.view.ok) continue;
            for (ScriptReference& r : script_shared_refs(s.view))
                if (std::none_of(next.begin(), next.end(), [&](const ScriptReference& o) { return o.fileId == r.fileId; }))
                    next.push_back(std::move(r));
            out.push_back(std::move(s));
        } catch (const std::exception&) {
            // Left out: the reference itself stays in the script's list.
        }
    }
    return out;
}

// --------------------------------------------------------------- footsteps --

namespace {

struct WordName {
    const char* word;
    const char* name;   ///< null: not sure, the raw word is shown
};
// The grounds of the step names (wad .. snw: the 13 a creature's handlers name; the rest
// are in the shared footstep script or in a terrain table) and the maps' terrain words.
// A name is given only where the word is plain; the terrain table backs most of them
// (sand01 picks snd, grass01 grs, mud01 mud, stone01 and rock01 rck, coin01 con).
constexpr WordName kGrounds[] = {
    {"wad", "Shallow water"}, {"snd", "Sand"},      {"mud", "Mud"},          {"wdh", "Hollow wood"},
    {"mth", "Hollow metal"},  {"rck", "Rock"},      {"wds", "Solid wood"},   {"grs", "Grass"},
    {"mts", "Solid metal"},   {"lvs", "Leaves"},    {"drt", "Dirt"},         {"snw", "Snow"},
    {"con", "Coins"},         {"ice", "Ice"},       {"wtr", "Water"},        {"wat", "Water"},
    {"stn", "Stone"},         {"lav", "Lava"},      {"pud", "Puddle"},       {"crm", nullptr},
    {"wdt", nullptr},         {"brd", nullptr},     {"ebt", nullptr},        {"mtg", nullptr},
    {"gla", nullptr},         {"wed", nullptr},     {"clo", nullptr},
};
constexpr WordName kTerrains[] = {
    {"sand01", "Sand"}, {"dirt01", "Dirt"},   {"grass01", "Grass"}, {"mud01", "Mud"},  {"rock01", "Rock"},
    {"stone01", "Stone"}, {"coin01", "Coins"}, {"coin", "Coins"},   {"none", "None"},
};
// The foot types of the shared footstep script's names. What each means is not known.
constexpr const char* kFeet[] = {"hd", "sf", "br", "pw", "hf", "sq", "rk"};

bool is_ground(const std::string& w) {
    for (const WordName& g : kGrounds)
        if (w == g.word) return true;
    return false;
}
ScriptWord word_of(const std::string& w, const WordName* names, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (w == names[i].word && names[i].name) return {w, names[i].name, true};
    return {w, w, false};
}
void add_once(std::vector<std::string>& to, const std::string& w) {
    if (!w.empty() && std::find(to.begin(), to.end(), w) == to.end()) to.push_back(w);
}
/// "lfootlgwad01" -> "lfootlgwad": a token's two-digit ending counts copies of a name.
std::string without_number(std::string s) {
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (s.size() > 2 && digit(s[s.size() - 1]) && digit(s[s.size() - 2])) s.resize(s.size() - 2);
    return s;
}
/// The actions of the shared footstep script: a known one, or a scuff ("scmeddn").
bool is_step_action(const std::string& w) {
    static constexpr const char* k[] = {"wkhl", "wkto", "rnhl", "rnto", "jump", "land", "slide"};
    for (const char* a : k)
        if (w == a) return true;
    return w.size() > 2 && w.compare(0, 2, "sc") == 0;
}
bool lower_letters(const std::string& s) {
    for (char c : s)
        if (c < 'a' || c > 'z') return false;
    return !s.empty();
}

} // namespace

ScriptWord script_ground(const std::string& word) {
    ScriptWord w = word_of(word, kGrounds, std::size(kGrounds));
    return w.sure ? w : word_of(word, kTerrains, std::size(kTerrains));
}
ScriptWord script_step_size(const std::string& word) {
    static constexpr WordName k[] = {{"sm", "Small"}, {"md", "Medium"}, {"lg", "Large"}};
    return word_of(word, k, std::size(k));
}
ScriptWord script_step_action(const std::string& word) {
    static constexpr WordName k[] = {{"wkhl", "Walk, heel"}, {"wkto", "Walk, toe"}, {"rnhl", "Run, heel"}, {"rnto", "Run, toe"},
                                     {"jump", "Jump"},       {"land", "Land"},      {"slide", "Slide"}};
    return word_of(word, k, std::size(k));
}

ScriptFootsteps script_footsteps(const std::vector<std::string>& soundNames) {
    ScriptFootsteps out;
    std::vector<ScriptStep> slides;   // <ground>slide: kept only when two grounds have one
    for (size_t i = 0; i < soundNames.size(); ++i) {
        const std::string n = without_number(soundNames[i]);
        if (!lower_letters(n)) continue;
        ScriptStep st;
        st.sound = static_cast<int>(i);
        // [l|n] foot <sm|md|lg> [f|r] <ground>
        const size_t foot0 = n[0] == 'l' || n[0] == 'n' ? 1 : 0;
        if (n.compare(foot0, 4, "foot") == 0) {
            const std::string rest = n.substr(foot0 + 4);
            if (rest.size() != 5 && !(rest.size() == 6 && (rest[2] == 'f' || rest[2] == 'r'))) continue;
            st.size = rest.substr(0, 2);
            if (rest.size() == 6) st.part = rest.substr(2, 1);
            st.ground = rest.substr(rest.size() - 3);
            if ((st.size == "sm" || st.size == "md" || st.size == "lg") && is_ground(st.ground)) {
                if (foot0) st.who = n[0];
                out.steps.push_back(std::move(st));
            }
            continue;
        }
        if (n.size() < 6 || !is_ground(n.substr(0, 3))) continue;
        st.ground = n.substr(0, 3);
        if (n.compare(3, std::string::npos, "slide") == 0) {
            st.action = "slide";
            slides.push_back(std::move(st));
            continue;
        }
        const std::string foot = n.substr(3, 2);
        if (n.size() < 7 || std::find_if(std::begin(kFeet), std::end(kFeet), [&](const char* f) { return foot == f; }) == std::end(kFeet)) continue;
        st.foot = foot;
        st.action = n.substr(5);
        // A hit table is built the same way ("mudhdmd", script 333638): only an action of
        // a foot makes a step.
        if (is_step_action(st.action)) out.steps.push_back(std::move(st));
    }
    // One "mudslide" is a landslide; slides on two grounds or more are steps.
    std::vector<std::string> slideGrounds;
    for (const ScriptStep& st : slides) add_once(slideGrounds, st.ground);
    if (slideGrounds.size() >= 2)
        for (ScriptStep& st : slides) out.steps.push_back(std::move(st));
    std::sort(out.steps.begin(), out.steps.end(), [](const ScriptStep& a, const ScriptStep& b) { return a.sound < b.sound; });
    for (const ScriptStep& st : out.steps) {
        add_once(out.grounds, st.ground);
        add_once(out.sizes, st.size);
        add_once(out.feet, st.foot);
        add_once(out.actions, st.action);
    }
    return out;
}

void script_terrain_lines(const std::vector<uint8_t>& code, std::vector<ScriptTerrain>& out) {
    // The pattern, as the handlers "hfootlg" / "hfootsm" hold it 367 times over (the
    // opcodes are inferred, see the research note):
    //   01 nn  04 02 <terrain>  0b          load local, push word, equals
    //   [0e ...]                            or, between several such compares
    //   0f xx xx  04 02 <ground>  02 nn 05  jump if false; push word, store local
    const uint8_t* c = code.data();
    const size_t n = code.size();
    std::vector<uint64_t> pending;
    size_t p = 0;
    auto token_at = [&](size_t at) {
        uint64_t t = 0;
        std::memcpy(&t, c + at, 8);
        return t;
    };
    while (p < n) {
        // a compare with a word
        if (p + 13 <= n && c[p] == 0x01 && c[p + 2] == 0x04 && c[p + 3] == 0x02 && c[p + 12] == 0x0b) {
            if (pending.size() < 16) pending.push_back(token_at(p + 4));
            p += 13;
            while (p < n && c[p] == 0x0e) ++p;
            continue;
        }
        // a compare with a number, inside the same chain
        if (!pending.empty() && p + 9 <= n && c[p] == 0x01 && c[p + 2] == 0x03 && c[p + 3] == 0x01 && c[p + 8] == 0x0b) {
            p += 9;
            while (p < n && c[p] == 0x0e) ++p;
            continue;
        }
        if (!pending.empty() && p + 16 <= n && c[p] == 0x0f && c[p + 3] == 0x04 && c[p + 4] == 0x02 && c[p + 13] == 0x02 && c[p + 15] == 0x05) {
            const uint64_t g = token_at(p + 5);
            const std::string ground = script_token_label(g);
            if (script_token_is_name(g) && is_ground(ground)) {
                for (uint64_t t : pending) {
                    if (t && !script_token_is_name(t)) continue;
                    const std::string terrain = script_token_label(t);
                    const bool have = std::any_of(out.begin(), out.end(), [&](const ScriptTerrain& l) { return l.terrain == terrain; });
                    if (!have && out.size() < 64) out.push_back({terrain, ground});
                }
            }
            pending.clear();
            p += 16;
            continue;
        }
        pending.clear();
        ++p;
    }
}

int script_step_for(const ScriptFootsteps& steps, const std::string& ground, const std::string& size, const std::string& foot,
                    const std::string& action) {
    int best = -1, bestScore = -1;
    for (size_t i = 0; i < steps.steps.size(); ++i) {
        const ScriptStep& st = steps.steps[i];
        if (st.ground != ground) continue;
        if ((!size.empty() && st.size != size) || (!foot.empty() && st.foot != foot) || (!action.empty() && st.action != action)) continue;
        int score = 0;
        if (!steps.footType.empty() && st.foot == steps.footType) score += 8;
        if (st.who != 'n') score += 4;
        if (st.action.empty() || st.action == "wkhl") score += 2;
        if (st.size.empty() || st.size == "lg") score += 1;
        if (score > bestScore) {
            bestScore = score;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// ----------------------------------------------- the script viewer's opening --

void set_sound_script_viewer(bool on) { g_script_viewer.store(on); }
bool sound_script_viewer() { return g_script_viewer.load(); }
LightSoundScripts::LightSoundScripts() { ++t_light_scopes; }
LightSoundScripts::~LightSoundScripts() { --t_light_scopes; }
bool sound_scripts_light() { return t_light_scopes > 0 && g_script_viewer.load(); }

} // namespace castlemist::extract
