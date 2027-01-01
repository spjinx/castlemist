/// @file
/// @brief The Map window's tools (detail/map_window_tools.h).

#include "detail/map_window_tools.h"

#include "castlemist/world/frame.h"
#include "castlemist/world/mover.h"
#include "castlemist/world/terrain.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace castlemist::ui {
namespace cw = castlemist::world;
namespace cr = castlemist::render;

namespace {

constexpr double kDegrees = 180.0 / 3.14159265358979323846;
constexpr double kSkillRanges[] = {600, 900, 1200};
constexpr const char* kDegreeSign = "\xC2\xB0";

/// "1,234", "-56".
std::string whole(double v) {
    std::string s = std::to_string(std::llabs(std::llround(v)));
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return (std::llround(v) < 0 ? "-" : "") + s;
}

std::string metres(double units) {
    const double m = units * cw::kMetresPerMapUnit;
    char b[40];
    std::snprintf(b, sizeof b, std::fabs(m) < 9.95 ? "%.2f m" : std::fabs(m) < 999.5 ? "%.1f m" : "%.0f m", m);
    return b;
}

std::string degrees(double d) {
    char b[24];
    std::snprintf(b, sizeof b, "%.1f", std::fabs(d));
    return b + std::string(kDegreeSign);
}

std::string slope_words(double d) { return std::fabs(d) < 0.05 ? "Level" : degrees(d) + (d > 0 ? " up" : " down"); }

std::string height_words(double up) {
    return std::fabs(up) < 0.5 ? "The same" : measure_length(std::fabs(up)) + (up > 0 ? " up" : " down");
}

std::string range_words(double units) {
    std::vector<std::string> in, out;
    for (const double r : kSkillRanges) (units <= r ? in : out).push_back(whole(r));
    const auto list = [](const std::vector<std::string>& v) {   // "600, 900 and 1,200"
        std::string s;
        for (size_t i = 0; i < v.size(); ++i) s += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + v[i];
        return s;
    };
    if (in.empty()) return "Too far for " + out.back();
    return "In reach of " + list(in) + (out.empty() ? "" : "; too far for " + list(out));
}

std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

double leg(const MapPoint& a, const MapPoint& b) { return std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]); }

} // namespace

// ---------------------------------------------------------------- measure --

MapMeasure measure_way(const std::vector<MapPoint>& p) {
    MapMeasure m;
    if (p.size() < 2) return m;
    const auto rise = [](const MapPoint& a, const MapPoint& b) { return static_cast<double>(a[2]) - b[2]; };   // up is -Z
    const auto flat = [](const MapPoint& a, const MapPoint& b) { return std::hypot(static_cast<double>(b[0]) - a[0], static_cast<double>(b[1]) - a[1]); };
    const auto slope = [&](const MapPoint& a, const MapPoint& b) { return std::atan2(rise(a, b), flat(a, b)) * kDegrees; };
    for (size_t i = 1; i < p.size(); ++i) {
        m.way += leg(p[i - 1], p[i]);
        m.flat += flat(p[i - 1], p[i]);
        if (const double s = slope(p[i - 1], p[i]); std::fabs(s) > std::fabs(m.steepest)) m.steepest = s;
    }
    m.direct = leg(p.front(), p.back());
    m.up = rise(p.front(), p.back());
    m.slope = m.direct > 0 ? slope(p.front(), p.back()) : 0;
    return m;
}

std::string measure_length(double units) { return whole(units) + " (" + metres(units) + ")"; }

std::vector<std::pair<std::string, std::string>> measure_rows(const std::vector<MapPoint>& p) {
    std::vector<std::pair<std::string, std::string>> out;
    if (p.size() < 2) return out;
    const MapMeasure m = measure_way(p);
    if (p.size() == 2) {
        out = {{"Straight", measure_length(m.way)}, {"Flat", measure_length(m.flat)}, {"Height", height_words(m.up)}, {"Slope", slope_words(m.slope)}};
    } else {
        out = {{"Whole way", measure_length(m.way)},
               {"Flat", measure_length(m.flat)},
               {"Start to end", measure_length(m.direct)},
               {"Height", height_words(m.up)},
               {"Steepest part", slope_words(m.steepest)}};
    }
    out.push_back({"Skills", range_words(m.direct)});
    if (p.size() == 2 && m.up >= 0.5)
        out.push_back({"Jump", m.up <= cw::kFootJumpHeight ? "High enough: you jump " + whole(cw::kFootJumpHeight)
                                                             : "Too high: you jump " + whole(cw::kFootJumpHeight)});
    return out;
}

