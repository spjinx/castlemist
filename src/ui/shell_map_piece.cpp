/// @file
/// @brief Map Window > Export a piece (castlemist/ui/shell_map_piece.h).

#include "castlemist/ui/shell_map_piece.h"

#include "castlemist/native/gw2dat.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/format/world_map.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/homestead_lookup.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/world_map.h"
#include "castlemist/world/world_paint.h"

#include "detail/map_window_loader.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace castlemist::ui::shell {
namespace {

namespace cw = castlemist::world;

constexpr double kGripPx = 6;            ///< how near to an edge the mouse takes it
constexpr double kNearest = 0.5;         ///< map units for one pixel, as close as it goes
constexpr double kSmallest = 4;          ///< a rectangle's shortest side, map units

std::string short_number(double v) {
    char b[32];
    std::snprintf(b, sizeof b, v < 9.95 ? "%.1f" : "%.0f", v);
    return b;
}

std::string things(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

} // namespace

// ------------------------------------------------------------- the chooser --

void PieceChooser::set_map(const float bounds[4]) {
    std::copy(bounds, bounds + 4, map_);
    show_all();
}

void PieceChooser::resize(double w, double h) {
    if (w == w_ && h == h_) return;
    const bool first = !ready();
    const double x = map_x(w_ / 2), y = map_y(h_ / 2);
    w_ = w;
    h_ = h;
    if (first) return show_all();
    left_ = x - w_ / 2 * scale_;
    top_ = y + h_ / 2 * scale_;
    keep_view();
}

PieceChooser::Rect PieceChooser::view() const {
    return {float(left_), float(top_ - h_ * scale_), float(left_ + w_ * scale_), float(top_)};
}

/// Never farther out than the whole map, and never off it.
void PieceChooser::keep_view() {
    if (!ready()) return;
    const double mw = map_[2] - map_[0], mh = map_[3] - map_[1];
    const double widest = std::max(mw / w_, mh / h_) * 1.04;
    if (scale_ > widest) {
        const double x = map_x(w_ / 2), y = map_y(h_ / 2);
        scale_ = widest;
        left_ = x - w_ / 2 * scale_;
        top_ = y + h_ / 2 * scale_;
    }
    const double vw = w_ * scale_, vh = h_ * scale_, rim = 24 * scale_;
    left_ = vw >= mw ? map_[0] - (vw - mw) / 2 : std::clamp(left_, map_[0] - rim, map_[2] - vw + rim);
    top_ = vh >= mh ? map_[3] + (vh - mh) / 2 : std::clamp(top_, map_[1] + vh - rim, map_[3] + rim);
}

void PieceChooser::show_all() {
    if (!ready()) return;
    scale_ = 1e30;
    left_ = top_ = 0;
    const double mw = map_[2] - map_[0], mh = map_[3] - map_[1];
    scale_ = std::max(mw / w_, mh / h_) * 1.04;
    keep_view();
}

void PieceChooser::show_rect() {
    if (!ready() || !rect_) return;
    const Rect& r = *rect_;
    scale_ = std::max({(double(r[2]) - r[0]) / w_ * 1.7, (double(r[3]) - r[1]) / h_ * 1.7, kNearest});
    left_ = (double(r[0]) + r[2]) / 2 - w_ / 2 * scale_;
    top_ = (double(r[1]) + r[3]) / 2 + h_ / 2 * scale_;
    keep_view();
}

void PieceChooser::zoom(double notches, double px, double py) {
    if (!ready()) return;
    const double x = map_x(px), y = map_y(py);
    scale_ = std::max(kNearest, scale_ * std::pow(1.25, -notches));
    left_ = x - px * scale_;
    top_ = y + py * scale_;
    keep_view();
}

void PieceChooser::pan(double dx, double dy) {
    if (!ready()) return;
    left_ -= dx * scale_;
    top_ += dy * scale_;
    keep_view();
}

PieceChooser::Grip PieceChooser::grip(double px, double py) const {
    if (!ready()) return Grip::None;
    if (!rect_) return Grip::Outside;
    const double x0 = px_x((*rect_)[0]), x1 = px_x((*rect_)[2]), y0 = px_y((*rect_)[3]), y1 = px_y((*rect_)[1]);
    if (px < x0 - kGripPx || px > x1 + kGripPx || py < y0 - kGripPx || py > y1 + kGripPx) return Grip::Outside;
    // A small rectangle keeps a middle to move it by.
    const double gx = std::min(kGripPx, (x1 - x0) / 4), gy = std::min(kGripPx, (y1 - y0) / 4);
    const bool w = px < x0 + gx, e = px > x1 - gx, n = py < y0 + gy, s = py > y1 - gy;
    if (n) return w ? Grip::NW : e ? Grip::NE : Grip::N;
    if (s) return w ? Grip::SW : e ? Grip::SE : Grip::S;
    return w ? Grip::W : e ? Grip::E : Grip::Inside;
}

void PieceChooser::press(double px, double py) {
    held_ = grip(px, py);
    before_ = rect_;
    from_[0] = map_x(px);
    from_[1] = map_y(py);
    moved_ = false;
}

void PieceChooser::move(double px, double py) {
    if (held_ == Grip::None) return;
    const double x = map_x(px), y = map_y(py), dx = x - from_[0], dy = y - from_[1];
    if (!moved_ && std::hypot(dx, dy) < 3 * scale_) return;   // a click is no rectangle
    moved_ = true;
    if (held_ == Grip::Outside || !before_) {
        set_rect({float(std::min(from_[0], x)), float(std::min(from_[1], y)), float(std::max(from_[0], x)), float(std::max(from_[1], y))});
        return;
    }
    Rect r = *before_;
    if (held_ == Grip::Inside) {
        const double mx = std::clamp(dx, map_[0] - r[0], map_[2] - r[2]), my = std::clamp(dy, map_[1] - r[1], map_[3] - r[3]);
        r = {float(r[0] + mx), float(r[1] + my), float(r[2] + mx), float(r[3] + my)};
    } else {
        const Grip g = held_;
        if (g == Grip::W || g == Grip::NW || g == Grip::SW) r[0] = float(r[0] + dx);
        if (g == Grip::E || g == Grip::NE || g == Grip::SE) r[2] = float(r[2] + dx);
        if (g == Grip::S || g == Grip::SW || g == Grip::SE) r[1] = float(r[1] + dy);
        if (g == Grip::N || g == Grip::NW || g == Grip::NE) r[3] = float(r[3] + dy);
        if (r[0] > r[2]) std::swap(r[0], r[2]);   // pulled over the other edge
        if (r[1] > r[3]) std::swap(r[1], r[3]);
    }
    set_rect(r);
}

void PieceChooser::release() { held_ = Grip::None; }

bool PieceChooser::set_rect(const Rect& in) {
    Rect r = in;
    for (size_t k = 0; k < 2; ++k) {
        const double lo = map_[k], hi = map_[k + 2];
        if (!(hi > lo) || r[k] >= hi || r[k + 2] <= lo) return false;
        double a = std::round(std::max<double>(r[k], lo)), b = std::round(std::min<double>(r[k + 2], hi));
        if (b - a < kSmallest) {
            a = std::clamp(a, lo, std::max(lo, hi - kSmallest));
            b = std::min(a + kSmallest, hi);
        }
        r[k] = float(a);
        r[k + 2] = float(b);
    }
    rect_ = r;
    return true;
}

void PieceChooser::around(double x, double y, double size) {
    const double at[2] = {x, y};
    Rect r{};
    for (size_t k = 0; k < 2; ++k) {
        const double side = std::min(size, map_[k + 2] - map_[k]);
        const double lo = std::clamp(at[k] - side / 2, map_[k], map_[k + 2] - side);
        r[k] = float(lo);
        r[k + 2] = float(lo + side);
    }
    set_rect(r);
}

// ------------------------------------------------------------- the drawing --

std::vector<uint8_t> draw_map_from_above(const cw::WorldScene& scene, const cw::PieceRect& view, int w, int h) {
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
    const auto put = [&](int x, int y, float r, float g, float b) {
        uint8_t* p = &px[(size_t(y) * size_t(w) + size_t(x)) * 4];
        p[0] = uint8_t(std::clamp(r, 0.f, 255.f));
        p[1] = uint8_t(std::clamp(g, 0.f, 255.f));
        p[2] = uint8_t(std::clamp(b, 0.f, 255.f));
        p[3] = 255;
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) put(x, y, 34, 37, 42);
    const double sx = (double(view[2]) - view[0]) / w, sy = (double(view[3]) - view[1]) / h;
    if (!(sx > 0) || !(sy > 0)) return px;
    const auto col = [&](double x) { return (x - view[0]) / sx; };
    const auto row = [&](double y) { return (view[3] - y) / sy; };

    for (const cw::TerrainChunk& c : scene.terrain.chunks) {
        const int n = c.samples, q = n - 1;
        if (q < 1 || c.heights.size() != size_t(n) * size_t(n)) continue;
        const int x0 = std::max(0, int(std::ceil(col(c.rect[0]) - 0.5))), x1 = std::min(w, int(std::ceil(col(c.rect[2]) - 0.5)));
        const int y0 = std::max(0, int(std::ceil(row(c.rect[3]) - 0.5))), y1 = std::min(h, int(std::ceil(row(c.rect[1]) - 0.5)));
        const double tx = (double(c.rect[2]) - c.rect[0]) / q, ty = (double(c.rect[3]) - c.rect[1]) / q;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                const double fx = std::clamp((view[0] + (x + 0.5) * sx - c.rect[0]) / tx, 0.0, q - 1e-6);
                const double fy = std::clamp((c.rect[3] - (view[3] - (y + 0.5) * sy)) / ty, 0.0, q - 1e-6);
                const int i = int(fx), j = int(fy);
                if (cw::terrain_tile_is_hole(c, i, j)) continue;
                const float a = float(fx - i), b = float(fy - j);
                const float* p = &c.heights[size_t(j) * size_t(n) + size_t(i)];
                const float nw = p[0], ne = p[1], sw = p[n], se = p[n + 1];
                // Up is -z. The light comes from the north-west, as on paper maps.
                const float z = (nw * (1 - a) + ne * a) * (1 - b) + (sw * (1 - a) + se * a) * b;
                const float east = -((ne - nw) * (1 - b) + (se - sw) * b) / float(tx), south = -((sw - nw) * (1 - a) + (se - ne) * a) / float(ty);
                const float len = std::sqrt(east * east + south * south + 1);
                const float shade = std::clamp((east * 0.5f + south * 0.5f + 0.75f) / len, 0.05f, 1.3f);
                if (scene.water.hasPlane && z > scene.water.planeZ) {
                    const float deep = std::clamp((z - scene.water.planeZ) / 1500, 0.f, 1.f);
                    const float k = 0.8f + 0.25f * shade;
                    put(x, y, (74 - 34 * deep) * k, (118 - 44 * deep) * k, (150 - 46 * deep) * k);
                } else {
                    const float high = std::clamp((scene.water.planeZ - z) / 6000, 0.f, 1.f);
                    const float steep = std::clamp((1 - 1 / len) * 2.2f, 0.f, 1.f);
                    const float r = (128 + 40 * high) * (1 - steep) + 132 * steep, g = (138 + 26 * high) * (1 - steep) + 124 * steep;
                    const float bl = (104 + 44 * high) * (1 - steep) + 112 * steep;
                    put(x, y, r * (0.35f + 0.75f * shade), g * (0.35f + 0.75f * shade), bl * (0.35f + 0.75f * shade));
                }
            }
    }
    // A dot is as large as a small prop up close, and never less than a pixel.
    const auto dot = [&](const float world[16], double units, float r, float g, float b, float strength) {
        const double cx = col(world[12]), cy = row(world[13]), half = std::clamp(units / sx / 2, 0.5, 4.0);
        for (int y = int(std::floor(cy - half + 0.5)); y < cy + half - 0.5 + 1e-9 || y == int(std::floor(cy - half + 0.5)); ++y)
            for (int x = int(std::floor(cx - half + 0.5)); x < cx + half - 0.5 + 1e-9 || x == int(std::floor(cx - half + 0.5)); ++x) {
                if (x < 0 || y < 0 || x >= w || y >= h) continue;
                const uint8_t* p = &px[(size_t(y) * size_t(w) + size_t(x)) * 4];
                put(x, y, p[0] + (r - p[0]) * strength, p[1] + (g - p[1]) * strength, p[2] + (b - p[2]) * strength);
            }
    };
    for (const cw::ZoneInstance& z : scene.zones.instances) dot(z.world, 40, 66, 104, 56, 0.45f);
    for (const cw::PropInstance& p : scene.props) dot(p.world, 60, 236, 196, 122, 0.75f);
    return px;
}

