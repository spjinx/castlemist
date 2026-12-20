/// @file
/// @brief Hand-built audio files for the audio viewers' tests: a bank index (ABIX), a
///        voice bank (ABNK) with every kind of slot, a sound (ASND) and a sound script
///        (AMSP) over a minimal struct template with the real field names. Nothing is
///        copied from game data.
///
/// Shared by test_extract_audio_view.cpp and test_ui_shell_audio.cpp.

#pragma once

#include "anim_view_fixture.h"

#include "castlemist/extract/audio_view.h"
#include "castlemist/native/gw2model.hpp"

#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace audio_fixture {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;
using anim_fixture::arrayOf;
using anim_fixture::embed;
using anim_fixture::field;
using anim_fixture::make_packfile;
using anim_fixture::Payload;
using anim_fixture::ptrTo;
using anim_fixture::scalars;
using cm::json;

inline uint64_t tok(const char* name) { return cm::tokenizeBoneName(name); }

// ------------------------------------------------- 64-bit packfiles, by hand --

/// A one-chunk packfile with 64-bit pointers, built front to back.
struct Pf {
    std::vector<uint8_t> b;
    size_t chunk = 0;
    Pf(const char* container, const char* chunkName, uint16_t version) {
        b = {'P', 'F', 5, 0, 0, 0, 12, 0};
        b.insert(b.end(), container, container + 4);
        chunk = b.size();
        b.insert(b.end(), chunkName, chunkName + 4);
        u32(0); u16(version); u16(16); u32(0);
    }
    void u16(uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
    void u32(uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
    void f32(float v) { uint32_t u; std::memcpy(&u, &v, 4); u32(u); }
    void zeros(size_t n) { b.insert(b.end(), n, 0); }
    size_t array_ptr(uint32_t count) { size_t at = b.size(); u32(count); zeros(8); return at; }
    void set_rel(size_t field, int64_t rel) { for (int k = 0; k < 8; ++k) b[field + 4 + size_t(k)] = uint8_t(uint64_t(rel) >> (8 * k)); }
    void point(size_t field, size_t target) { set_rel(field, int64_t(target) - int64_t(field + 4)); }
    void place(size_t field, const std::vector<uint8_t>& d) { point(field, b.size()); b.insert(b.end(), d.begin(), d.end()); }
    std::vector<uint8_t> finish() {
        const uint32_t size = uint32_t(b.size() - chunk - 8);
        for (int k = 0; k < 4; ++k) b[chunk + 4 + size_t(k)] = uint8_t(size >> (8 * k));
        return b;
    }
};

/// @p frames MPEG-1 Layer III frames, chained: a whole MP3 as castlemist::audio sees it.
inline std::vector<uint8_t> mp3(size_t frames) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t hdr[4] = {0xFF, 0xFB, 0x90, 0x00};
        out.insert(out.end(), hdr, hdr + 4);
        out.insert(out.end(), 413, uint8_t(i + 1));
    }
    return out;
}

/// Bytes that look random: what an encrypted span looks like.
inline std::vector<uint8_t> cipher(size_t n, uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<uint8_t> out(n);
    for (uint8_t& v : out) v = uint8_t(rng());
    out[0] = 0x8F;
    return out;
}

/// A PF ASND v2 (WaveformDataV2) holding @p audio, @p length seconds long from @p offset.
inline std::vector<uint8_t> asnd(const std::vector<uint8_t>& audio, float length = 0.0f, float offset = 0.0f) {
    Pf p("ASND", "ASND", 2);
    p.f32(length); p.f32(offset);
    p.zeros(8 + 28);                        // reservedData*, 2 reserved .. flags
    p.b.push_back(1); p.zeros(3); p.b.push_back(2); p.zeros(3);   // format 1, two channels
    const size_t a = p.array_ptr(uint32_t(audio.size()));
    p.array_ptr(0);
    p.place(a, audio);
    return p.finish();
}

struct Slot {
    uint32_t voiceId = 0;
    std::vector<uint8_t> data;   ///< empty = an empty slot
    float length = 0.0f, offset = 0.0f;
};

