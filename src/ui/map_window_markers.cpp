/// @file
/// @brief The Map window's markers (detail/map_window_markers.h).

#include "detail/map_window_markers.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/world/map_markers.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/vista_flights.h"
#include "detail/app_state.h"
#include "detail/map_window_loader.h"
#include "detail/map_window_routes.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <mutex>
#include <thread>

namespace castlemist::ui {

namespace fmt = castlemist::format;
namespace cr = castlemist::render;
using fmt::MarkerKind;

namespace {

constexpr float kStep = 256, kOverGround = 20;   // an outline follows the ground in steps, a little above it
constexpr float kInArea = 6000;                  // map units above an area's ground where its name still shows

/// Where there is no room for all: what helps to find the way goes first.
float weight_of(MarkerKind k) {
    switch (k) {
    case MarkerKind::Waypoint: return 2.0f;
    case MarkerKind::Landmark: return 0.8f;
    default: return 1.0f;
    }
}

/// Every map's markers, read once per archive.
struct Cache {
    std::mutex m;
    uint64_t archive = 0;
    std::shared_ptr<const fmt::MapMarkers> markers;
    std::shared_ptr<const fmt::MapRoutes> routes;
    std::shared_ptr<const fmt::FlightFiles> flown;
    // The vistas' flights are read later, and nobody's markers wait for them.
    std::mutex flights_m;
    uint64_t flights_archive = 0;
    std::shared_ptr<const fmt::VistaFlights> flights;
};
Cache& cache() {
    static Cache c;
    return c;
}

cr::WorldMarkerIcon read_icon(Gw2Dat& dat, uint32_t file) {
    cr::WorldMarkerIcon out;
    CappedTexture t;
    try {
        if (!decode_texture_capped(dat, file, 128, t, /*full=*/true) || t.mips.empty()) return out;
    } catch (const std::exception&) {
        return out;
    }
    out.width = t.width;
    out.height = t.height;
    out.rgba = std::move(t.mips.front());
    return out;
}

} // namespace

MapWinMarkerSet build_marker_set(const fmt::MapMarkers& markers, uint32_t map_file, const std::function<float(float, float)>& ground,
                                 const std::function<cr::WorldMarkerIcon(uint32_t)>& icon) {
    MapWinMarkerSet out;
    out.error = markers.error;
    out.maps = markers.of_file(map_file).size();
    const std::vector<uint32_t> in = fmt::markers_of_file(markers, map_file);
    auto draw = std::make_shared<cr::WorldMarkerSet>();

    std::map<uint32_t, int> icons;
    const auto icon_of = [&](uint32_t file) {
        const auto [it, fresh] = icons.try_emplace(file, 0);
        if (fresh) {
            it->second = static_cast<int>(draw->icons.size());
            draw->icons.push_back(icon(file));
        }
        return it->second;
    };

    // The height of the points, for ground that is not there (a map without terrain).
    double sum = 0;
    size_t points = 0;
    for (const uint32_t i : in)
        if (markers.all[i].kind != MarkerKind::Area) sum += markers.all[i].pos[2], ++points;
    const float level = points ? static_cast<float>(sum / static_cast<double>(points)) : 0.0f;
    const auto height = [&](float x, float y, float otherwise) {
        const float z = ground(x, y);
        return std::isfinite(z) ? z : otherwise;
    };
    const auto lay = [&](const fmt::MapMarker& m, int row, float z) {
        if (m.outline.size() < 3) return;
        cr::WorldMarkerLine l;
        l.marker = row;
        l.kind = static_cast<uint8_t>(m.kind);
        const std::array<float, 3> gold{1.0f, 0.78f, 0.25f}, light{0.85f, 0.93f, 1.0f};
        std::copy_n((m.kind == MarkerKind::Heart ? gold : light).data(), 3, l.color);
        for (size_t k = 0; k < m.outline.size(); ++k) {
            const auto &a = m.outline[k], &b = m.outline[(k + 1) % m.outline.size()];
            const float len = std::hypot(b[0] - a[0], b[1] - a[1]);
            const int steps = std::clamp(static_cast<int>(len / kStep), 1, 400);
            for (int s = 0; s < steps; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(steps), x = a[0] + (b[0] - a[0]) * t, y = a[1] + (b[1] - a[1]) * t;
                l.points.push_back({x, y, height(x, y, z) - kOverGround});
            }
        }
        l.points.push_back(l.points.front());
        draw->lines.push_back(std::move(l));
    };

    std::vector<uint32_t> ids;   // by row
    for (const uint32_t i : in) {
        const fmt::MapMarker& m = markers.all[i];
        const bool area = m.kind == MarkerKind::Area;
        if (m.kind == MarkerKind::Heart) {
            // The game has some hearts several times, each with another piece of ground.
            size_t same = 0;
            while (same < out.rows.size() && !(out.rows[same].kind == m.kind && ids[same] == m.id &&
                                               std::hypot(out.rows[same].pos[0] - m.pos[0], out.rows[same].pos[1] - m.pos[1]) < fmt::kSameSpot))
                ++same;
            if (same < out.rows.size()) {
                lay(m, static_cast<int>(same), m.pos[2]);
                continue;
            }
        }
        const int row = static_cast<int>(out.rows.size());
        MapWinMarkerRow r;
        r.kind = m.kind;
        r.id = m.id;
        const std::string kind = fmt::marker_kind_name(m.kind);
        r.name = !m.name.empty() ? m.name : m.locked ? "Locked (text " + std::to_string(m.name_text) + ")" : kind;
        r.link = fmt::marker_chat_link(m);
        if (!r.link.empty()) r.wiki = {shell::WikiKind::MapPoint, m.id, m.name};
        std::copy_n(m.pos, 3, r.pos);
        if (area) r.pos[2] = height(m.pos[0], m.pos[1], level);
        if (m.level) r.note = "level " + std::to_string(m.level);
        if (area) {
            for (const auto& c : m.outline) r.reach = std::max(r.reach, std::hypot(c[0] - m.pos[0], c[1] - m.pos[1]));
            out.areas.push_back(m);
            out.area_rows.push_back(static_cast<uint32_t>(row));
        }

        cr::WorldMarker d;
        std::copy_n(r.pos, 3, d.pos);
        d.kind = static_cast<uint8_t>(m.kind);
        d.weight = weight_of(m.kind);
        d.icon = area ? -1 : icon_of(m.icon ? m.icon : fmt::marker_kind_icon(m.kind));
        d.label = utf8_to_wide(r.name);
        draw->markers.push_back(std::move(d));
        lay(m, row, area ? level : m.pos[2]);
        ++out.counts[static_cast<size_t>(m.kind)];
        out.rows.push_back(std::move(r));
        ids.push_back(m.id);
    }

    std::vector<uint32_t> every(out.areas.size());
    for (uint32_t k = 0; k < every.size(); ++k) every[k] = k;
    for (MapWinMarkerRow& r : out.rows) {
        if (r.kind == MarkerKind::Area) continue;
        if (const int a = fmt::marker_area_at(out.areas, every, r.pos[0], r.pos[1]); a >= 0 && !out.areas[static_cast<size_t>(a)].name.empty())
            r.note = out.areas[static_cast<size_t>(a)].name + (r.note.empty() ? "" : ", " + r.note);
    }
    out.draw = std::move(draw);
    return out;
}

void add_views(MapWinMarkerSet& set, const std::vector<fmt::MapView>& views) {
    if (views.empty()) return;
    auto draw = set.draw ? std::make_shared<cr::WorldMarkerSet>(*set.draw) : std::make_shared<cr::WorldMarkerSet>();
    for (size_t i = 0; i < views.size(); ++i) {
        MapWinMarkerRow r;
        r.kind = MarkerKind::Spectator;
        r.name = "View " + std::to_string(i + 1);
        std::copy_n(views[i].eye, 3, r.pos);
        r.look_at = {views[i].at[0], views[i].at[1], views[i].at[2]};
        cr::WorldMarker d;
        std::copy_n(r.pos, 3, d.pos);
        d.kind = static_cast<uint8_t>(r.kind);
        d.icon = -1;
        d.label = utf8_to_wide(r.name);
        draw->markers.push_back(std::move(d));
        set.rows.push_back(std::move(r));
        ++set.counts[static_cast<size_t>(MarkerKind::Spectator)];
    }
    set.draw = std::move(draw);
}

int marker_area_of(const MapWinMarkerSet& set, const float eye[3]) {
    std::vector<uint32_t> every(set.areas.size());
    for (uint32_t k = 0; k < every.size(); ++k) every[k] = k;
    const int a = fmt::marker_area_at(set.areas, every, eye[0], eye[1]);
    if (a < 0) return -1;
    const uint32_t row = set.area_rows[static_cast<size_t>(a)];
    return set.rows[row].pos[2] - eye[2] < kInArea ? static_cast<int>(row) : -1;   // up is -Z
}

std::wstring mapwin_marker_tip(MapWinMarkerState s) {
    switch (s) {
    case MapWinMarkerState::Reading: return L"Reading the markers\u2026";
    case MapWinMarkerState::None: return L"The world map has no markers for this map";
    case MapWinMarkerState::Failed: return L"The markers could not be read";
    default: return L"Show waypoints, vistas, hearts and the other places of the world map, and in cities the routes";
    }
}

bool mapwin_markers_from_pref(std::optional<unsigned long> stored) { return !stored || *stored != 0; }
uint32_t mapwin_marker_kinds_from_pref(std::optional<unsigned long> off) { return static_cast<uint32_t>(off.value_or(0)) ^ kMarkerKindsAtFirst; }
unsigned long mapwin_marker_kinds_to_pref(uint32_t kinds) { return kinds ^ kMarkerKindsAtFirst; }

std::wstring mapwin_marker_words(const MapWinMarkerRow& r) {
    const std::string kind = fmt::marker_kind_name(r.kind);
    std::string s = r.name == kind ? kind : kind + ": " + r.name;
    if (!r.note.empty()) s += ", " + r.note;
    if (!r.link.empty()) s += "  " + r.link;
    return utf8_to_wide(s);
}

int ask_marker_kind(HWND owner, HWND button, const MapWinMarkers& markers) {
    const HMENU menu = CreatePopupMenu();
    const auto set = markers.set();
    for (size_t k = 0; k < fmt::kMarkerKinds; ++k) {
        std::wstring name = utf8_to_wide(fmt::marker_kind_name(static_cast<MarkerKind>(k), true));
        if (set) name += L"\t" + std::to_wstring(set->counts[k]);
        AppendMenuW(menu, MF_STRING | (markers.kinds() >> k & 1u ? MF_CHECKED : 0), k + 1, name.c_str());
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const MapWinMarkerRow* row = markers.chosen_row();
    AppendMenuW(menu, MF_STRING | (row && !row->link.empty() ? 0 : MF_GRAYED), kMarkerMenuCopy + 1, L"Copy chat link of the chosen marker");
    RECT r{};
    GetWindowRect(button, &r);
    const int got = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, r.left, r.bottom, 0, owner, nullptr);
    DestroyMenu(menu);
    return got - 1;
}

bool copy_marker_text(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    bool ok = false;
    if (const HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        std::copy_n(text.c_str(), text.size() + 1, static_cast<wchar_t*>(GlobalLock(h)));
        GlobalUnlock(h);
        ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
        if (!ok) GlobalFree(h);
    }
    CloseClipboard();
    return ok;
}

struct MapWinMarkers::Shared {
    std::mutex m;
    MapWinMarkerState state = MapWinMarkerState::Unasked;
    std::shared_ptr<const MapWinMarkerSet> set;
    std::shared_ptr<const fmt::VistaFlights> flights;