uint64_t piece_disk_bytes(const cw::PieceCounts& n, bool fbx) {
    // Measured on pieces and whole maps: 0.5 to 2 times what the export takes. Textures are shared, the more the
    // larger the piece, so that part grows slower than the number of models.
    const double textures = 2.6e6 * std::pow(double(n.models), 0.9);
    const double shapes = 0.35e6 * double(n.models);
    const double ground = 0.9e6 * double(n.tiles) / 1024 + 110.0 * double(n.plants);
    const double sky = 5e7;   // and what the ground is painted with
    return uint64_t(textures * (fbx ? 2 : 1) + shapes * (fbx ? 2.6 : 1) + ground + sky);   // the .fbx have the textures beside them once more
}

std::string piece_size_text(const cw::PieceRect& r) {
    const double m = cw::kMapUnitsPerMetre;
    return short_number((double(r[2]) - r[0]) / m) + " x " + short_number((double(r[3]) - r[1]) / m) + " m";
}

// ---------------------------------------------------------------- the tool --

struct MapPieceTool::Impl {
    /// All the worker has read of the map; nothing changes it any more.
    struct Read {
        std::shared_ptr<Gw2Dat> dat;
        cw::WorldScene scene;
        std::string problem;
    };
    struct World {   ///< the game's own picture of the map
        std::shared_ptr<const format::WorldMap> map;
        std::unique_ptr<cw::WorldPainter> painter;
        format::WorldSpot spot;
    };
    struct Wanted {
        std::optional<cw::PieceRect> count;
        std::optional<cw::PieceRect> view;
        int w = 0, h = 0;
        bool drawing = false;
    };

