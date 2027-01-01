/// @file
/// @brief Playing a cinematic's keys (castlemist/extract/cinematic_play.h).

#include "castlemist/extract/cinematic_play.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <span>

namespace castlemist::extract {
namespace {

constexpr uint8_t kFilterMix = 7;   // the property of a colour filter that says how it mixes; 0: laid over
constexpr double kRad = 3.14159265358979323846 / 180.0;

template <class Key>
void sort_keys(std::vector<Key>& keys) {
    std::erase_if(keys, [](const Key& k) { return !std::isfinite(k.time); });
    std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.time < b.time; });
}

float clean(float v) { return std::isfinite(v) ? v : 0.0f; }

CineCurve curve_of(const std::map<int, const CinematicTrackView*>& tracks, int type) {
    CineCurve c;
    c.rest = cinematic_track_default(type);
    const auto it = tracks.find(type);
    if (it == tracks.end()) return c;
    c.keys = it->second->curveKey;
    std::erase_if(c.keys, [](const CinematicCurveKey& k) {
        return !std::isfinite(k.value) || !std::isfinite(k.inTangent) || !std::isfinite(k.outTangent);
    });
    sort_keys(c.keys);
    return c;
}

/// The first track of each type, by its v33 to v36 number.
std::map<int, const CinematicTrackView*> tracks_of(const CinematicGroupView& g, int version) {
    std::map<int, const CinematicTrackView*> out;
    for (const CinematicTrackView& t : g.track) {
        const int type = cinematic_track_type(version, t.type);
        if (type >= 0) out.emplace(type, &t);
    }
    return out;
}

std::array<CineCurve, 3> three(const std::map<int, const CinematicTrackView*>& t, int a, int b, int c) {
    return {curve_of(t, a), curve_of(t, b), curve_of(t, c)};
}

std::vector<CinePlayClip> clips_of(const CinematicTrackView& t, const CineCurve& speed) {
    std::vector<CinematicTrigger> keys = t.triggerKey;
    sort_keys(keys);
    std::vector<CinePlayClip> out;
    for (const CinematicTrigger& k : keys) {
        CinePlayClip c;
        c.time = k.time;
        // The client ends a name of only the length nibble ("") the same as none.
        c.clip = (k.token1 & 0x0FFFFFFFFFFFFFFFull) == 0 ? 0 : k.token1;
        if (k.flags[0]) c.blendIn = std::max(0.0f, clean(k.value[0]));
        c.once = k.flags[2] != 0;
        if (!c.once) c.limit = std::max(0.0f, clean(k.value[2]));
        c.start = clean(k.value[3]);
        // Keep in step: begin where the clip before is now.
        if (k.flags[1] && !out.empty()) c.start = out.back().start + speed.area(out.back().time, c.time);
        out.push_back(c);
    }
    return out;
}

} // namespace

int cinematic_track_type(int version, uint8_t type) {
    // v9 numbers 12 and up one lower (the reader's note on cinematic_channel); up to v31 the
    // text and camera flags sit one lower, 39 and 48 for 40 and 49. No file of v10 to v14 is known.
    if (version < 9 || (version > 9 && version < 15) || version > 36) return -1;
    if (version == 9 && type >= 12) return type + 1;
    if (version <= 31 && type >= 39) return type + 1;
    return type;
}

float cinematic_track_default(int type) {
    static constexpr float kRest[] = {
        1,  0,   1,   0,   0,   .25f, 0,  255, 255, 255, 0, 0, 1, 75,  1,   50,  100, 127, 127, 127,
        0,  1,   100, 0,   0,   0,    0,  0,   0,   0,   1, 1, 1, 1,   0,   1,   0,   255, 255, 255,
        0,  0,   0,   0,   1,   1,    0,  0,   1,   0,   1, 1000, 500, 0, 0, 0,  0,   1,   0};
    return type >= 0 && type < static_cast<int>(std::size(kRest)) ? kRest[type] : 0.0f;
}

int cinematic_file_property(int version) {
    if (version >= 32 && version <= 36) return 38;
    if (version >= 29 && version <= 31) return 37;
    if (version == 25) return 32;
    if (version >= 15 && version <= 18) return 29;
    return version == 9 ? 27 : -1;
}