/// A V2 64-bit ABNK bank.
inline std::vector<uint8_t> bank(const std::vector<Slot>& slots) {
    Pf p("ABNK", "BKCK", 2);
    p.zeros(16);
    const size_t arr = p.array_ptr(uint32_t(slots.size()));
    p.zeros(8);
    p.point(arr, p.b.size());
    std::vector<size_t> fields;
    for (const Slot& s : slots) {
        p.u32(s.voiceId); p.u32(0); p.zeros(16);
        p.f32(s.length); p.f32(s.offset); p.zeros(4);
        fields.push_back(p.array_ptr(uint32_t(s.data.size())));
    }
    for (size_t i = 0; i < slots.size(); ++i)
        if (slots[i].data.empty()) p.point(fields[i], fields[i]);
        else p.place(fields[i], slots[i].data);
    return p.finish();
}

/// The bank the tests use: voices 120..124 in slots 0..4.
///   0 a playable MP3 (3 frames; 2.5 s stored, 0.5 s offset), 1 likely encrypted,
///   2 empty, 3 a second MP3 (1.25 s), 4 bytes that are no packfile.
inline std::vector<uint8_t> sample_bank() {
    return bank({{120, asnd(mp3(3), 2.5f, 0.5f), 2.5f, 0.5f},
                 {121, asnd(cipher(2000, 7), 1.0f), 1.0f, 0.0f},
                 {0, {}, 0.0f, 0.0f},
                 {123, asnd(mp3(5), 1.25f), 1.25f, 0.0f},
                 {124, std::vector<uint8_t>(64, 0x11), 0.0f, 0.0f}});
}

/// ABIX / BIDX: one bank list per language slot (0 = no bank at that number).
/// @p brokenLanguage (>= 0): that slot's list points outside the chunk.
inline std::vector<uint8_t> bank_index(const std::vector<std::vector<uint32_t>>& languages, int brokenLanguage = -1) {
    Pf p("ABIX", "BIDX", 0);
    const size_t langs = p.array_ptr(uint32_t(languages.size()));
    p.point(langs, p.b.size());
    std::vector<size_t> lists;
    for (const auto& l : languages) lists.push_back(p.array_ptr(uint32_t(l.size())));
    for (size_t li = 0; li < languages.size(); ++li) {
        const auto& banks = languages[li];
        if (banks.empty()) continue;
        if (static_cast<int>(li) == brokenLanguage) {
            p.set_rel(lists[li], 1 << 24);
            continue;
        }
        p.point(lists[li], p.b.size());
        std::vector<size_t> ptrs;
        for (size_t i = 0; i < banks.size(); ++i) { ptrs.push_back(p.b.size()); p.zeros(8); }
        for (size_t i = 0; i < banks.size(); ++i) {
            if (!banks[i]) continue;
            const int64_t rel = int64_t(p.b.size()) - int64_t(ptrs[i]);
            for (int k = 0; k < 8; ++k) p.b[ptrs[i] + size_t(k)] = uint8_t(uint64_t(rel) >> (8 * k));
            p.u16(uint16_t(0x100 + (banks[i] - 1) % 0xFF00));
            p.u16(uint16_t(0x100 + (banks[i] - 1) / 0xFF00));
        }
    }
    return p.finish();
}

/// The index the tests use: 8 language slots as the game's has. English names banks
/// 0, 1 and 3 (files 6100, 6101, 6103), French 0 and 2 (7100, 7102), the rest none.
inline std::vector<uint8_t> sample_bank_index() {
    return bank_index({{6100, 6101, 0, 6103}, {}, {7100, 0, 7102}, {}, {}, {}, {}, {}});
}

// ------------------------------------------- the sound script and its template --