    std::mutex mutex;
    std::condition_variable more;
    std::atomic<bool> quit{false};
    Wanted wanted;                              // under the lock, as the rest
    std::shared_ptr<Read> read;                 // once
    std::shared_ptr<const MapPieceTool::View> view;
    std::optional<cw::PieceCounts> counts;
    std::optional<bool> picture;                // whether the game has one; said once

    /// The worker ends at its next step; it has its own share of this, so nobody waits for it.
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            quit = true;
        }
        more.notify_all();
    }

    static std::shared_ptr<Read> read_map(const std::string& path, uint32_t file, const std::string& words,
                                          const std::shared_ptr<const cw::HomesteadPlan>& homestead, const std::atomic<bool>& quit) {
        auto r = std::make_shared<Read>();
        try {
            const auto tpl = tpl::get_or_auto_load();
            if (!tpl) throw std::runtime_error("the struct template (gw2_packfile.json) is missing.");
            r->dat = std::make_shared<Gw2Dat>();
            load_dat_file(*r->dat, path);
            r->scene = cw::load_world(*r->dat, file, *tpl);
            std::string why;
            if (!quit && !cw::keep_state(r->scene, *r->dat, words, why, 8, [&] { return quit.load(); }) && !quit) throw std::runtime_error(why);
            if (homestead) cw::place_homestead(*homestead, r->scene);
            if (!r->scene.hasBounds) throw std::runtime_error("the map does not say how large it is.");
        } catch (const std::exception& e) {
            r->problem = std::string("This map could not be read: ") + e.what();
        }
        return r;
    }

    static std::shared_ptr<World> read_world(const std::shared_ptr<Gw2Dat>& dat, uint32_t file, const std::atomic<bool>& quit) {
        try {
            auto w = std::make_shared<World>();
            w->map = std::make_shared<const format::WorldMap>(cw::read_world_map(*dat, 6, [&] { return quit.load(); }));
            if (quit) return nullptr;
            // The archive lists a file under each of its ids; a map is named by one of them.
            for (const uint32_t id : [&] {
                     std::vector<uint32_t> ids = {file};
                     for (const uint32_t other : get_by_file_id(*dat, get_by_base_id(*dat, file))) ids.push_back(other);
                     return ids;
                 }()) {
                w->spot = format::world_place_of_file(*w->map, id);
                if (w->spot.place >= 0) break;
            }
            if (w->spot.floor < 0 || w->spot.place < 0) return nullptr;
            const format::WorldFloor& f = w->map->floors[size_t(w->spot.floor)];
            const format::WorldPlace& p = f.places[size_t(w->spot.place)];
            if (p.world.empty() || !p.shown || !(f.explored.any() || f.painted.any())) return nullptr;
            w->painter = std::make_unique<cw::WorldPainter>(dat, w->map);
            return w;
        } catch (const std::exception&) {
            return nullptr;   // the drawing is there
        }
    }

    static std::shared_ptr<const View> paint(const World& w, const Wanted& want) {
        const format::WorldPlace& p = w.map->floors[size_t(w.spot.floor)].places[size_t(w.spot.place)];
        const cw::PieceRect& v = *want.view;
        const auto a = p.to_world(v[0], v[3]), b = p.to_world(v[2], v[1]);
        const double per_px = (b[0] - a[0]) / want.w;
        const int level = cw::world_tile_level(per_px);
        const double unit = std::ldexp(1.0, level);
        auto out = std::make_shared<View>();
        const format::WorldRect at{std::floor(a[0] / unit) * unit, std::floor(a[1] / unit) * unit, std::ceil(b[0] / unit) * unit, std::ceil(b[1] / unit) * unit};
        w.painter->paint_piece(size_t(w.spot.floor), at, cw::world_picture_set(format::world_zoom(per_px)), level, {}, 4, out->rgba, out->w, out->h);
        const auto c = p.to_ground(at.x0, at.y0), d = p.to_ground(at.x0 + out->w * unit, at.y0 + out->h * unit);
        out->at = {float(c[0]), float(d[1]), float(d[0]), float(c[1])};
        return out;
    }

    void work(std::string path, uint32_t file, std::string words, std::shared_ptr<const cw::HomesteadPlan> homestead) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const std::shared_ptr<Read> r = read_map(path, file, words, homestead, quit);
        {
            std::lock_guard<std::mutex> lock(mutex);
            read = r;
        }
        if (!r->problem.empty()) return;
        std::shared_ptr<World> world;
        bool asked = false;
        for (;;) {
            Wanted w;
            {
                std::unique_lock<std::mutex> lock(mutex);
                more.wait(lock, [&] { return quit || wanted.count || wanted.view || !asked; });
                if (quit) return;
                std::swap(w, wanted);
            }
            try {
                if (w.count) {
                    const cw::PieceCounts n = cw::count_piece(r->scene, *w.count);
                    std::lock_guard<std::mutex> lock(mutex);
                    if (!wanted.count) counts = n;
                }
                if (w.view) {
                    std::shared_ptr<const View> v;
                    if (!w.drawing && world) {
                        v = paint(*world, w);
                    } else {
                        auto drawn = std::make_shared<View>();
                        drawn->at = *w.view;
                        drawn->w = w.w;
                        drawn->h = w.h;
                        drawn->rgba = draw_map_from_above(r->scene, *w.view, w.w, w.h);
                        v = std::move(drawn);
                    }
                    std::lock_guard<std::mutex> lock(mutex);
                    if (!wanted.view) view = std::move(v);
                } else if (!w.count && !asked) {   // last of all: the drawing shows meanwhile
                    asked = true;
                    world = read_world(r->dat, file, quit);
                    std::lock_guard<std::mutex> lock(mutex);
                    picture = world != nullptr;
                }
            } catch (const std::exception&) {}   // no memory for a picture: the last one stays
        }
    }
};

