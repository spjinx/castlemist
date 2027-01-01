/// @file
/// @brief The echo part of the audio settings (castlemist/extract/echo_settings.h).
#include "castlemist/extract/echo_settings.h"

#include "castlemist/native/gw2model.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace castlemist::extract {

namespace cm = castlemist::model;
using castlemist::audio::ReverbNumbers;

namespace {

EchoCurve curve_of(float value, int type, bool envelope, const cm::SoundEnvelope& e) {
    EchoCurve c;
    c.value = std::isfinite(value) ? value : 0.0f;
    if (type != 2 || !envelope || e.points.empty()) return c;
    if (!std::isfinite(e.inputOffset) || !std::isfinite(e.inputScale) || !(e.inputScale > 0)) return c;
    c.envelope = true;
    c.offset = e.inputOffset;
    c.scale = e.inputScale;
    c.outOffset = std::isfinite(e.outputOffset) ? e.outputOffset : 0.0f;
    c.outScale = std::isfinite(e.outputScale) ? e.outputScale : 1.0f;
    for (const auto& [o, v] : e.points)
        if (std::isfinite(o) && std::isfinite(v)) c.points.emplace_back(o, v);
    std::stable_sort(c.points.begin(), c.points.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (c.points.empty()) c.envelope = false;
    return c;
}

std::string seconds_text(float s) {
    char b[24];
    std::snprintf(b, sizeof b, s < 0.995f ? "%.2g s" : "%.1f s", static_cast<double>(s));
    return b;
}

template <class T>
const T* by_name(const std::vector<T>& list, uint64_t name) {
    const auto it = std::find_if(list.begin(), list.end(), [&](const T& x) { return x.name == name; });
    return name && it != list.end() ? &*it : nullptr;
}

} // namespace

float EchoCurve::at(float metres) const {
    float v = value;
    if (envelope) {
        const float t = std::clamp(std::isfinite(metres) ? (metres - offset) / scale : 1.0f, 0.0f, 1.0f);
        v = points.back().second;
        if (t <= points.front().first) v = points.front().second;
        else
            for (size_t i = 1; i < points.size(); ++i) {
                const auto& [x0, y0] = points[i - 1];
                const auto& [x1, y1] = points[i];
                if (t > x1) continue;
                v = x1 > x0 ? y0 + (y1 - y0) * (t - x0) / (x1 - x0) : y1;
                break;
            }
        v = outOffset + outScale * v;
    }
    return std::clamp(v, 0.0f, 1.0f);
}

bool EchoCurve::any() const {
    if (!envelope) return value > 0;
    return std::any_of(points.begin(), points.end(), [&](const auto& p) { return outOffset + outScale * p.second > 0; });
}

EchoCurve echo_curve(const ScriptParam& p) {
    cm::SoundEnvelope e;
    e.inputOffset = p.env.inputOffset;
    e.inputScale = p.env.inputScale;
    e.outputOffset = p.env.outputOffset;
    e.outputScale = p.env.outputScale;
    e.points = p.env.points;
    return curve_of(p.value, p.type, p.envelope, e);
}

EchoCurve echo_curve(const cm::SoundParam& p) { return curve_of(p.value, p.type, p.hasEnvelope, p.envelope); }

const EchoRoom* EchoSettings::room(uint64_t name) const { return by_name(rooms, name); }
const EchoMaterial* EchoSettings::material(uint64_t name) const { return by_name(materials, name); }
const EchoCategory* EchoSettings::category(uint64_t name) const { return by_name(categories, name); }

float EchoSettings::send(uint64_t category_name, const EchoCurve& own, float metres) const {
    const EchoCategory* c = category(category_name);
    if (!c) return 0;
    const EchoCurve& curve = own.any() ? own : c->curve;
    return std::clamp(curve.at(metres) * castlemist::audio::mb_gain(c->room), 0.0f, 1.0f);
}

EchoSettings read_echo_settings(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl) {
    EchoSettings out;
    try {
        const auto s = cm::Extractor(bytes, tpl).parseAudioSettings();
        if (!s.present) return out;
        out.ok = !s.reverbs.empty();
        for (const auto& r : s.reverbs) {
            EchoRoom room;
            room.name = r.name;
            room.label = script_token_label(r.name);
            room.title = echo_room_title(room.label);
            room.numbers = r.numbers;
            out.rooms.push_back(std::move(room));
        }
        for (const auto& m : s.materials) {
            EchoMaterial x;
            x.name = m.name;
            x.label = script_token_label(m.name);
            x.title = script_ground(x.label).name;
            x.low = m.absorptionLF;
            x.middle = m.absorptionMF;
            x.high = m.absorptionHF;
            x.occlusion = m.occlusion;
            out.materials.push_back(std::move(x));
        }
        for (const auto& b : s.busses)
            out.busses.push_back({script_token_label(b.name), script_token_label(b.output), b.compressorThreshold, b.compressorAttack,
                                  b.compressorRelease, b.compressorGainMakeup, b.normalizeThreshold});
        for (const auto& c : s.categories)
            out.categories.push_back({c.name, script_token_label(c.name), c.reverbRoom,
                                      echo_curve(c.reverb)});
    } catch (const std::exception&) {
        out = {};
    }
    return out;
}

std::string echo_room_title(const std::string& label) {
    static const std::pair<const char*, const char*> kTitles[] = {
        {"dome", "Dome"}, {"cavea", "Cave"}, {"citya", "City"}, {"swamp", "Swamp"}, {"nayos", "Nayos"},
        {"canyon", "Canyon"}, {"foresta", "Forest"}, {"default", "Default"}, {"underwtr", "Under water"},
        {"outdoors", "Outdoors"}, {"cinematics", "Cutscene"}};
    for (const auto& [word, title] : kTitles)
        if (label == word) return title;
    return label.empty() ? std::string("(no name)") : label;
}

std::string echo_words(const ReverbNumbers& numbers) {
    const ReverbNumbers n = castlemist::audio::clamp_reverb(numbers);
    std::string s = "rings for " + seconds_text(n.decayTime);
    const float level = n.room + std::max(n.reverb, n.reflections);
    s += level <= -900 ? ", quiet" : level >= -250 ? ", loud" : ", not too loud";
    // How much of the high part is left: at once, and as it rings.
    if (n.roomHF <= -800 || n.decayHFRatio <= 0.35f) s += ", dull";
    else if (n.roomHF > -400 && n.decayHFRatio >= 0.8f) s += ", clear";
    else s += ", soft";
    if (n.reflectionsDelay >= 0.02f) s += ", first echo after " + seconds_text(n.reflectionsDelay);
    return s;
}

EchoCurve sound_echo_curve(const ScriptSound& sound) {
    for (const ScriptCurve& c : sound.curves)
        if (c.name == "reverb") return echo_curve(c.param);
    return {};
}

float echo_listen_distance(const EchoSettings& settings, const ScriptSound& sound) {
    EchoCurve c = sound_echo_curve(sound);
    if (!c.any())
        if (const EchoCategory* k = settings.category(sound.category)) c = k->curve;
    return c.envelope ? std::max(0.0f, c.offset) + c.scale * 0.5f : 0.0f;
}

} // namespace castlemist::extract