int cinematic_animation_property(int version) {
    // Always the one before the model file: a file of clips without a mesh in 196 of the 200 actors of v33 to
    // v36 that name one, and in the one of v17.
    const int model = cinematic_file_property(version);
    return model < 0 ? -1 : model - 1;
}

int cinematic_space_property(int version) {
    if (version >= 32 && version <= 36) return 44;
    if (version == 31) return 43;
    if (version == 29 || version == 30) return 42;
    if (version == 25) return 37;
    if (version >= 15 && version <= 18) return 33;
    return version == 9 ? 31 : -1;
}

namespace {
/// The property that says whose body the game puts there. Settled on every scene: v33 has it on 5 of
/// 5 bodies, v35 and v36 on 103 of 103. No older file has one.
int cinematic_player_property(int version) { return version == 33 ? 51 : version == 35 || version == 36 ? 52 : -1; }

/// A bare character the game swaps for yours, or for one of your race.
bool bare_body(uint32_t file, uint64_t who) {
    constexpr uint32_t kBodies[] = {42871, 42876, 43680, 44689, 45790, 45797, 46708, 46722};
    if (std::find(std::begin(kBodies), std::end(kBodies), file) == std::end(kBodies)) return false;
    const std::string name = cinematic_name(who);
    return name == "playerlocal" || name == "playerlocalh" || name == "playerref" || name == "species";
}
} // namespace

double CineCurve::at(double time) const {
    const double v = keys.empty() ? rest : cinematic_curve_at(keys, time);
    return std::isfinite(v) ? v : rest;
}

double CineCurve::area(double from, double to) const {
    if (!(to > from) || !std::isfinite(from) || !std::isfinite(to)) return 0.0;
    if (keys.empty()) return rest * (to - from);
    double sum = 0.0;
    if (from < keys.front().time) sum += keys.front().value * (std::min<double>(to, keys.front().time) - from);
    if (to > keys.back().time) sum += keys.back().value * (to - std::max<double>(from, keys.back().time));
    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        const auto &a = keys[i], &b = keys[i + 1];
        const double dt = double(b.time) - a.time;
        const double lo = std::max<double>(from, a.time), hi = std::min<double>(to, b.time);
        if (!(dt > 0.0) || !(hi > lo)) continue;
        const double c3 = 2.0 * a.value - 2.0 * b.value + a.outTangent + a.inTangent;
        const double c2 = 3.0 * b.value - 3.0 * a.value - 2.0 * a.outTangent - a.inTangent;
        auto whole = [&](double t) {
            const double u = (t - a.time) / dt;
            return dt * u * (a.value + u * (a.outTangent / 2.0 + u * (c2 / 3.0 + u * c3 / 4.0)));
        };
        sum += whole(hi) - whole(lo);
    }
    return std::isfinite(sum) ? sum : rest * (to - from);
}

CineCameraPose CinePlayCamera::at(double time) const {
    CineCameraPose p;
    for (size_t k = 0; k < 3; ++k) p.pos[k] = static_cast<float>(pos[k].at(time));
    // Rz(yaw) Ry(pitch) Rx(roll) on forward (1, 0, 0) and up (0, 0, -1).
    const double y = yaw.at(time) * kRad, t = pitch.at(time) * kRad, r = roll.at(time) * kRad;
    const double cy = std::cos(y), sy = std::sin(y), ct = std::cos(t), st = std::sin(t), cr = std::cos(r), sr = std::sin(r);
    p.forward = {float(cy * ct), float(sy * ct), float(-st)};
    const double ux = -cr * st, uy = sr, uz = -cr * ct;
    p.up = {float(cy * ux - sy * uy), float(sy * ux + cy * uy), float(uz)};
    p.fovY = static_cast<float>(std::clamp(fov.at(time), 1.0, 170.0) * kRad);
    return p;
}

float CinePlayActor::opacity_at(double time) const {
    return static_cast<float>(std::clamp(opacity.at(time) / 100.0, 0.0, 1.0));
}

bool CinePlayActor::visible(double time) const {
    if (!shown.empty() && cinematic_flag_at(shown, time) == 0.0f) return false;
    return opacity_at(time) > 0.004f && std::fabs(size.at(time)) > 1e-6;
}