std::string measure_text(const std::vector<MapPoint>& p) {
    std::string s;
    for (const auto& [name, value] : measure_rows(p)) s += name + ": " + value + "\r\n";
    for (size_t i = 0; i < p.size(); ++i) {
        char b[120];
        std::snprintf(b, sizeof b, "Point %zu: %.0f, %.0f, %.0f\r\n", i + 1, p[i][0], p[i][1], p[i][2]);
        s += b;
    }
    return s;
}

cr::WorldMarkerSet measure_signs(const std::vector<MapPoint>& p, const MapPoint* goal, const std::wstring& name) {
    cr::WorldMarkerSet set;
    const auto say = [&](const MapPoint& at, std::wstring words) {
        cr::WorldMarker m;
        std::copy(at.begin(), at.end(), m.pos);
        m.label = std::move(words);
        m.near_too = true;
        set.markers.push_back(std::move(m));
    };
    const auto line = [&](const float (&color)[3], float width, bool apart) -> cr::WorldMarkerLine& {
        cr::WorldMarkerLine l;
        l.marker = 0;   // the look's chosen one: bright at every distance
        std::copy_n(color, 3, l.color);
        l.width = width;
        l.apart = apart;
        set.lines.push_back(std::move(l));
        return set.lines.back();
    };
    say(p.empty() ? MapPoint{} : p.front(), L"");   // for the lines to belong to
    constexpr float kWay[3] = {1.0f, 0.82f, 0.10f}, kDot[3] = {1, 1, 1}, kGoal[3] = {0.35f, 0.95f, 1.0f};
    for (size_t i = 1; i < p.size(); ++i) {
        const MapPoint mid{(p[i - 1][0] + p[i][0]) / 2, (p[i - 1][1] + p[i][1]) / 2, (p[i - 1][2] + p[i][2]) / 2};
        say(mid, wide(measure_length(leg(p[i - 1], p[i]))));
    }
    if (goal) say(*goal, name);
    if (p.size() > 1) line(kWay, 1, false).points = p;
    const auto dots = [&](const float (&color)[3], const MapPoint* from, size_t n) {
        cr::WorldMarkerLine& l = line(color, 3, true);
        for (size_t i = 0; i < n; ++i) l.points.insert(l.points.end(), {from[i], from[i]});
    };
    if (!p.empty()) dots(kDot, p.data(), p.size());
    if (goal) dots(kGoal, goal, 1);
    // A dark rim: bright sand and snow would swallow them.
    std::vector<cr::WorldMarkerLine> rimmed;
    for (cr::WorldMarkerLine& l : set.lines) {
        for (MapPoint& at : l.points) at[2] -= 5;   // up a little: rough ground would swallow half of them too
        rimmed.push_back(l);
        std::fill_n(rimmed.back().color, 3, 0.03f);
        rimmed.back().width += 0.8f;
        rimmed.push_back(std::move(l));
    }
    set.lines = std::move(rimmed);
    return set;
}

// ----------------------------------------------------------------- ground --

std::string ground_words(const cw::GroundTable& kinds, const cw::WorldScene& scene, const cw::RayHit& hit) {
    std::string s;
    if (hit.source == cw::HitSource::Collision && hit.thing < scene.collision.instances.size() &&
        cw::is_unseen_wall(scene.collision.instances[hit.thing]))
        return "A wall you can not see";
    const uint16_t row = hit.source == cw::HitSource::Terrain ? cw::terrain_surface_at(scene.terrain, hit.point[0], hit.point[1]) : hit.surface;
    s = kinds.kinds.empty() ? "No kind" : kinds.kinds[kinds.of(row)].name;
    const double steep = std::acos(std::clamp(static_cast<double>(-hit.normal[2]), -1.0, 1.0)) * kDegrees;
    if (steep > 90.5) return s + ", seen from below";
    s += ", " + std::to_string(std::lround(steep)) + kDegreeSign + " steep";
    if (steep > cw::kSteepest) s += ": too steep to stand on";
    return s;
}