MapPieceTool::MapPieceTool(uint32_t map_file, Host host) : host_(std::move(host)), file_(map_file), impl_(std::make_shared<Impl>()) {}
MapPieceTool::~MapPieceTool() { impl_->stop(); }

void MapPieceTool::start() {
    started_ = true;
    const std::string path = host_.dat_path ? host_.dat_path() : std::string();
    words_ = host_.words ? host_.words(file_) : std::string();
    homestead_ = host_.homestead ? host_.homestead(file_) : nullptr;
    if (path.empty()) {
        problem_ = "Open Gw2.dat first.";
        return emit(State);
    }
    impl_->stop();
    impl_ = std::make_shared<Impl>();
    reading_ = true;
    ready_ = has_picture_ = false;
    counts_.reset();
    problem_.clear();
    std::thread([impl = impl_, path, file = file_, words = words_, homestead = homestead_] {
        MapWinLiveThread live;   // the application's shutdown waits for it
        impl->work(path, file, words, homestead);
    }).detach();
    emit(State);
}

void MapPieceTool::tick() {
    if (!started_) return;
    // Another festival was picked, or another layout opened: read again, the rectangle stays.
    if (!reading_ && problem_.empty() &&
        ((host_.words && host_.words(file_) != words_) || (host_.homestead && host_.homestead(file_) != homestead_)))
        return start();
    unsigned changed = 0;
    std::shared_ptr<Impl::Read> read;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        read = std::exchange(impl_->read, nullptr);
        if (impl_->view) view_ = std::exchange(impl_->view, nullptr), changed |= Picture;
        if (impl_->counts) {
            counts_ = std::exchange(impl_->counts, std::nullopt);
            counting_ = false;
            changed |= Counts;
        }
        if (impl_->picture) {
            has_picture_ = *std::exchange(impl_->picture, std::nullopt);
            changed |= State;
        }
    }
    if (read) {
        reading_ = false;
        problem_ = read->problem;
        ready_ = problem_.empty();
        changed |= State;
        if (ready_) {
            if (!read->scene.terrain.chunks.empty()) {
                const cw::TerrainChunk& c = read->scene.terrain.chunks.front();
                square_ = c.samples > 1 ? (c.rect[2] - c.rect[0]) / float(c.samples - 1) : 0;
            }
            if (!chooser.rect()) chooser.set_map(read->scene.bounds);
            view_changed();
            rect_changed();
        }
    }
    if ((changed & State) && has_picture_ && !drawing_) view_changed();
    if (changed) emit(changed);
}