std::array<float, 16> CinePlayActor::matrix(double time) const {
    // T(pos) S(size) Rz(yaw) Rx(pitch) Ry(-roll). A screen layer's tracks are right, up and
    // depth: x, -z and y of the scene, seen along +Y.
    const double y = yaw.at(time) * kRad, p = pitch.at(time) * kRad, r = -roll.at(time) * kRad, s = size.at(time);
    const double cy = std::cos(y), sy = std::sin(y), cp = std::cos(p), sp = std::sin(p), cr = std::cos(r), sr = std::sin(r);
    // Rows of Rx(p) Ry(r), then turned by yaw.
    const double b[3][3] = {{cr, 0, sr}, {sp * sr, cp, -sp * cr}, {-cp * sr, sp, cp * cr}};
    double t[3] = {pos[0].at(time), pos[1].at(time), pos[2].at(time)};
    if (screen) {
        const double up = t[1];
        t[1] = t[2];
        t[2] = -up;
    }
    std::array<float, 16> m{};
    for (int c = 0; c < 3; ++c) {
        m[c * 4 + 0] = float(s * (cy * b[0][c] - sy * b[1][c]));
        m[c * 4 + 1] = float(s * (sy * b[0][c] + cy * b[1][c]));
        m[c * 4 + 2] = float(s * b[2][c]);
        m[12 + c] = float(t[c]);
    }
    m[15] = 1.0f;
    for (float& v : m)
        if (!std::isfinite(v)) v = 0.0f;
    return m;
}

CineClipAt CinePlayActor::clip_at(double time) const {
    CineClipAt out;
    const auto next = std::upper_bound(clips.begin(), clips.end(), time,
                                       [](double t, const CinePlayClip& c) { return t < c.time; });
    if (next == clips.begin()) return out;
    out.command = static_cast<int>(next - clips.begin()) - 1;
    const CinePlayClip& c = clips[static_cast<size_t>(out.command)];
    out.time = c.start + speed.area(c.time, c.limit > 0.0 ? std::min(time, c.time + c.limit) : time);
    if (out.command > 0 && c.blendIn > 0.0 && time - c.time < c.blendIn) {
        const CinePlayClip& b = clips[static_cast<size_t>(out.command) - 1];
        out.weight = static_cast<float>((time - c.time) / c.blendIn);
        out.before = b.start + speed.area(b.time, b.limit > 0.0 ? std::min(time, b.time + b.limit) : time);
    }
    return out;
}

std::array<float, 3> CinePlayLight::at(double time) const {
    const double s = std::clamp(strength.at(time) / 100.0, 0.0, 10.0);
    std::array<float, 3> out{};
    for (size_t k = 0; k < 3; ++k) out[k] = static_cast<float>(std::clamp(rgb[k].at(time), 0.0, 255.0) / 255.0 * s);
    return out;
}

std::array<float, 4> CinePlayFilter::at(double time) const {
    std::array<float, 4> out{};
    for (size_t k = 0; k < 3; ++k) out[k] = static_cast<float>(std::clamp(rgb[k].at(time), 0.0, 255.0) / 255.0);
    if (shown.empty() || cinematic_flag_at(shown, time) != 0.0f) out[3] = static_cast<float>(std::clamp(amount.at(time) / 100.0, 0.0, 1.0));
    return out;
}

std::array<float, 4> CinematicPlay::filter_at(double time) const {
    std::array<float, 4> all{};
    for (const CinePlayFilter& f : filters) {
        if (f.special) continue;
        const std::array<float, 4> c = f.at(time);
        const float a = c[3] + all[3] * (1 - c[3]);   // laid over what the ones before made
        if (!(a > 0)) continue;
        for (size_t k = 0; k < 3; ++k) all[k] = (c[k] * c[3] + all[k] * all[3] * (1 - c[3])) / a;
        all[3] = a;
    }
    return all;
}

std::array<float, 4> CinematicPlay::fade_at(double time) const { return covered ? std::array<float, 4>{} : filter_at(time); }

bool CinematicPlay::adjusts_light(double time) const {
    return std::none_of(effects.begin(), effects.end(), [&](const CinePlayScreenEffect& e) {
        return (e.shown.empty() || cinematic_flag_at(e.shown, time) != 0.0f) && cinematic_flag_at(e.adjusts, time) == 0.0f;
    });
}