std::optional<cw::RayHit> MapWinTools::look(const Frame& f, int x, int y) const {
    if (!f.coll || !f.view || !f.scene) return std::nullopt;
    float from[3], dir[3];
    f.view->ray(x, y, f.cam, from, dir);
    return f.coll->raycast(from, dir, 1e6f, cw::kHitAll, walls ? nullptr : &through_);
}

void MapWinTools::read(const cw::WorldScene& scene) {
    if (have_) return;
    have_ = true;
    kinds_ = cw::ground_table(scene);
    unseen_ = cw::count_unseen_walls(scene);
    for (const cw::CollisionInstance& i : scene.collision.instances) through_.push_back(cw::is_unseen_wall(i));
    ++stamp_;
}

void MapWinTools::point_at_ground(const Frame& f) {
    std::array<float, 14> now{static_cast<float>(px_), static_cast<float>(py_), on_view_ ? 1.0f : 0.0f, f.cam.fovY, static_cast<float>(f.shown_stamp % 65536)};
    for (size_t k = 0; k < 3; ++k) now[5 + k] = f.cam.pos[k], now[8 + k] = f.cam.fwd[k], now[11 + k] = f.cam.up[k];
    if (walls) now[2] += 2;
    if (now == looked_ || !f.coll) return;
    looked_ = now;
    const auto hit = on_view_ ? look(f, px_, py_) : std::nullopt;
    if (std::string words = hit ? ground_words(kinds_, *f.scene, *hit) : std::string(); words != under_) {
        under_ = std::move(words);
        ++stamp_;
    }
}

bool MapWinTools::tick(const Frame& f) {
    bool again = false;
    if (watch || by_kind || measuring || walls) read(*f.scene);
    if ((watch || by_kind) && counted_ != f.shown_stamp) {
        counted_ = f.shown_stamp;
        const std::vector<uint8_t> away = f.shown ? cw::open_collision(*f.scene, *f.shown) : std::vector<uint8_t>{};
        counts_ = cw::count_ground(*f.scene, kinds_, &away);
        ++stamp_;
    }
    if (!told_) {
        told_ = again = true;
        f.view->set_ground_kinds(by_kind, only);
        f.view->set_unseen_walls(walls);
    }
    if (watch) point_at_ground(f);
    if (!signs_told_ || (f.scale != scale_ && f.view->tool_signs().shown())) {
        signs_told_ = again = true;
        scale_ = f.scale;
        cr::WorldMarkers& signs = f.view->tool_signs();
        const bool any = !points_.empty() || goal_;
        signs.set(any ? std::make_shared<cr::WorldMarkerSet>(measure_signs(points_, goal_ ? &*goal_ : nullptr, goal_name_)) : nullptr);
        cr::WorldMarkerLook look;
        look.chosen = 0;
        look.scale = f.scale;
        signs.set_look(look);
        signs.show(any);
    }
    return again;
}

std::wstring MapWinTools::click(const Frame& f, int x, int y) {
    if (!f.coll) return L"Measure: what is solid on this map is still loading.";
    read(*f.scene);
    const auto hit = look(f, x, y);
    if (!hit) return L"Measure: nothing solid there. Click on the ground, or on something you can stand on.";
    points_.push_back({hit->point[0], hit->point[1], hit->point[2]});
    signs_told_ = false;
    ++stamp_;
    return {};
}

void MapWinTools::set_points(std::vector<MapPoint> points) {
    if (points.empty() && points_.empty()) return;
    points_ = std::move(points);
    signs_told_ = false;
    ++stamp_;
}

void MapWinTools::set_goal(std::optional<MapPoint> at, std::wstring name) {
    if (!at && !goal_) return;
    goal_ = at;
    goal_name_ = std::move(name);
    signs_told_ = false;
    ++stamp_;
}

} // namespace castlemist::ui