void MapPieceTool::view_changed() {
    if (!ready_ || !chooser.ready()) return;
    const world::PieceRect v = chooser.view();
    const double s = chooser.scale();
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->wanted.view = v;
        impl_->wanted.w = std::clamp(int(std::lround((v[2] - v[0]) / s * pixel_ratio)), 1, 4096);
        impl_->wanted.h = std::clamp(int(std::lround((v[3] - v[1]) / s * pixel_ratio)), 1, 4096);
        impl_->wanted.drawing = drawing();
    }
    impl_->more.notify_all();
}

void MapPieceTool::rect_changed() {
    if (!ready_ || !chooser.rect()) return;
    counting_ = true;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->wanted.count = *chooser.rect();
        impl_->counts.reset();
    }
    impl_->more.notify_all();
}

bool MapPieceTool::around_camera(double metres) {
    float pos[3] = {};
    if (!ready_ || !(metres > 0) || !host_.camera || !host_.camera(file_, pos)) return false;
    chooser.around(pos[0], pos[1], metres * world::kMapUnitsPerMetre);
    chooser.show_rect();
    view_changed();
    rect_changed();
    emit(State | Counts);
    return true;
}

void MapPieceTool::set_drawing(bool on) {
    if (drawing_ == on) return;
    drawing_ = on;
    view_changed();
    emit(State);
}

