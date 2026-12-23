/// @file
/// @brief The cinematic viewer's rows, ruler and strips (castlemist/ui/shell_cinematic.h):
///        pure functions of the scene, tested headless.

#include "castlemist/ui/shell_cinematic.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "castlemist/extract/audio_view.h"

namespace castlemist::ui::shell {
namespace {

namespace ex = castlemist::extract;

const char kDot[] = " \xC2\xB7 ";   // " · "
const char kDash[] = " \xE2\x80\x93 "; // " – "

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

std::string count(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string hex(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "#%llx", static_cast<unsigned long long>(v));
    return b;
}

std::string value_label(float v) {
    if (std::fabs(v) >= 1000.0f || (v != 0.0f && std::fabs(v) < 0.01f)) return fmt("%.3g", v);
    std::string s = fmt("%.2f", v);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

} // namespace

// ---------------------------------------------------------------- labels --

std::string cine_seconds_label(float s) {
    if (!std::isfinite(s)) return "?";
    if (std::fabs(s) < 60.0f) return fmt("%.1f s", s);
    const int m = static_cast<int>(s / 60.0f);
    char b[48];
    std::snprintf(b, sizeof b, "%d:%04.1f", m, static_cast<double>(s - 60.0f * static_cast<float>(m)));
    return b;
}

std::string cine_name(uint64_t token) {
    if (!token) return {};
    if (ex::script_token_is_name(token)) return ex::cinematic_name(token);
    return hex(token);
}

std::string cine_sequence_label(const ex::CinematicView& v, int i) {
    if (i < 0 || static_cast<size_t>(i) >= v.sequence.size()) return {};
    const auto& s = v.sequence[static_cast<size_t>(i)];
    std::string name = cine_name(s.name);
    if (name.empty()) name = "sequence " + std::to_string(i + 1);
    std::string out = name + " (" + cine_seconds_label(s.length) + ")";
    if (i == v.startIndex) out += std::string(kDot) + "start";
    return out;
}

std::string cine_sequence_summary(const ex::CinematicView& v, int i) {
    if (i < 0 || static_cast<size_t>(i) >= v.sequence.size()) return {};
    const auto& s = v.sequence[static_cast<size_t>(i)];
    return fmt("%.2f s", s.length) + kDot + count(s.trackGroup.size(), "track group", "track groups") + kDot +
           "scene version " + std::to_string(v.version);
}

std::string cine_kind_label(const ex::CinematicGroupView& g) {
    if (g.kind == ex::CinematicGroupKind::Unknown) return "unknown (" + std::to_string(g.type) + ")";
    return ex::cscn_group_label(g.kind);
}

int cine_kind_tone(ex::CinematicGroupKind k) {
    using enum ex::CinematicGroupKind;
    switch (k) {
    case Text: return 1;
    case Image: return 2;
    case Model: return 3;
    case Camera: case CameraCuts: case Framing: return 4;
    case AmbientLight: case DirectionalLight: return 5;
    case Audio: case Volume: return 6;
    case ScreenEffect: case ColourFilter: return 7;
    case Script: return 8;
    case Video: return 9;
    default: return 0;
    }
}

// ------------------------------------------------------------- timeline --

const ex::CinematicGroupView* cine_group(const ex::CinematicView& v, int sequence, int group) {
    if (group < 0) return v.trackGroup ? &*v.trackGroup : nullptr;
    if (sequence < 0 || static_cast<size_t>(sequence) >= v.sequence.size()) return nullptr;
    const auto& s = v.sequence[static_cast<size_t>(sequence)];
    return static_cast<size_t>(group) < s.trackGroup.size() ? &s.trackGroup[static_cast<size_t>(group)] : nullptr;
}

CineSpan cine_sequence_span(const ex::CinematicView& v, int sequence) {
    CineSpan span{0.0f, 0.0f};
    auto group = [&](const ex::CinematicGroupView& g) {
        for (const auto& t : g.track) {
            for (const auto& k : t.curveKey) span.from = std::min(span.from, k.time), span.to = std::max(span.to, k.time);
            for (const auto& k : t.flagKey) span.from = std::min(span.from, k.time), span.to = std::max(span.to, k.time);
            for (const auto& k : t.triggerKey) span.from = std::min(span.from, k.time), span.to = std::max(span.to, k.time);
        }
    };
    if (sequence >= 0 && static_cast<size_t>(sequence) < v.sequence.size()) {
        const auto& s = v.sequence[static_cast<size_t>(sequence)];
        span.to = std::max(span.to, s.length);
        for (const auto& g : s.trackGroup) group(g);
    }
    if (v.trackGroup) group(*v.trackGroup);
    if (span.to - span.from < 0.5f) span.to = span.from + 1.0f;
    return span;
}

std::vector<CineTick> cine_ruler(float from, float to, float widthPx) {
    std::vector<CineTick> out;
    if (!(to > from) || !(widthPx > 1.0f)) return out;
    const float per = widthPx / (to - from);  // px a second
    static const float kSteps[] = {0.01f, 0.02f, 0.05f, 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 15.0f, 30.0f, 60.0f, 120.0f, 300.0f, 600.0f};
    float step = kSteps[std::size(kSteps) - 1];
    for (float s : kSteps)
        if (s * per >= 56.0f) {
            step = s;
            break;
        }
    const float minor = step / 5.0f * per >= 10.0f ? step / 5.0f : 0.0f;
    const float sub = minor > 0.0f ? minor : step;
    const long first = static_cast<long>(std::ceil(from / sub - 1e-4f));
    const long last = static_cast<long>(std::floor(to / sub + 1e-4f));
    for (long i = first; i <= last && out.size() < 2000; ++i) {
        const float t = static_cast<float>(i) * sub;
        CineTick tick;
        tick.time = t;
        tick.x = (t - from) / (to - from);
        const float ratio = t / step;
        if (std::fabs(ratio - std::round(ratio)) < 1e-3f) {
            if (step >= 1.0f) tick.label = fmt("%.0f", t) + "s";
            else if (step >= 0.1f) tick.label = fmt("%.1f", t) + "s";
            else tick.label = fmt("%.2f", t) + "s";
            if (tick.label == "-0s") tick.label = "0s";
        }
        out.push_back(std::move(tick));
    }
    return out;
}

std::vector<CineGroupRow> cine_group_rows(const ex::CinematicView& v, int sequence, const std::string& filter) {
    std::vector<CineGroupRow> out;
    const std::string want = lower(filter);
    auto add = [&](const ex::CinematicGroupView& g, int index) {
        CineGroupRow r;
        r.group = index;
        r.kind = cine_kind_label(g);
        r.tone = cine_kind_tone(g.kind);
        r.name = cine_name(g.name);
        r.unknown = g.kind == ex::CinematicGroupKind::Unknown;
        r.tracks = g.track.size();
        for (const auto& t : g.track) {
            r.curves += t.curveKey.size();
            r.flags += t.flagKey.size();
            r.triggers += t.triggerKey.size();
        }
        if (!want.empty() && lower(r.name).find(want) == std::string::npos && lower(r.kind).find(want) == std::string::npos)
            return;
        r.tip = count(r.tracks, "track", "tracks") + kDot + count(r.curves, "curve key", "curve keys") + kDot +
                count(r.flags, "flag key", "flag keys") + kDot + count(r.triggers, "trigger", "triggers");
        out.push_back(std::move(r));
    };
    if (sequence >= 0 && static_cast<size_t>(sequence) < v.sequence.size()) {
        const auto& s = v.sequence[static_cast<size_t>(sequence)];
        for (size_t i = 0; i < s.trackGroup.size(); ++i) add(s.trackGroup[i], static_cast<int>(i));
    }
    if (v.trackGroup) add(*v.trackGroup, -1);
    return out;
}

// --------------------------------------------------------------- painter --

uint32_t CineStrip::at(int x, int y) const {
    if (x < 0 || y < 0 || x >= width || y >= height) return 0;
    const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
    return (uint32_t(rgba[i + 3]) << 24) | (uint32_t(rgba[i]) << 16) | (uint32_t(rgba[i + 1]) << 8) | rgba[i + 2];
}

namespace {

/// Straight-alpha RGBA, blended "over" with a coverage in 0..1.
class Canvas {
public:
    Canvas(int w, int h) {
        s.width = std::max(0, w);
        s.height = std::max(0, h);
        s.rgba.assign(static_cast<size_t>(s.width) * static_cast<size_t>(s.height) * 4, 0);
    }
    void blend(int x, int y, uint32_t argb, float cover) {
        if (x < 0 || y < 0 || x >= s.width || y >= s.height || cover <= 0.0f) return;
        uint8_t* p = &s.rgba[(static_cast<size_t>(y) * static_cast<size_t>(s.width) + static_cast<size_t>(x)) * 4];
        const float a = static_cast<float>(argb >> 24) / 255.0f * std::min(1.0f, cover);
        const float da = p[3] / 255.0f;
        const float oa = a + da * (1.0f - a);
        if (oa <= 0.0f) return;
        const float src[3] = {float((argb >> 16) & 0xFF), float((argb >> 8) & 0xFF), float(argb & 0xFF)};
        for (int c = 0; c < 3; ++c) p[c] = static_cast<uint8_t>(std::lround((src[c] * a + p[c] * da * (1.0f - a)) / oa));
        p[3] = static_cast<uint8_t>(std::lround(oa * 255.0f));
    }
    void rect(float x0, float y0, float x1, float y1, uint32_t argb) {
        for (int y = std::max(0, int(std::floor(y0))); y < std::min(s.height, int(std::ceil(y1))); ++y)
            for (int x = std::max(0, int(std::floor(x0))); x < std::min(s.width, int(std::ceil(x1))); ++x) {
                const float cx = std::min(x1, float(x + 1)) - std::max(x0, float(x));
                const float cy = std::min(y1, float(y + 1)) - std::max(y0, float(y));
                blend(x, y, argb, std::max(0.0f, cx) * std::max(0.0f, cy));
            }
    }
    void disc(float cx, float cy, float r, uint32_t argb) {
        for (int y = int(std::floor(cy - r - 1)); y <= int(std::ceil(cy + r + 1)); ++y)
            for (int x = int(std::floor(cx - r - 1)); x <= int(std::ceil(cx + r + 1)); ++x) {
                const float d = std::hypot(x + 0.5f - cx, y + 0.5f - cy);
                blend(x, y, argb, std::clamp(r + 0.5f - d, 0.0f, 1.0f));
            }
    }
    void diamond(float cx, float cy, float r, uint32_t argb) {
        for (int y = int(std::floor(cy - r - 1)); y <= int(std::ceil(cy + r + 1)); ++y)
            for (int x = int(std::floor(cx - r - 1)); x <= int(std::ceil(cx + r + 1)); ++x) {
                const float d = std::fabs(x + 0.5f - cx) + std::fabs(y + 0.5f - cy);
                blend(x, y, argb, std::clamp(r + 0.5f - d, 0.0f, 1.0f));
            }
    }
    CineStrip s;
};

float x_of(float t, float from, float to, int width) {
    return (t - from) / (to - from) * static_cast<float>(std::max(1, width - 1)) + 0.5f;
}

} // namespace

CineStrip cine_paint_group(const ex::CinematicGroupView& g, float from, float to, float length, int width, int height,
                           const CinePalette& pal) {
    Canvas c(width, height);
    if (width <= 0 || height <= 0 || !(to > from)) return std::move(c.s);
    const float mid = height / 2.0f;
    // The sequence's own span, behind everything.
    const float l0 = std::max(0.0f, x_of(0.0f, from, to, width) - 0.5f);
    const float l1 = std::min(float(width), x_of(length, from, to, width) + 0.5f);
    if (l1 > l0) c.rect(l0, 0, l1, float(height), pal.window);
    c.rect(0, mid - 0.5f, float(width), mid + 0.5f, pal.baseline);
    auto visible = [&](float t) { return t >= from - (to - from) * 0.02f && t <= to + (to - from) * 0.02f; };
    const float bar = std::max(4.0f, height * 0.32f);
    for (const auto& t : g.track)
        for (const auto& k : t.flagKey)
            if (visible(k.time)) {
                const float x = x_of(k.time, from, to, width);
                c.rect(x - 1.0f, mid - bar, x + 1.0f, mid + bar, pal.flag);
            }
    // The dots over the bars: a curve key and a flag key often share a time.
    for (const auto& t : g.track)
        for (const auto& k : t.curveKey)
            if (visible(k.time)) c.disc(x_of(k.time, from, to, width), mid, 2.6f, pal.curve);
    for (const auto& t : g.track)
        for (const auto& k : t.triggerKey)
            if (visible(k.time)) c.diamond(x_of(k.time, from, to, width), mid, 4.5f, pal.trigger);
    return std::move(c.s);
}

CineStrip cine_paint_track(const ex::CinematicTrackView& t, float from, float to, int width, int height,
                           const CinePalette& pal) {
    Canvas c(width, height);
    if (width <= 0 || height <= 0 || !(to > from)) return std::move(c.s);
    const float top = 4.0f, bottom = height - 10.0f;  // the triggers sit below the plot
    c.rect(0, bottom + 0.5f, float(width), bottom + 1.5f, pal.baseline);

    // The curve, sampled per column. Its range covers the keys and the samples.
    if (!t.curveKey.empty()) {
        std::vector<ex::CinematicCurveKey> keys = t.curveKey;
        std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
        std::vector<double> vs(static_cast<size_t>(width));
        double lo = keys.front().value, hi = lo;
        for (const auto& k : keys) {
            lo = std::min(lo, double(k.value));
            hi = std::max(hi, double(k.value));
        }
        for (int x = 0; x < width; ++x) {
            const float time = from + (to - from) * (x + 0.5f) / width;
            // Provisional. No client frame distinguishes the two tangent units yet.
            vs[static_cast<size_t>(x)] = ex::cinematic_curve_at(keys, time, ex::CinematicTangents::PerSecond);
            lo = std::min(lo, vs[static_cast<size_t>(x)]);
            hi = std::max(hi, vs[static_cast<size_t>(x)]);
        }
        auto y_of = [&](double v) {
            const double y = hi - lo < 1e-6 ? 0.5 : (v - lo) / (hi - lo);
            return bottom - static_cast<float>(y) * (bottom - top);
        };
        float prev = y_of(vs[0]);
        for (int x = 0; x < width; ++x) {
            const float y = y_of(vs[static_cast<size_t>(x)]);
            c.rect(float(x), std::min(prev, y) - 0.75f, float(x + 1), std::max(prev, y) + 0.75f, pal.curve);
            prev = y;
        }
        for (const auto& k : keys)
            if (k.time >= from && k.time <= to) c.disc(x_of(k.time, from, to, width), y_of(k.value), 2.8f, 0xFFFFFFFF);
    }
    // The flag keys as a step line over the same height, 0 at the bottom.
    if (!t.flagKey.empty()) {
        std::vector<ex::CinematicFlagKey> keys = t.flagKey;
        std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.time < b.time; });
        float lo = 0.0f, hi = 1.0f;
        for (const auto& k : keys) lo = std::min(lo, k.value), hi = std::max(hi, k.value);
        auto y_of = [&](float v) { return bottom - (v - lo) / (hi - lo) * (bottom - top); };
        float x0 = 0.0f, y = y_of(ex::cinematic_flag_at(keys, from));
        for (size_t i = 0; i < keys.size(); ++i) {
            if (keys[i].time <= from) continue;
            if (keys[i].time > to) break;
            const float x = x_of(keys[i].time, from, to, width);
            const float ny = y_of(keys[i].value);
            c.rect(x0, y - 0.75f, x, y + 0.75f, pal.flag);
            c.rect(x - 0.75f, std::min(y, ny), x + 0.75f, std::max(y, ny) + 0.01f, pal.flag);
            x0 = x;
            y = ny;
        }
        c.rect(x0, y - 0.75f, float(width), y + 0.75f, pal.flag);
    }
    for (const auto& k : t.triggerKey)
        if (k.time >= from && k.time <= to) c.diamond(x_of(k.time, from, to, width), height - 5.0f, 4.0f, pal.trigger);
    return std::move(c.s);
}