int CinematicPlay::camera_at(double time) const {
    if (cameras.empty()) return -1;
    if (cuts.empty()) return 0;  // one camera; where a scene has more and no cut list, its first
    const auto next = std::upper_bound(cuts.begin(), cuts.end(), time,
                                       [](double t, const CineCut& c) { return t < c.time; });
    const CineCut& c = next == cuts.begin() ? cuts.front() : *std::prev(next);
    return c.camera >= 0 ? c.camera : 0;
}

bool CinematicPlay::in_map() const {
    if (!cameras.empty() && !map.empty()) return true;
    bool screen = false;
    for (const CinePlayActor& a : actors) {
        if (!a.screen) return true;
        screen = true;
    }
    return !screen;
}

CinematicPlay make_cinematic_play(const CinematicView& view, int sequence) {
    CinematicPlay out;
    if (!view.ok || sequence < 0 || static_cast<size_t>(sequence) >= view.sequence.size()) {
        out.why = "There is no scene to play.";
        return out;
    }
    const CinematicSequenceView& s = view.sequence[static_cast<size_t>(sequence)];
    out.sequence = sequence;
    out.map = s.map;
    out.environmentMap = s.environmentMap;
    double last = std::isfinite(s.length) ? std::max(0.0f, s.length) : 0.0;
    const int fileProp = cinematic_file_property(view.version), animProp = cinematic_animation_property(view.version),
              spaceProp = cinematic_space_property(view.version),
              playerProp = cinematic_player_property(view.version);
    std::map<uint64_t, int> cameraOf;
    std::vector<std::pair<double, uint64_t>> cuts;
    for (size_t gi = 0; gi < s.trackGroup.size(); ++gi) {
        const CinematicGroupView& g = s.trackGroup[gi];
        const auto t = tracks_of(g, view.version);
        switch (g.kind) {
        case CinematicGroupKind::Camera: {
            CinePlayCamera c;
            c.group = static_cast<int>(gi);
            c.name = g.name;
            c.pos = three(t, 24, 25, 26);
            c.pitch = curve_of(t, 27);
            c.roll = curve_of(t, 28);
            c.yaw = curve_of(t, 29);
            c.fov = curve_of(t, 13);
            if (const auto f = t.find(49); f != t.end())
                for (const CinematicFlagKey& k : f->second->flagKey) c.follows = c.follows || k.value != 0.0f;
            cameraOf.emplace(g.name, static_cast<int>(out.cameras.size()));
            out.cameras.push_back(std::move(c));
            break;
        }
        case CinematicGroupKind::CameraCuts:
            if (const auto c = t.find(6); c != t.end())
                for (const CinematicTrigger& k : c->second->triggerKey)
                    if (std::isfinite(k.time)) cuts.emplace_back(k.time, k.token1);
            break;
        case CinematicGroupKind::Model: {
            CinePlayActor a;
            a.group = static_cast<int>(gi);
            a.name = g.name;
            uint64_t who = 0;
            for (const CinematicProperty& p : g.prop) {
                if (p.type == fileProp && p.fileId) a.fileId = p.fileId;
                if (p.type == animProp && p.fileId) a.animFileId = p.fileId;
                if (p.type == playerProp) who = p.value;
                if (p.type == spaceProp) a.screen = p.value == 1;
            }
            if (bare_body(a.fileId, who)) a.fileId = 0;
            a.pos = three(t, 24, 25, 26);
            a.pitch = curve_of(t, 27);
            a.roll = curve_of(t, 28);
            a.yaw = curve_of(t, 29);
            a.size = curve_of(t, 30);
            a.opacity = curve_of(t, 22);
            a.speed = curve_of(t, 2);
            if (const auto f = t.find(0); f != t.end()) {
                a.shown = f->second->flagKey;
                std::erase_if(a.shown, [](const CinematicFlagKey& k) { return !std::isfinite(k.value); });
                sort_keys(a.shown);
            }
            if (const auto c = t.find(3); c != t.end()) a.clips = clips_of(*c->second, a.speed);
            out.actors.push_back(std::move(a));
            break;
        }
        case CinematicGroupKind::DirectionalLight:
        case CinematicGroupKind::AmbientLight: {
            CinePlayLight l;
            l.group = static_cast<int>(gi);
            l.ambient = g.kind == CinematicGroupKind::AmbientLight;
            l.rgb = three(t, 9, 8, 7);
            l.strength = curve_of(t, 15);
            out.lights.push_back(std::move(l));
            break;
        }
        case CinematicGroupKind::ColourFilter: {
            CinePlayFilter f;
            f.group = static_cast<int>(gi);
            for (const CinematicProperty& p : g.prop) f.special = f.special || (p.type == kFilterMix && p.value != 0);
            f.rgb = three(t, 9, 8, 7);
            f.amount = curve_of(t, 22);
            if (const auto k = t.find(0); k != t.end()) {
                f.shown = k->second->flagKey;
                std::erase_if(f.shown, [](const CinematicFlagKey& x) { return !std::isfinite(x.value); });
                sort_keys(f.shown);
            }
            out.filters.push_back(std::move(f));
            break;
        }
        case CinematicGroupKind::ScreenEffect: {
            CinePlayScreenEffect e;
            e.group = static_cast<int>(gi);
            for (const auto& [type, keys] : {std::pair{0, &e.shown}, {58, &e.adjusts}}) {
                const auto k = t.find(type);
                if (k == t.end()) continue;
                *keys = k->second->flagKey;
                std::erase_if(*keys, [](const CinematicFlagKey& x) { return !std::isfinite(x.value); });
                sort_keys(*keys);
            }
            out.effects.push_back(std::move(e));
            break;
        }
        case CinematicGroupKind::Image: ++out.images; break;
        case CinematicGroupKind::Video: ++out.videos; break;
        default: break;
        }
        for (const CinematicTrackView& k : g.track) {
            for (const auto& x : k.curveKey) if (std::isfinite(x.time)) last = std::max<double>(last, s.length > 0 ? 0 : x.time);
            for (const auto& x : k.flagKey) if (std::isfinite(x.time)) last = std::max<double>(last, s.length > 0 ? 0 : x.time);
        }
    }
    std::stable_sort(cuts.begin(), cuts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [time, name] : cuts) {
        const auto it = cameraOf.find(name);
        out.cuts.push_back({time, it == cameraOf.end() ? -1 : it->second});
    }
    constexpr double kLongest = 24.0 * 3600.0;  // a damaged length still gives a bar that can be dragged
    out.length = std::clamp(last, 0.0, kLongest);
    if (out.cameras.empty() && out.actors.empty()) {
        out.why = out.videos ? "This scene is a movie: it has no camera and no models to show in 3D."
                             : "This scene has no camera and no models to show in 3D.";
        return out;
    }
    if (!(out.length > 0.0)) {
        out.why = "This scene has no length.";
        return out;
    }
    constexpr int kSteps = 200;
    int all = 0;
    for (int i = 0; i <= kSteps && !out.filters.empty(); ++i) all += out.filter_at(out.length * i / kSteps)[3] > 0.95f;
    out.covered = all * 2 > kSteps;
    out.ok = true;
    return out;
}

int cinematic_camera_sequence(const CinematicView& view) {
    const auto has = [&](int i) {
        const auto& g = view.sequence[static_cast<size_t>(i)].trackGroup;
        return std::any_of(g.begin(), g.end(), [](const CinematicGroupView& x) { return x.kind == CinematicGroupKind::Camera; });
    };
    if (view.startIndex >= 0 && static_cast<size_t>(view.startIndex) < view.sequence.size() && has(view.startIndex)) return view.startIndex;
    for (size_t i = 0; i < view.sequence.size(); ++i)
        if (has(static_cast<int>(i))) return static_cast<int>(i);
    return -1;
}

std::string cinematic_map_codename(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"/\\");
    std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    if (const size_t dot = name.find(L'.'); dot != std::wstring::npos) name.resize(dot);
    std::string out;
    for (wchar_t c : name) {
        if (c < 0x21 || c > 0x7e) return {};
        out += static_cast<char>(c >= L'A' && c <= L'Z' ? c + 32 : c);
    }
    return out;
}

} // namespace castlemist::extract
