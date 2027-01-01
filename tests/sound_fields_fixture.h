/// @file
/// @brief Hand-built sound scripts (AMSP) with every field of a sound, for the tests of
///        the 2026-12-22 readers: three struct templates with the real field names of
///        three ages of the format, and a writer that places a value by field name.
///        Nothing is copied from game data.
///
/// The three ages, each with its own struct names so a test proves the reader went by
/// the file's version:
///   33  the format of today (MetaSoundDataV31 and what it points to)
///   16  before channelMax / the channel fades (17), highPass (22), lfe (26),
///       replayDelay (28), the envelope's named inputs (30)
///   6   before offsetBone (7), volumeB (7), doppler (14), reverb (15); the
///       attenuation still has its cone
///
/// Shared by test_extract_sound_fields.cpp, test_exportgltf_sound_bone.cpp and
/// test_ui_shell_sound_fields.cpp.

#pragma once

#include "anim_view_fixture.h"

#include "castlemist/native/gw2model.hpp"

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace sound_fixture {

namespace cm = castlemist::model;
using anim_fixture::arrayOf;
using anim_fixture::embed;
using anim_fixture::field;
using anim_fixture::make_packfile;
using anim_fixture::Payload;
using anim_fixture::ptrTo;
using anim_fixture::scalars;
using cm::json;

inline uint64_t tok(const char* name) { return cm::tokenizeBoneName(name); }

/// The struct template for AMSP version @p version (33, 16 or 6), 32-bit pointers.
inline json soundTemplate(int version) {
    const std::string v = version >= 33 ? "V31" : "V" + std::to_string(version);
    auto n = [&](const char* base) { return std::string(base) + v; };
    auto emb = [&](const char* name, const char* base) { return embed(name, n(base).c_str()); };
    json t;
    t["chunks"]["AMSP"][std::to_string(version)] = "ScriptFileDataV" + std::to_string(version);
    auto& T = t["types"];
    T["ScriptFileDataV" + std::to_string(version)]["fields"] =
        json::array({field("musicCue", "qword"), arrayOf("handler", "array_ptr", n("HandlerData").c_str()),
                     arrayOf("metaSound", "array_ptr", n("MetaSoundData").c_str()),
                     arrayOf("scriptRef", "array_ptr", n("ScriptRefData").c_str()),
                     arrayOf("triggerKey", "array_ptr", n("TriggerKeyData").c_str()),
                     arrayOf("property", "array_ptr", n("PropertyData").c_str()), field("flags", "dword"),
                     field("volume", "float")});
    T[n("HandlerData")]["fields"] = json::array({field("name", "qword"), field("flags", "dword"), scalars("byteCode", "byte")});
    T[n("ScriptRefData")]["fields"] = json::array({field("name", "qword"), field("fileName", "filename")});
    T[n("TriggerKeyData")]["fields"] =
        json::array({field("name", "qword"), arrayOf("triggerMarker", "array_ptr", n("TriggerMarkerData").c_str())});
    T[n("TriggerMarkerData")]["fields"] =
        json::array({field("cue", "qword"), field("end", "qword"), field("time", "float"), field("type", "byte")});
    T[n("PropertyData")]["fields"] = json::array({field("name", "qword"), field("tokenValue", "qword"), field("floatValue", "float")});
    T[n("RangeData")]["fields"] = json::array({field("max", "float"), field("min", "float"), field("min", "byte")});
    T[n("RandomParamData")]["fields"] = json::array({emb("time", "RangeData"), emb("value", "RangeData")});
    T[n("EnvelopePointData")]["fields"] = json::array({field("offset", "float"), field("value", "float")});
    T[n("DynamicParamData")]["fields"] =
        json::array({ptrTo("envelopeData", n("EnvelopeData").c_str()), ptrTo("randomParamData", n("RandomParamData").c_str()),
                     field("value", "float"), field("type", "byte")});
    T[n("FileNameData")]["fields"] = json::array({field("condition", "qword"), field("language", "qword"), field("volume", "float"),
                                                  field("weight", "float"), field("fileName", "filename"), field("audioType", "byte")});

    json env = json::array();
    if (version >= 30) {
        env = json::array({field("inputOffset", "float"), field("inputOffsetProperty", "qword"), field("inputParameter", "qword"),
                           field("inputScale", "float"), field("inputScaleProperty", "qword"), field("inputType", "byte"),
                           field("outputOffset", "float"), field("outputOffsetProperty", "qword"), field("outputScale", "float"),
                           field("outputScaleProperty", "qword")});
        env.push_back(arrayOf("envelopePoint", "array_ptr", n("EnvelopePointData").c_str()));
    } else {
        env.push_back(arrayOf("envelopePoint", "array_ptr", n("EnvelopePointData").c_str()));
        env.push_back(field("offsetType", "byte"));
        env.push_back(field("offsetParameter", "qword"));
    }
    T[n("EnvelopeData")]["fields"] = env;

    json att = json::array();
    if (version < 14) {
        att.push_back(field("coneInsideAngle", "float"));
        att.push_back(field("coneOutsideAngle", "float"));
        att.push_back(field("coneOutsideVolume", "float"));
    } else {
        att.push_back(field("doppler", "float"));
    }
    att.push_back(emb("lowPass", "DynamicParamData"));
    if (version >= 22) att.push_back(emb("highPass", "DynamicParamData"));
    att.push_back(emb("pan3D", "DynamicParamData"));
    if (version >= 15) att.push_back(emb("reverb", "DynamicParamData"));
    att.push_back(emb("spread3D", "DynamicParamData"));
    att.push_back(emb("volumeA", "DynamicParamData"));
    if (version >= 7) att.push_back(emb("volumeB", "DynamicParamData"));
    if (version >= 26) att.push_back(emb("lfe", "DynamicParamData"));
    T[n("AttenuationData")]["fields"] = att;

    json ms = json::array({field("category", "qword"), field("endCue", "qword"), field("name", "qword")});
    if (version >= 7) ms.push_back(field("offsetBone", "qword"));
    ms.push_back(field("playlistId", "qword"));
    ms.push_back(scalars("dsp", "dword"));
    ms.push_back(ptrTo("attenuation", n("AttenuationData").c_str()));
    ms.push_back(arrayOf("fileName", "array_ptr", n("FileNameData").c_str()));
    if (version >= 17) {
        ms.push_back(field("channelFadeIn", "float"));
        ms.push_back(field("channelFadeOut", "float"));
    }
    for (const char* f : {"endCueOffset", "fadeInTime", "fadeOutTime"}) ms.push_back(field(f, "float"));
    if (version >= 31) ms.push_back(field("modelScaleSizeFactor", "float"));
    ms.push_back(field("positionOffset", "float3"));
    if (version >= 17) ms.push_back(field("channelMax", "dword"));
    ms.push_back(field("flags", "dword"));
    ms.push_back(field("loopCount", "dword"));
    for (const char* f : {"depth", "pan", "pitch", "pitchMS", "volume", "volumeMS"}) ms.push_back(emb(f, "DynamicParamData"));
    for (const char* f : {"initialDelay", "playLength", "positionOffsetAngle", "positionRange", "repeatCount", "repeatTime"})
        ms.push_back(emb(f, "RangeData"));
    if (version >= 28) ms.push_back(emb("replayDelay", "RangeData"));
    ms.push_back(emb("startTimeOffset", "RangeData"));
    for (const char* f : {"channelMode", "channelPriority", "fileIterateMode", "loopMode", "musicPriority", "playbackMode",
                          "positionMode", "repeatTimeFrom"})
        ms.push_back(field(f, "byte"));
    T[n("MetaSoundData")]["fields"] = ms;
    return t;
}

/// Sizes and offsets off a template, as the reader computes them (ptr 4, array_ptr 8).
struct Layout {
    json tpl;
    explicit Layout(json t) : tpl(std::move(t)) {}

    int scalar(const std::string& k) const {
        if (k == "byte") return 1;
        if (k == "dword" || k == "float" || k == "ptr" || k == "filename") return 4;
        if (k == "qword" || k == "array_ptr") return 8;
        if (k == "float3") return 12;
        throw std::runtime_error("fixture: kind " + k);
    }
    int size(const json& f) const {
        const std::string k = f.value("kind", std::string());
        return k == "struct" ? size_of(f.value("type", std::string())) : scalar(k);
    }
    int size_of(const std::string& type) const {
        int total = 0;
        for (const auto& f : tpl["types"][type]["fields"]) total += size(f);
        return total;
    }
    /// The offset of field @p path ("volume.randomParamData", "playLength.min#2": the
    /// second field of that name) in @p type; @p typeOut receives the field's own type
    /// (an embedded struct's, a pointer's target, an array's element).
    size_t off(std::string type, const std::string& path, std::string* typeOut = nullptr) const {
        size_t at = 0, from = 0;
        for (;;) {
            const size_t dot = path.find('.', from);
            std::string name = path.substr(from, dot == std::string::npos ? std::string::npos : dot - from);
            int nth = 0;
            if (const size_t h = name.find('#'); h != std::string::npos) {
                nth = std::stoi(name.substr(h + 1)) - 1;
                name.resize(h);
            }
            bool found = false;
            for (const auto& f : tpl["types"].at(type)["fields"]) {
                if (f.value("name", std::string()) == name && nth-- == 0) {
                    found = true;
                    const std::string k = f.value("kind", std::string());
                    if (k == "struct") type = f.value("type", std::string());
                    else if (k == "ptr") type = f["target"].value("struct", std::string());
                    else if (k == "array_ptr" && f["element"].is_object()) type = f["element"].value("struct", std::string());
                    else type.clear();
                    break;
                }
                at += static_cast<size_t>(size(f));
            }
            if (!found) throw std::runtime_error("fixture: no field " + path + " in " + type);
            if (dot == std::string::npos) break;
            from = dot + 1;
        }
        if (typeOut) *typeOut = type;
        return at;
    }
    bool has(const std::string& type, const std::string& name) const {
        for (const auto& f : tpl["types"].at(type)["fields"])
            if (f.value("name", std::string()) == name) return true;
        return false;
    }
};

/// Writes one script of AMSP version @p version.
struct Script {
    int version;
    Layout L;
    Payload p;
    std::string rootT, soundT, paramT, rangeT, attT, envT, randT, fileT;
    size_t root = 0, sounds = 0;
    size_t soundSize = 0;

    explicit Script(int v, uint32_t soundCount = 1) : version(v), L(soundTemplate(v)) {
        rootT = "ScriptFileDataV" + std::to_string(v);
        L.off(rootT, "metaSound", &soundT);
        L.off(soundT, "volume", &paramT);
        L.off(soundT, "playLength", &rangeT);
        L.off(soundT, "attenuation", &attT);
        L.off(paramT, "envelopeData", &envT);
        L.off(paramT, "randomParamData", &randT);
        L.off(soundT, "fileName", &fileT);
        soundSize = static_cast<size_t>(L.size_of(soundT));
        root = p.alloc(static_cast<size_t>(L.size_of(rootT)));
        p.f32(root + L.off(rootT, "volume"), 1.0f);
        sounds = p.alloc(soundSize * soundCount);
        p.arr(root + L.off(rootT, "metaSound"), soundCount, sounds);
        for (uint32_t i = 0; i < soundCount; ++i) p.u32(sound(i) + L.off(soundT, "loopCount"), 1);
    }
    size_t sound(uint32_t i = 0) const { return sounds + soundSize * i; }
    bool has(const char* f) const { return L.has(soundT, f); }

    // ---- a sound's fields by name ----
    void u8(uint32_t s, const char* f, uint8_t v) { p.u8(sound(s) + L.off(soundT, f), v); }
    void u32(uint32_t s, const char* f, uint32_t v) { p.u32(sound(s) + L.off(soundT, f), v); }
    void f32(uint32_t s, const char* f, float v) { p.f32(sound(s) + L.off(soundT, f), v); }
    void token(uint32_t s, const char* f, const char* name) { p.u64(sound(s) + L.off(soundT, f), tok(name)); }

    void range_at(size_t at, float lo, float hi, uint8_t bias) {
        p.f32(at + L.off(rangeT, "max"), hi);
        p.f32(at + L.off(rangeT, "min"), lo);
        p.u8(at + L.off(rangeT, "min#2"), bias);
    }
    void range(uint32_t s, const char* f, float lo, float hi, uint8_t bias) { range_at(sound(s) + L.off(soundT, f), lo, hi, bias); }

    // ---- a DynamicParamData at `at` ----
    void value_at(size_t at, float v) {
        p.f32(at + L.off(paramT, "value"), v);
        p.u8(at + L.off(paramT, "type"), 0);
    }
    void random_at(size_t at, float lo, float hi, uint8_t bias, float tLo, float tHi, uint8_t tBias) {
        const size_t r = p.alloc(static_cast<size_t>(L.size_of(randT)));
        range_at(r + L.off(randT, "value"), lo, hi, bias);
        range_at(r + L.off(randT, "time"), tLo, tHi, tBias);
        p.ptr(at + L.off(paramT, "randomParamData"), r);
        p.u8(at + L.off(paramT, "type"), 1);
    }
    /// An envelope of @p points (offset, value) with input type @p type, driven by the
    /// named value @p input (may be null), over an input scale of @p scale.
    void envelope_at(size_t at, uint8_t type, const char* input, float scale, const std::vector<std::pair<float, float>>& points) {
        const size_t e = p.alloc(static_cast<size_t>(L.size_of(envT)));
        if (L.has(envT, "inputType")) {
            p.u8(e + L.off(envT, "inputType"), type);
            p.f32(e + L.off(envT, "inputScale"), scale);
            p.f32(e + L.off(envT, "outputScale"), 1.0f);
            if (input) p.u64(e + L.off(envT, "inputParameter"), tok(input));
        } else {
            p.u8(e + L.off(envT, "offsetType"), type);
            if (input) p.u64(e + L.off(envT, "offsetParameter"), tok(input));
        }
        if (!points.empty()) {
            const size_t pts = p.alloc(8 * points.size());
            for (size_t i = 0; i < points.size(); ++i) {
                p.f32(pts + 8 * i, points[i].first);
                p.f32(pts + 8 * i + 4, points[i].second);
            }
            p.arr(e + L.off(envT, "envelopePoint"), static_cast<uint32_t>(points.size()), pts);
        }
        p.ptr(at + L.off(paramT, "envelopeData"), e);
        p.u8(at + L.off(paramT, "type"), 2);
    }
    size_t param(uint32_t s, const char* f) const { return sound(s) + L.off(soundT, f); }

    /// Gives sound @p s an attenuation block; @return where it is.
    size_t attenuation(uint32_t s) {
        const size_t a = p.alloc(static_cast<size_t>(L.size_of(attT)));
        p.ptr(sound(s) + L.off(soundT, "attenuation"), a);
        return a;
    }
    size_t curve(size_t att, const char* f) const { return att + L.off(attT, f); }
    bool has_curve(const char* f) const { return L.has(attT, f); }

    void files(uint32_t s, const std::vector<uint32_t>& ids) {
        const size_t fs = static_cast<size_t>(L.size_of(fileT));
        const size_t at = p.alloc(fs * ids.size());
        p.arr(sound(s) + L.off(soundT, "fileName"), static_cast<uint32_t>(ids.size()), at);
        for (size_t i = 0; i < ids.size(); ++i) {
            p.f32(at + fs * i + L.off(fileT, "volume"), 1.0f);
            p.f32(at + fs * i + L.off(fileT, "weight"), 1.0f);
            p.file(at + fs * i + L.off(fileT, "fileName"), ids[i]);
        }
    }

    struct Handler {
        const char* name;
        std::vector<uint8_t> code;
    };
    void handlers(const std::vector<Handler>& list) {
        std::string ht;
        const size_t field = root + L.off(rootT, "handler", &ht);
        const size_t hs = static_cast<size_t>(L.size_of(ht));
        const size_t at = p.alloc(hs * list.size());
        p.arr(field, static_cast<uint32_t>(list.size()), at);
        for (size_t i = 0; i < list.size(); ++i) {
            p.u64(at + hs * i + L.off(ht, "name"), tok(list[i].name));
            if (list[i].code.empty()) continue;
            const size_t c = p.bytes(list[i].code);
            p.arr(at + hs * i + L.off(ht, "byteCode"), static_cast<uint32_t>(list[i].code.size()), c);
        }
    }
    struct Property {
        const char* name;
        const char* token;   ///< may be null
        float number;
    };
    /// References to other scripts: the reference's name and the file it names.
    void refs(const std::vector<std::pair<const char*, uint32_t>>& list) {
        std::string rt;
        const size_t field = root + L.off(rootT, "scriptRef", &rt);
        const size_t rs = static_cast<size_t>(L.size_of(rt));
        const size_t at = p.alloc(rs * list.size());
        p.arr(field, static_cast<uint32_t>(list.size()), at);
        for (size_t i = 0; i < list.size(); ++i) {
            p.u64(at + rs * i + L.off(rt, "name"), tok(list[i].first));
            if (list[i].second) p.file(at + rs * i + L.off(rt, "fileName"), list[i].second);
        }
    }
    void properties(const std::vector<Property>& list) {
        std::string pt;
        const size_t field = root + L.off(rootT, "property", &pt);
        const size_t ps = static_cast<size_t>(L.size_of(pt));
        const size_t at = p.alloc(ps * list.size());
        p.arr(field, static_cast<uint32_t>(list.size()), at);
        for (size_t i = 0; i < list.size(); ++i) {
            p.u64(at + ps * i + L.off(pt, "name"), tok(list[i].name));
            if (list[i].token) p.u64(at + ps * i + L.off(pt, "tokenValue"), tok(list[i].token));
            p.f32(at + ps * i + L.off(pt, "floatValue"), list[i].number);
        }
    }

    std::vector<uint8_t> finish() const { return make_packfile("AMSP", {{"AMSP", static_cast<uint16_t>(version), p.b}}); }
};

/// The script most tests read (version @p version): one sound, "bark", with every field
/// its version has set to a value of its own.
///   bone "mouth"; position mode 2, offset (1, 2, 3), angle -45 .. 45 bias 2, range 40 .. 60 bias 3
///   channel priority 3, mode 1, max 2, fades 0.25 / 0.75; loop mode 1, count 4
///   start offset 0.5 .. 2 bias 4; play length 3 .. 5 bias 1; replay delay 0.1 .. 0.2 bias 3;
///   initial delay 1 .. 2 bias 2; repeat count 2 .. 5 bias 1; repeat time 6 .. 10 bias 4; from 1
///   volume random 0.45 .. 0.7 bias 1, time 2 .. 3 bias 2; pitch random 0.6 .. 0.75; pan 0.5
///   attenuation: doppler 1; lowPass 0.33; highPass random 0.1 .. 0.2 time 4 .. 8 bias 3;
///   pan3D an envelope by "timeofday" (input type 4); reverb 0.2; spread3D 0.3;
///   volumeA an envelope over target distance (type 1, scale 125, three points); volumeB 1; lfe 0.4
///   files 81284, 81285
inline std::vector<uint8_t> full_script(int version = 33) {
    Script s(version);
    s.token(0, "name", "bark");
    s.token(0, "category", "voicegut");
    if (s.has("offsetBone")) s.token(0, "offsetBone", "mouth");
    s.u8(0, "positionMode", 2);
    {
        const size_t at = s.sound(0) + s.L.off(s.soundT, "positionOffset");
        s.p.f32(at, 1.0f);
        s.p.f32(at + 4, 2.0f);
        s.p.f32(at + 8, 3.0f);
    }
    s.range(0, "positionOffsetAngle", -45.0f, 45.0f, 2);
    s.range(0, "positionRange", 40.0f, 60.0f, 3);
    s.u8(0, "channelPriority", 3);
    s.u8(0, "channelMode", 1);
    if (s.has("channelMax")) {
        s.u32(0, "channelMax", 2);
        s.f32(0, "channelFadeIn", 0.25f);
        s.f32(0, "channelFadeOut", 0.75f);
    }
    s.u8(0, "loopMode", 1);
    s.u32(0, "loopCount", 4);
    s.u32(0, "flags", 0x4000);
    s.f32(0, "fadeInTime", 0.1f);
    s.f32(0, "fadeOutTime", 0.5f);
    s.range(0, "startTimeOffset", 0.5f, 2.0f, 4);
    s.range(0, "playLength", 3.0f, 5.0f, 1);
    if (s.has("replayDelay")) s.range(0, "replayDelay", 0.1f, 0.2f, 3);
    s.range(0, "initialDelay", 1.0f, 2.0f, 2);
    s.range(0, "repeatCount", 2.0f, 5.0f, 1);
    s.range(0, "repeatTime", 6.0f, 10.0f, 4);
    s.u8(0, "repeatTimeFrom", 1);
    s.random_at(s.param(0, "volume"), 0.45f, 0.7f, 1, 2.0f, 3.0f, 2);
    s.random_at(s.param(0, "pitch"), 0.6f, 0.75f, 0, 0.0f, 0.0f, 0);
    s.value_at(s.param(0, "pan"), 0.5f);
    const size_t a = s.attenuation(0);
    if (s.has_curve("doppler")) s.p.f32(s.curve(a, "doppler"), 1.0f);
    if (s.has_curve("coneInsideAngle")) {
        s.p.f32(s.curve(a, "coneInsideAngle"), 30.0f);
        s.p.f32(s.curve(a, "coneOutsideAngle"), 90.0f);
        s.p.f32(s.curve(a, "coneOutsideVolume"), 0.25f);
    }
    s.value_at(s.curve(a, "lowPass"), 0.33f);
    if (s.has_curve("highPass")) s.random_at(s.curve(a, "highPass"), 0.1f, 0.2f, 0, 4.0f, 8.0f, 3);
    s.envelope_at(s.curve(a, "pan3D"), 4, "timeofday", 1.0f, {{0.0f, 0.0f}, {1.0f, 1.0f}});
    if (s.has_curve("reverb")) s.value_at(s.curve(a, "reverb"), 0.2f);
    s.value_at(s.curve(a, "spread3D"), 0.3f);
    s.envelope_at(s.curve(a, "volumeA"), 1, nullptr, 125.0f, {{0.0f, 1.0f}, {0.5f, 0.4f}, {1.0f, 0.0f}});
    if (s.has_curve("volumeB")) s.value_at(s.curve(a, "volumeB"), 1.0f);
    if (s.has_curve("lfe")) s.value_at(s.curve(a, "lfe"), 0.4f);
    s.files(0, {81284, 81285});
    return s.finish();
}

} // namespace sound_fixture