// The template: the real field names of ScriptFileDataV33 and what it points to, cut
// down to what the readers under test follow. 32-bit pointers (ptr 4, array_ptr 8).
inline json scriptTemplate() {
    json t;
    t["chunks"]["AMSP"]["33"] = "ScriptFileDataV33";
    auto& T = t["types"];
    T["ScriptFileDataV33"]["fields"] = json::array({field("musicCue", "qword"), ptrTo("audioSettings", "AudioSettingsDataV31"),
                                                    arrayOf("handler", "array_ptr", "HandlerDataV31"),
                                                    arrayOf("metaSound", "array_ptr", "MetaSoundDataV31"),
                                                    arrayOf("scriptRef", "array_ptr", "ScriptRefDataV31"),
                                                    arrayOf("triggerKey", "array_ptr", "TriggerKeyDataV31"),
                                                    arrayOf("property", "array_ptr", "PropertyDataV31"),
                                                    field("flags", "dword"), field("volume", "float")});          // 60
    T["HandlerDataV31"]["fields"] = json::array({field("name", "qword"), field("flags", "dword"), scalars("byteCode", "byte")});  // 20
    T["MetaSoundDataV31"]["fields"] = json::array({field("category", "qword"), field("name", "qword"),
                                                   arrayOf("fileName", "array_ptr", "FileNameDataV31"),
                                                   field("fadeInTime", "float"), field("fadeOutTime", "float"),
                                                   field("flags", "dword"), field("loopCount", "dword"),
                                                   embed("pitch", "DynamicParamDataV31"), embed("volume", "DynamicParamDataV31"),
                                                   embed("playLength", "RangeDataV31"), field("fileIterateMode", "byte"),
                                                   field("loopMode", "byte"), field("playbackMode", "byte")});   // 78
    T["DynamicParamDataV31"]["fields"] = json::array({ptrTo("envelopeData", "EnvelopeDataV31"),
                                                      ptrTo("randomParamData", "RandomParamDataV31"),
                                                      field("value", "float"), field("type", "byte")});           // 13
    T["RandomParamDataV31"]["fields"] = json::array({embed("time", "RangeDataV31"), embed("value", "RangeDataV31")});  // 18
    T["RangeDataV31"]["fields"] = json::array({field("max", "float"), field("min", "float"), field("min", "byte")});   // 9
    T["EnvelopeDataV31"]["fields"] = json::array({field("inputOffset", "float"), field("inputScale", "float"),
                                                  field("inputType", "byte"), field("outputOffset", "float"),
                                                  field("outputScale", "float"),
                                                  arrayOf("envelopePoint", "array_ptr", "EnvelopePointDataV31")});  // 25
    T["EnvelopePointDataV31"]["fields"] = json::array({field("offset", "float"), field("value", "float")});       // 8
    T["FileNameDataV31"]["fields"] = json::array({field("condition", "qword"), field("language", "qword"),
                                                  field("volume", "float"), field("weight", "float"),
                                                  field("fileName", "filename")});                                // 28
    T["ScriptRefDataV31"]["fields"] = json::array({field("name", "qword"), field("fileName", "filename")});       // 12
    T["TriggerKeyDataV31"]["fields"] = json::array({field("name", "qword"),
                                                    arrayOf("triggerMarker", "array_ptr", "TriggerMarkerDataV31")});  // 16
    T["TriggerMarkerDataV31"]["fields"] = json::array({field("cue", "qword"), field("end", "qword"), field("time", "float"),
                                                       field("type", "byte")});                                   // 21
    T["PropertyDataV31"]["fields"] = json::array({field("name", "qword"), field("tokenValue", "qword"),
                                                  field("floatValue", "float")});                                 // 20
    T["AudioSettingsDataV31"]["fields"] = json::array({field("distanceScale", "float"),
                                                       arrayOf("musicPlaylist", "array_ptr", "MusicPlaylistDataV31"),
                                                       arrayOf("musicCondition", "array_ptr", "MusicConditionDataV31")});  // 20
    T["MusicPlaylistDataV31"]["fields"] = json::array({field("category", "qword"), field("name", "qword"),
                                                       field("primaryPlaylistId", "qword"), field("secondaryPlaylistId", "qword"),
                                                       arrayOf("fileName", "array_ptr", "FileNameDataV31"),
                                                       field("fadeInTime", "float"), field("fadeOutTime", "float"),
                                                       field("flags", "dword"), embed("volume", "DynamicParamDataV31"),
                                                       field("fileIterateMode", "byte")});                        // 66
    T["MusicConditionDataV31"]["fields"] = json::array({field("name", "qword")});                                 // 8
    return t;
}