std::string MapPieceTool::title() const {
    const std::string name = host_.map_name ? host_.map_name(file_) : std::string();
    return name.empty() ? "Map " + std::to_string(file_) : name;
}

std::string MapPieceTool::holds_text() const {
    if (!chooser.rect()) return "";
    if (!counts_) return "Counting...";
    if (counts_->empty()) return "Nothing is here.";
    std::string s = things(counts_->props, "prop", "props");
    if (counts_->plants) s += " and " + things(counts_->plants, "plant", "plants");
    return s + ", " + things(counts_->models, "model", "models");
}

std::string MapPieceTool::disk_text() const {
    if (!chooser.rect() || !counts_ || counts_->empty()) return "";
    const double mb = double(piece_disk_bytes(*counts_, true)) / 1e6;
    if (mb >= 1000) return "About " + short_number(mb / 1000) + " GB on disk";
    const double step = mb >= 200 ? 50 : 10;   // no more exact than it is
    return "About " + short_number(std::max(step, std::round(mb / step) * step)) + " MB on disk";
}

std::string MapPieceTool::cut_text() const {
    std::string s = "A thing that stands in the piece comes whole. The ground is cut at the edge.";
    if (square_ > 0)
        s += " Unity's Terrain can only leave out whole ground squares (" + short_number(square_ / world::kMapUnitsPerMetre) +
             " m), so there it ends at the next one.";
    return s;
}

std::string MapPieceTool::status() const {
    if (!problem_.empty()) return problem_;
    if (reading_) return "Reading the map...";
    if (host_.exporting && host_.exporting()) return "A map export is running. The main window shows how far it is.";
    if (!chooser.rect()) return "Draw a rectangle on the map.";
    if (counts_ && counts_->empty()) return "There is nothing in this piece of the map.";
    return "";
}

bool MapPieceTool::can_export() const {
    return ready_ && chooser.rect() && !chooser.held() && !counting_ && counts_ && !counts_->empty() && !(host_.exporting && host_.exporting());
}

void MapPieceTool::export_piece(bool to_middle, bool unity) {
    if (can_export() && host_.start_export) host_.start_export(file_, *chooser.rect(), to_middle, unity);
}

} // namespace castlemist::ui::shell
