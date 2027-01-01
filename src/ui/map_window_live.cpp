/// @file
/// @brief The Map window's Follow me button (detail/map_window_live.h).

#include "detail/map_window_live.h"

#include "castlemist/ui/shell_map_names.h"
#include "detail/app_state.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace castlemist::ui {

namespace cr = castlemist::render;
namespace cw = castlemist::world;

namespace {

constexpr float kNear = 4000;        // map units: a view this close to the character keeps its place beside it
constexpr float kHead = 60;          // from the feet up to what the view looks at
constexpr float kAboveGround = 36;   // the arrow, at the knees: a slope or grass does not cover it

float far_of(const float a[3], const float b[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

bool same_view(const FlyState& a, const FlyState& b) {
    return std::equal(a.pos, a.pos + 3, b.pos) && std::equal(a.fwd, a.fwd + 3, b.fwd) && std::equal(a.up, a.up + 3, b.up);
}

/// Looking along @p dir, upright.
void look_along(FlyState& s, const float dir[3]) {
    std::copy_n(dir, 3, s.fwd);
    const float flat = std::hypot(dir[0], dir[1]);
    if (flat < 1e-4f) return;   // straight up or down: it keeps its up
    // World up (-Z) without its part along dir.
    s.up[0] = dir[2] * dir[0] / flat;
    s.up[1] = dir[2] * dir[1] / flat;
    s.up[2] = -flat;
}

/// A blue dot with a white ring and a dark edge.
cr::WorldMarkerIcon dot() {
    constexpr int kSide = 64;
    cr::WorldMarkerIcon out;
    out.width = out.height = kSide;
    out.rgba.resize(static_cast<size_t>(kSide) * kSide * 4);
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) {
            const float r = std::hypot(static_cast<float>(x) - 31.5f, static_cast<float>(y) - 31.5f);
            const auto within = [&](float edge) { return std::clamp(edge - r + 0.5f, 0.0f, 1.0f); };
            const float ring = within(25), core = within(17);
            const float color[3] = {40, 140, 255}, dark[3] = {10, 20, 40};
            uint8_t* px = out.rgba.data() + static_cast<size_t>(y * kSide + x) * 4;
            for (int k = 0; k < 3; ++k) {
                const float v = dark[k] + (255 - dark[k]) * ring;
                px[k] = static_cast<uint8_t>(std::lround(v + (color[k] - v) * core));
            }
            px[3] = static_cast<uint8_t>(std::lround(255 * within(29)));
        }
    return out;
}

} // namespace

const wchar_t* mapwin_follow_name(MapWinFollow f) {
    switch (f) {
    case MapWinFollow::Show: return L"Only show me";
    case MapWinFollow::Along: return L"Move along";
    case MapWinFollow::Camera: return L"My camera";
    }
    return L"";
}

bool mapwin_live_from_pref(std::optional<unsigned long> stored) { return stored && *stored != 0; }

MapWinFollow mapwin_follow_from_pref(std::optional<unsigned long> stored) {
    return stored && *stored < static_cast<unsigned long>(kMapWinFollows) ? static_cast<MapWinFollow>(*stored) : MapWinFollow::Along;
}

std::optional<MapWinFollow> mapwin_follow_from_text(const std::string& text) {
    std::string t;
    for (const char c : text) t.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (t == "show") return MapWinFollow::Show;
    if (t == "along") return MapWinFollow::Along;
    if (t == "camera") return MapWinFollow::Camera;
    return std::nullopt;
}

cr::WorldMarkerSet live_sign(const float pos[3], const float dir[3], float away) {
    static const cr::WorldMarkerIcon picture = dot();
    cr::WorldMarkerSet s;
    s.icons.push_back(picture);
    cr::WorldMarker m;
    std::copy_n(pos, 3, m.pos);
    m.icon = 0;
    m.label = L"You";
    s.markers.push_back(std::move(m));
    const float l = std::clamp(away * 0.11f, 90.0f, 8000.0f);
    // Ahead, to the side: a paper plane round the feet, its nose where the character looks.
    constexpr float kShape[5][2] = {{1.0f, 0.0f}, {-0.6f, 0.55f}, {-0.3f, 0.0f}, {-0.6f, -0.55f}, {1.0f, 0.0f}};
    for (const float size : {1.0f, 0.8f, 0.6f}) {   // three in one another, so that it reads as a whole
        cr::WorldMarkerLine arrow;
        arrow.marker = 0;
        const float color[3] = {0.35f, 0.75f, 1.0f};
        std::copy_n(color, 3, arrow.color);
        for (const auto& c : kShape) {
            const float ahead = c[0] * size * l, side = c[1] * size * l;
            arrow.points.push_back({pos[0] + dir[0] * ahead - dir[1] * side, pos[1] + dir[1] * ahead + dir[0] * side, pos[2] - kAboveGround});
        }
        s.lines.push_back(std::move(arrow));
    }
    return s;
}

MapWinLive::MapWinLive(uint32_t map_file, MapWinFollow follow, std::wstring block) : file_(map_file), follow_(follow), block_(std::move(block)) {}
MapWinLive::~MapWinLive() = default;

void MapWinLive::set_follow(MapWinFollow f) {
    follow_ = f;
    let_go_ = false;
    put_.reset();
}

void MapWinLive::hand() {
    set_follow(MapWinFollow::Show);
    let_go_ = true;
}

void MapWinLive::stop(cr::WorldMarkers& view) {
    if (!link_) return;
    link_.reset();
    watch_ = {};
    track_.clear();
    state_ = MapWinLiveState::Never;
    map_id_ = other_file_ = 0;
    other_name_.clear();
    put_.reset();
    view.show(false);
    view.set(nullptr);
    told_ = false;
}

/// Which map @p map_id is, against the open one.
void MapWinLive::where(const castlemist::format::MapNames* names, uint32_t map_id) {
    map_id_ = map_id;
    other_file_ = 0;
    other_name_.clear();
    const castlemist::format::MapName* m = names ? names->by_id(map_id) : nullptr;
    if (!m && (!names || names->empty())) {
        state_ = MapWinLiveState::NoNames;
        return;
    }
    if (m && m->file_id == file_) {
        state_ = MapWinLiveState::Here;
        return;
    }
    state_ = MapWinLiveState::Elsewhere;
    if (!m) return;
    other_name_ = !m->name.empty() ? m->name : m->codename;
    if (!shell::map_stand_in({m->file_id})) other_file_ = m->file_id;
}

bool MapWinLive::tick(cr::WorldMarkers& view, FlyState& fly, const Frame& f) {
    if (!link_) link_ = std::make_unique<cw::LiveLink>(block_);
    cw::LivePlace now;
    if (watch_.feed(link_->read(now) ? &now : nullptr, f.now)) track_.add(now, f.now);
    const cw::LiveState game = watch_.state(f.now);
    const bool here = game == cw::LiveState::Live && track_.at(f.now, now);
    names_note_ = f.names_note;
    if (here) {
        where(f.names, now.map_id);
        if (f.any_map) state_ = MapWinLiveState::Here;
    } else {
        track_.clear();   // after a loading screen it is somewhere else
        other_file_ = 0;
        state_ = !link_->ok() ? MapWinLiveState::Refused : game == cw::LiveState::Never ? MapWinLiveState::Never : MapWinLiveState::Quiet;
    }
    if (state_ != MapWinLiveState::Here || !f.ready) {
        put_.reset();
        if (!view.shown()) return false;
        view.show(false);
        told_ = false;
        return true;
    }

    bool again = false;
    if (put_ && !same_view(*put_, fly)) hand();
    if (follow_ != MapWinFollow::Show) {
        FlyState to = fly;
        if (follow_ == MapWinFollow::Camera) {
            std::copy_n(now.eye, 3, to.pos);
            look_along(to, now.look);
            fov_ = now.fov;
        } else {
            const float head[3] = {now.pos[0], now.pos[1], now.pos[2] - kHead};
            if (!put_) {
                // A view that already looks at the character from nearby stays as it is.
                const float d = far_of(head, to.pos);
                const float ahead = (head[0] - to.pos[0]) * to.fwd[0] + (head[1] - to.pos[1]) * to.fwd[1] + (head[2] - to.pos[2]) * to.fwd[2];
                if ((d > kNear || ahead < 0.8f * d) && f.behind) to = f.behind(head, now.dir);
                for (int k = 0; k < 3; ++k) offset_[k] = to.pos[k] - now.pos[k];
            }
            for (int k = 0; k < 3; ++k) to.pos[k] = now.pos[k] + offset_[k];
        }
        if (!same_view(to, fly)) again = true;
        fly = to;
        put_ = to;
    }

    const float away = far_of(fly.pos, now.pos);
    const bool moved = !std::equal(at_, at_ + 3, now.pos) || !std::equal(to_, to_ + 3, now.dir) || std::fabs(away - away_) > 0.05f * away_;
    if (!told_ || moved) {
        std::copy_n(now.pos, 3, at_);
        std::copy_n(now.dir, 3, to_);
        away_ = away;
        view.set(std::make_shared<cr::WorldMarkerSet>(live_sign(now.pos, now.dir, away)));
        again = true;
    }
    if (!told_ || scale_ != f.scale) {
        cr::WorldMarkerLook look;
        look.chosen = 0;
        look.scale = scale_ = f.scale;
        view.set_look(look);
        view.show(true);
        again = true;
    }
    told_ = true;
    return again;
}

std::wstring MapWinLive::words() const {
    switch (state_) {
    case MapWinLiveState::Refused: return L"Windows did not let Castlemist listen to the game.";
    case MapWinLiveState::Never: return L"Start Guild Wars 2 and enter a map. Your place shows here a few seconds later.";
    case MapWinLiveState::Quiet: return L"The game is loading a map, or it was closed.";
    case MapWinLiveState::NoNames: return names_note_.empty() ? L"Finding out which map you are on\u2026" : utf8_to_wide(names_note_);
    case MapWinLiveState::Elsewhere:
        if (other_name_.empty()) return L"You are on another map (map " + std::to_wstring(map_id_) + L").";
        return L"You are on another map: " + utf8_to_wide(other_name_) + (other_file_ ? L"." : L". It has no map file of its own.");
    case MapWinLiveState::Here: break;
    }
    if (let_go_) return L"You moved the view. Click Move along to follow again.";
    switch (follow_) {
    case MapWinFollow::Show: return L"You are on this map.";
    case MapWinFollow::Along: return L"The view goes along with you.";
    default: return L"You see what your camera in the game sees.";
    }
}

int ask_follow(HWND owner, HWND button, const MapWinLive& live) {
    const HMENU menu = CreatePopupMenu();
    for (int k = 0; k < kMapWinFollows; ++k) {
        const auto f = static_cast<MapWinFollow>(k);
        AppendMenuW(menu, MF_STRING | (live.follow() == f ? MF_CHECKED : 0), static_cast<UINT_PTR>(k + 1), mapwin_follow_name(f));
    }
    if (live.other_file()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kFollowMenuOpen + 1, (L"Open " + utf8_to_wide(live.other_name())).c_str());
    }
    RECT r{};
    GetWindowRect(button, &r);
    const int got = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, r.left, r.bottom, 0, owner, nullptr);
    DestroyMenu(menu);
    return got - 1;
}

} // namespace castlemist::ui