namespace detail {

constexpr size_t kSound = 78, kFile = 28, kHandler = 20, kRef = 12, kTrigger = 16, kMarker = 21, kProperty = 20;

struct File {
    uint32_t id;
    float weight, volume;
    const char* language;
    const char* condition;
};

inline void files(Payload& p, size_t arrayField, const std::vector<File>& list) {
    if (list.empty()) return;
    const size_t at = p.alloc(kFile * list.size());
    p.arr(arrayField, uint32_t(list.size()), at);
    for (size_t i = 0; i < list.size(); ++i) {
        const size_t e = at + i * kFile;
        p.u64(e, list[i].condition ? tok(list[i].condition) : 0);
        p.u64(e + 8, list[i].language ? tok(list[i].language) : 0);
        p.f32(e + 16, list[i].volume);
        p.f32(e + 20, list[i].weight);
        p.file(e + 24, list[i].id);
    }
}

/// A DynamicParamData at @p at: a value, a random range or an envelope of two points.
inline void value_param(Payload& p, size_t at, float value) {
    p.f32(at + 8, value);
    p.u8(at + 12, 0);
}
inline void random_param(Payload& p, size_t at, float lo, float hi) {
    const size_t r = p.alloc(18);
    p.f32(r + 9, hi);       // value.max
    p.f32(r + 13, lo);      // value.min
    p.ptr(at + 4, r);
    p.u8(at + 12, 1);
}
inline void envelope_param(Payload& p, size_t at, float first, float second) {
    const size_t e = p.alloc(25);
    p.f32(e + 4, 1.0f);     // inputScale
    p.f32(e + 13, 1.0f);    // outputScale
    const size_t pts = p.alloc(16);
    p.f32(pts, 0.0f); p.f32(pts + 4, first);
    p.f32(pts + 8, 1.0f); p.f32(pts + 12, second);
    p.arr(e + 17, 2, pts);
    p.ptr(at, e);
    p.u8(at + 12, 2);
}

} // namespace detail