    void run(uint64_t gen, uint64_t archive, uint32_t file, std::shared_ptr<const castlemist::world::WorldScene> scene, std::shared_ptr<Gw2Dat> dat) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const auto stale = [gen] { return mapwin_generation() != gen; };
        auto made = std::make_shared<MapWinMarkerSet>();
        std::shared_ptr<const fmt::MapMarkers> all;
        std::shared_ptr<const fmt::FlightFiles> flown;
        try {
            std::shared_ptr<const fmt::MapRoutes> routes;
            {
                // Held while reading: a second window that opens meanwhile waits for this one's.
                std::lock_guard<std::mutex> lock(cache().m);
                if (cache().markers && cache().archive == archive) {
                    all = cache().markers;
                    routes = cache().routes;
                    flown = cache().flown;
                } else {
                    const unsigned threads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u);
                    auto ways = std::make_shared<fmt::MapRoutes>();
                    auto files = std::make_shared<fmt::FlightFiles>();
                    all = std::make_shared<fmt::MapMarkers>(castlemist::world::read_map_markers(*dat, threads, stale, ways.get(), files.get()));
                    if (stale()) return;
                    if (!ways->error.empty()) std::fprintf(stderr, "[map] routes: %s\n", ways->error.c_str());
                    routes = std::move(ways);
                    flown = std::move(files);
                    cache().flown = flown;
                    cache().markers = all;
                    cache().routes = routes;
                    cache().archive = archive;
                }
            }
            *made = build_marker_set(*all, file, [&](float x, float y) { return castlemist::world::terrain_height_at(scene->terrain, x, y); },
                                     [&](uint32_t f) { return read_icon(*dat, f); });
            add_routes(*made, routes->of_file(file));
            add_views(*made, fmt::views_of_file(*all, file));
        } catch (const std::exception& e) {
            made->error = e.what();
        }
        if (!made->error.empty()) std::fprintf(stderr, "[map] markers: %s\n", made->error.c_str());
        {
            std::lock_guard<std::mutex> lock(m);
            state = !made->rows.empty() ? MapWinMarkerState::Ready : made->error.empty() ? MapWinMarkerState::None : MapWinMarkerState::Failed;
            set = made;
        }
        auto whose = find_flights(archive, all, flown, *dat, stale);
        std::lock_guard<std::mutex> lock(m);
        flights = std::move(whose);
    }

    /// Every vista's flight; none of them when it cannot be read.
    static std::shared_ptr<const fmt::VistaFlights> find_flights(uint64_t archive, const std::shared_ptr<const fmt::MapMarkers>& all,
                                                                 const std::shared_ptr<const fmt::FlightFiles>& flown, Gw2Dat& dat,
                                                                 const std::function<bool()>& stale) {
        auto out = std::make_shared<fmt::VistaFlights>();
        if (!all || !flown) return out;
        std::lock_guard<std::mutex> lock(cache().flights_m);
        if (cache().flights && cache().flights_archive == archive) return cache().flights;
        try {
            *out = castlemist::world::read_vista_flights(dat, *all, *flown, 2, stale);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "[map] flights: %s\n", e.what());
        }
        if (!stale()) cache().flights = out, cache().flights_archive = archive;
        return out;
    }
};