std::vector<CineTrackRow> cine_track_rows(const ex::CinematicGroupView& g, int version, bool hide_empty) {
    std::vector<CineTrackRow> out;
    const bool synchronized_light = g.lightCurves().has_value();
    for (size_t i = 0; i < g.track.size(); ++i) {
        const auto& t = g.track[i];
        if (hide_empty && t.curveKey.empty() && t.flagKey.empty() && t.triggerKey.empty()) continue;
        CineTrackRow r;
        const auto channel = ex::cinematic_channel(version, g.type, t.type, synchronized_light);
        r.channel = std::string(channel.label);
        if (r.channel != "unknown") r.channel += " (" + std::string(channel.confidence) + ")";
        r.track = static_cast<int>(i);
        r.name = cine_name(t.name);
        if (r.name.empty()) r.name = "track " + std::to_string(i + 1);
        r.type = "type " + std::to_string(t.type);
        r.counts = std::to_string(t.curveKey.size()) + " curve" + kDot + std::to_string(t.flagKey.size()) + " flag" + kDot +
                   count(t.triggerKey.size(), "trigger", "triggers");
        if (!t.curveKey.empty()) {
            float lo = t.curveKey.front().value, hi = lo;
            for (const auto& k : t.curveKey) lo = std::min(lo, k.value), hi = std::max(hi, k.value);
            r.range = lo == hi ? "value " + value_label(lo) : "value " + value_label(lo) + kDash + value_label(hi);
        }
        constexpr size_t kShown = 6;
        for (size_t k = 0; k < t.triggerKey.size() && k < kShown; ++k) {
            const auto& tr = t.triggerKey[k];
            std::string s = fmt("%.2f s", tr.time);
            const std::string a = cine_name(tr.token1), b = cine_name(tr.token2);
            if (!a.empty()) s += "  " + a;
            if (!b.empty()) s += std::string(kDot) + b;
            r.triggers.push_back(std::move(s));
        }
        r.more_triggers = t.triggerKey.size() > kShown ? t.triggerKey.size() - kShown : 0;
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<CineRecordRow> cine_record_rows(const ex::CinematicGroupView& g) {
    std::vector<CineRecordRow> rows;
    for (size_t i = 0; i < g.prop.size(); ++i) {
        const auto& p = g.prop[i];
        const auto id = "property " + std::to_string(i + 1) + " (type " + std::to_string(p.type) + ")";
        rows.push_back({"Static " + id, "Value " + std::to_string(p.value), ""});
        if (p.fileId) rows.push_back({"Reference from " + id, "File " + std::to_string(p.fileId), ""});
    }
    for (size_t i = 0; i < g.track.size(); ++i) {
        const auto& t = g.track[i];
        const auto id = "Track " + std::to_string(i + 1) + " (type " + std::to_string(t.type) + ")" + kDot;
        for (const auto& k : t.curveKey)
            rows.push_back({id + "Curve" + kDot + fmt("%.9g s", k.time), fmt("Value %.9g", k.value),
                            fmt("In %.9g", k.inTangent) + kDot + fmt("Out %.9g", k.outTangent)});
        for (const auto& k : t.flagKey)
            rows.push_back({id + "Flag" + kDot + fmt("%.9g s", k.time), fmt("Value %.9g", k.value), ""});
        for (const auto& k : t.triggerKey) {
            std::string flags = "Flags", values = "Values";
            for (auto f : k.flags) flags += " " + std::to_string(f);
            for (float v : k.value) values += fmt(" %.9g", v);
            rows.push_back({id + "Event" + kDot + fmt("%.9g s", k.time) + kDot + flags,
                            "Token 1 " + std::to_string(k.token1) + kDot + "Token 2 " + std::to_string(k.token2),
                            values});
        }
    }
    return rows;
}

std::vector<CineRecordRow> cine_light_swatches(const ex::CinematicGroupView& g) {
    const auto curves = g.lightCurves();
    if (!curves) return {};
    std::vector<CineRecordRow> rows;
    for (size_t i = 0; i < curves->front().size(); ++i) {
        uint32_t rgb = 0;
        std::string values = "7 / 8 / 9";
        for (const auto curve : *curves) {
            const auto& k = curve[i];
            rgb = (rgb << 8) | static_cast<uint32_t>(std::lround(k.value));
            values += fmt("  %.9g", k.value);
        }
        rows.push_back({fmt("Light colour at %.9g s", curves->front()[i].time), values,
                        "RGB component order uncertain", 0xFF000000u | rgb});
    }
    return rows;
}

std::string cine_group_detail(const ex::CinematicGroupView& g) {
    std::string s = cine_name(g.name);
    if (s.empty()) s = "group";
    s += std::string(kDot) + cine_kind_label(g) + " (" + std::to_string(g.type) + ")" + kDot + count(g.track.size(), "track", "tracks");
    if (g.flags) s += std::string(kDot) + "flags " + hex(g.flags).replace(0, 1, "0x");
    if (!g.prop.empty()) s += std::string(kDot) + count(g.prop.size(), "property", "properties");
    return s;
}

// ------------------------------------------------------------- dialogue --

std::vector<CineLineRow> cine_line_rows(const ex::CinematicView& v, const std::vector<ex::CinematicLine>& lines, int sequence,
                                        const std::function<std::string(uint32_t)>& voiceText) {
    std::vector<CineLineRow> out;
    for (size_t i = 0; i < lines.size(); ++i) {
        const ex::CinematicLine& l = lines[i];
        if (sequence >= 0 && l.sequence != sequence) continue;
        CineLineRow r;
        r.line = static_cast<int>(i);
        r.time = fmt("%.2f s", l.time);
        if (l.shownFrom >= 0.0f) r.shown = "shown " + fmt("%.2f", l.shownFrom) + kDash + fmt("%.2f s", l.shownTo);
        r.style = cine_name(l.style);
        r.voiceId = l.voiceId;
        r.voice = l.voiceId ? "voice " + std::to_string(l.voiceId) : std::string();
        r.playable = l.voiceId != 0;
        if (!l.inlineText.empty()) {
            std::wstring line;
            r.speaker = utf8(ex::cinematic_speaker(l.inlineText, &line));
            r.text = utf8(line);
            r.text_known = true;
        }
        // The voice record's text: the line when the scene has none, and the speaker
        // when the scene's text does not name one.
        if (l.voiceId && voiceText && (r.text.empty() || r.speaker.empty())) {
            const std::string spoken = voiceText(l.voiceId);
            const bool known = !spoken.empty() && spoken[0] != '(';
            std::wstring line;
            const std::string speaker = known ? utf8(ex::cinematic_speaker(wide(spoken), &line)) : std::string();
            if (r.text.empty()) {
                r.text = speaker.empty() ? spoken : utf8(line);
                r.text_known = known;
            }
            if (r.speaker.empty()) r.speaker = speaker;
        }
        if (r.text.empty())
            r.text = l.voiceId ? "(no text in the scene; its voice line was not found)" : "(no text in the scene)";
        if (l.sequence >= 0 && static_cast<size_t>(l.sequence) < v.sequence.size()) {
            r.sequence = cine_name(v.sequence[static_cast<size_t>(l.sequence)].name);
            if (r.sequence.empty()) r.sequence = "sequence " + std::to_string(l.sequence + 1);
        }
        out.push_back(std::move(r));
    }
    return out;
}

std::string cine_dialogue_summary(const ex::CinematicView& v, size_t lines, size_t unplaced, size_t named) {
    std::string s = count(lines, "line", "lines");
    if (named) s += std::string(kDot) + std::to_string(named) + (named == 1 ? " names its speaker" : " name their speaker");
    s += std::string(kDot) + count(v.text.size(), "text resource", "text resources");
    if (unplaced) s += std::string(kDot) + std::to_string(unplaced) + " no trigger loads";
    return s;
}

// ------------------------------------------------------------- resources --

std::vector<CineResourceRow> cine_resource_rows(const ex::CinematicView& v, const std::vector<ex::CinematicResource>& res,
                                                const std::function<std::string(uint32_t)>& kindOf,
                                                const std::function<std::string(uint32_t)>& nameOf) {
    std::vector<CineResourceRow> out;
    auto seq_name = [&](int i) {
        if (i < 0 || static_cast<size_t>(i) >= v.sequence.size()) return std::string("the scene");
        std::string n = cine_name(v.sequence[static_cast<size_t>(i)].name);
        return n.empty() ? "sequence " + std::to_string(i + 1) : n;
    };
    for (const ex::CinematicResource& r : res) {
        CineResourceRow row;
        row.fileId = r.fileId;
        row.file = "file " + std::to_string(r.fileId);
        const std::string k = kindOf ? kindOf(r.fileId) : std::string();
        row.kind = k.empty() ? "\xE2\x80\xA6" : k == "-" ? "not in this archive" : k;
        row.link = !k.empty() && k != "-";
        if (nameOf) row.name = nameOf(r.fileId);
        switch (r.source) {
        case ex::CinematicRefSource::FileName: {
            const std::string n = cine_name(r.name);
            row.via = n.empty() ? "file name list" : "file name " + n;
            break;
        }
        case ex::CinematicRefSource::Property: {
            const std::string n = cine_name(r.name);
            row.via = std::string(ex::cscn_group_label(r.kind)) + " group" + (n.empty() ? "" : " " + n);
            if (v.sequence.size() > 1) row.via += std::string(kDot) + seq_name(r.sequence);
            break;
        }
        case ex::CinematicRefSource::EnvironmentMap:
            row.via = "environment map of " + seq_name(r.sequence);
            break;
        }
        if (r.uses > 1) row.uses = "named " + std::to_string(r.uses) + " times";
        out.push_back(std::move(row));
    }
    return out;
}

std::vector<std::pair<std::string, size_t>> cine_resource_kinds(const std::vector<CineResourceRow>& rows) {
    std::map<std::string, size_t> n;
    for (const auto& r : rows) ++n[r.kind];
    std::vector<std::pair<std::string, size_t>> out(n.begin(), n.end());
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    return out;
}

} // namespace castlemist::ui::shell