/// The script the tests use (AMSP v33, 32-bit pointers).
///   sounds     death (voicegut; files 101, 102; volume random 0.35..1; pitch 1)
///              fidget (voicegut; file 103 with weight 0.5, volume 0.8, language "en",
///                      condition "wet"; volume 0.2; pitch random 0.9..1.15; 3 loops; flags 0x818)
///              ambient (amb; no file; volume an envelope 0.25 .. 0.75)
///   triggers   idle: hdeath at 0.5 s, fidget at 1.25 s (type 2, end "stop");  run: (none)
///   handlers   hdeath (flags 1; its code holds the token "death"), hnone (3 bytes)
///   references subcombat -> file 9235
///   properties sizelg = 1.25, armortype = "flesh"
///   root       musicCue "boss", flags 5, volume 0.7
/// @p withSettings adds the global audio settings: distanceScale 2 and one playlist,
/// battle (music; files 201, 202; volume 0.6; fade 1.5 s in, 2 s out).
inline std::vector<uint8_t> sample_script(bool withSettings = false) {
    using namespace detail;
    Payload p;
    const size_t root = p.alloc(60);
    p.u64(root, tok("boss"));
    p.u32(root + 52, 5);
    p.f32(root + 56, 0.7f);

    // handlers
    const size_t handlers = p.alloc(kHandler * 2);
    p.arr(root + 12, 2, handlers);
    {
        std::vector<uint8_t> code = {0x03, 0x01, 0, 0, 0, 0, 0x04, 0x02};
        const uint64_t death = tok("death");
        for (int k = 0; k < 8; ++k) code.push_back(uint8_t(death >> (8 * k)));
        code.push_back(0x12);
        code.push_back(0x00);
        p.u64(handlers, tok("hdeath"));
        p.u32(handlers + 8, 1);
        const size_t at = p.bytes(code);
        p.arr(handlers + 12, uint32_t(code.size()), at);
        p.u64(handlers + kHandler, tok("hnone"));
        const size_t at2 = p.bytes({1, 2, 3});
        p.arr(handlers + kHandler + 12, 3, at2);
    }

    // sounds
    const size_t sounds = p.alloc(kSound * 3);
    p.arr(root + 20, 3, sounds);
    {
        const size_t s = sounds;
        p.u64(s, tok("voicegut"));
        p.u64(s + 8, tok("death"));
        files(p, s + 16, {{101, 1.0f, 1.0f, nullptr, nullptr}, {102, 1.0f, 1.0f, nullptr, nullptr}});
        p.u32(s + 32, 0x18);
        p.u32(s + 36, 1);
        value_param(p, s + 40, 1.0f);
        random_param(p, s + 53, 0.35f, 1.0f);
    }
    {
        const size_t s = sounds + kSound;
        p.u64(s, tok("voicegut"));
        p.u64(s + 8, tok("fidget"));
        files(p, s + 16, {{103, 0.5f, 0.8f, "en", "wet"}});
        p.f32(s + 24, 0.1f);
        p.f32(s + 28, 0.25f);
        p.u32(s + 32, 0x818);
        p.u32(s + 36, 3);
        random_param(p, s + 40, 0.9f, 1.15f);
        value_param(p, s + 53, 0.2f);
        p.u8(s + 75, 2);    // fileIterateMode
        p.u8(s + 76, 1);    // loopMode
    }
    {
        const size_t s = sounds + kSound * 2;
        p.u64(s, tok("amb"));
        p.u64(s + 8, tok("ambient"));
        p.u32(s + 36, 1);
        value_param(p, s + 40, 1.0f);
        envelope_param(p, s + 53, 0.25f, 0.75f);
    }

    // script references
    const size_t refs = p.alloc(kRef);
    p.arr(root + 28, 1, refs);
    p.u64(refs, tok("subcombat"));
    p.file(refs + 8, 9235);

    // triggers
    const size_t triggers = p.alloc(kTrigger * 2);
    p.arr(root + 36, 2, triggers);
    {
        p.u64(triggers, tok("idle"));
        const size_t marks = p.alloc(kMarker * 2);
        p.arr(triggers + 8, 2, marks);
        p.u64(marks, tok("hdeath"));
        p.f32(marks + 16, 0.5f);
        p.u64(marks + kMarker, tok("fidget"));
        p.u64(marks + kMarker + 8, tok("stop"));
        p.f32(marks + kMarker + 16, 1.25f);
        p.u8(marks + kMarker + 20, 2);
        p.u64(triggers + kTrigger, tok("run"));
    }

    // properties
    const size_t props = p.alloc(kProperty * 2);
    p.arr(root + 44, 2, props);
    p.u64(props, tok("sizelg"));
    p.f32(props + 16, 1.25f);
    p.u64(props + kProperty, tok("armortype"));
    p.u64(props + kProperty + 8, tok("flesh"));

    if (withSettings) {
        const size_t settings = p.alloc(20);
        p.ptr(root + 8, settings);
        p.f32(settings, 2.0f);
        const size_t lists = p.alloc(66);
        p.arr(settings + 4, 1, lists);
        p.u64(lists, tok("music"));
        p.u64(lists + 8, tok("battle"));
        files(p, lists + 32, {{201, 1.0f, 1.0f, nullptr, nullptr}, {202, 2.0f, 0.5f, nullptr, nullptr}});
        p.f32(lists + 40, 1.5f);
        p.f32(lists + 44, 2.0f);
        value_param(p, lists + 52, 0.6f);
        p.u8(lists + 65, 1);
    }
    return make_packfile("AMSP", {{"AMSP", 33, p.b}});
}

} // namespace audio_fixture