MapWinMarkers::MapWinMarkers(uint64_t gen, uint64_t archive, uint32_t map_file)
    : shared_(std::make_shared<Shared>()), gen_(gen), archive_(archive), file_(map_file) {}
MapWinMarkers::~MapWinMarkers() = default;

MapWinMarkerState MapWinMarkers::state() const {
    std::lock_guard<std::mutex> lock(shared_->m);
    return shared_->state;
}

bool MapWinMarkers::settled() const {
    const MapWinMarkerState s = state();
    return s != MapWinMarkerState::Unasked && s != MapWinMarkerState::Reading;
}

std::shared_ptr<const fmt::VistaFlights> MapWinMarkers::flights() const {
    std::lock_guard<std::mutex> lock(shared_->m);
    return shared_->flights;
}

bool MapWinMarkers::tick(cr::WorldMarkers& view, bool on, std::shared_ptr<const castlemist::world::WorldScene> scene, std::shared_ptr<Gw2Dat> dat,
                         const float eye[3], float scale) {
    if ((on || wanted_) && !started_ && scene && dat) {
        started_ = true;
        {
            std::lock_guard<std::mutex> lock(shared_->m);
            shared_->state = MapWinMarkerState::Reading;
        }
        std::thread([s = shared_, gen = gen_, archive = archive_, file = file_, scene, dat] {
            const MapWinLiveThread live;
            s->run(gen, archive, file, scene, dat);
        }).detach();
    }
    if (started_ && !set_) {
        std::lock_guard<std::mutex> lock(shared_->m);
        set_ = shared_->set;
    }
    if (!set_) return false;
    bool again = false;
    if (!told_ || on != on_) {
        if (!told_) view.set(set_->draw);
        view.show(on);
        told_ = again = look_new_ = true;
        on_ = on;
        area_ = -2;
    }
    if (!on) return again;
    if (scale != scale_) scale_ = scale, look_new_ = true;
    if (look_new_) {
        cr::WorldMarkerLook look;
        look.kinds = kinds_;
        look.hover = hover_;
        look.chosen = chosen_;
        look.scale = scale_;
        view.set_look(look);
        look_new_ = false;
        area_ = -2;
        again = true;
    }
    const bool areas = kinds_ >> static_cast<int>(MarkerKind::Area) & 1u;
    if (const int in = areas ? marker_area_of(*set_, eye) : -1; in != area_) {
        area_ = in;
        view.set_banner(in < 0 ? std::wstring() : utf8_to_wide(set_->rows[static_cast<size_t>(in)].name), in);
        again = true;
    }
    return again;
}

void MapWinMarkers::set_kinds(uint32_t kinds) {
    kinds_ = kinds;
    look_new_ = true;
}

const MapWinMarkerRow* MapWinMarkers::chosen_row() const {
    return set_ && chosen_ >= 0 && static_cast<size_t>(chosen_) < set_->rows.size() ? &set_->rows[static_cast<size_t>(chosen_)] : nullptr;
}

void MapWinMarkers::choose(int marker) {
    if (marker == chosen_) return;
    chosen_ = marker;
    look_new_ = true;
}

bool MapWinMarkers::hover(int marker) {
    if (marker == hover_) return false;
    hover_ = marker;
    look_new_ = true;
    return true;
}

} // namespace castlemist::ui
