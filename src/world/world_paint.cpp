/// @file
/// @brief Draws the world map in tiles (castlemist/world/world_paint.h).

#include "castlemist/world/world_paint.h"

#include "castlemist/extract/pimg_paged.h"
#include "castlemist/format/map_pictures.h"
#include "castlemist/world/dat_read.h"
#include "content_packs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <set>

namespace castlemist::world {

namespace fmt = castlemist::format;
namespace ex = castlemist::extract;
using fmt::WorldRect;

int world_picture_set(double zoom) { return std::clamp(static_cast<int>(std::floor(zoom + 0.5)), 0, 3); }

int world_tile_level(double s) {
    if (!(s > 0)) return 0;
    return std::clamp(static_cast<int>(std::floor(std::log2(s) + 0.3)), 0, kWorldTopLevel);
}

WorldRect world_tile_rect(const WorldTile& t) {
    const double side = std::ldexp(kWorldTileSide, t.level);
    return {t.x * side, t.y * side, (t.x + 1) * side, (t.y + 1) * side};
}

std::vector<WorldTile> world_tiles_in(const WorldRect& bounds, const WorldRect& view, int set, int level) {
    std::vector<WorldTile> out;
    const WorldRect r{std::max(bounds.x0, view.x0), std::max(bounds.y0, view.y0), std::min(bounds.x1, view.x1), std::min(bounds.y1, view.y1)};
    if (r.empty()) return out;
    const double side = std::ldexp(kWorldTileSide, level);
    const int x0 = static_cast<int>(std::floor(r.x0 / side)), y0 = static_cast<int>(std::floor(r.y0 / side));
    const int x1 = static_cast<int>(std::ceil(r.x1 / side)), y1 = static_cast<int>(std::ceil(r.y1 / side));
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) out.push_back({set, level, x, y});
    const double cx = (view.x0 + view.x1) / 2 / side - 0.5, cy = (view.y0 + view.y1) / 2 / side - 0.5;
    std::stable_sort(out.begin(), out.end(), [&](const WorldTile& a, const WorldTile& b) {
        return std::hypot(a.x - cx, a.y - cy) < std::hypot(b.x - cx, b.y - cy);
    });
    return out;
}

void fill_outline(const std::vector<std::array<double, 2>>& c, uint32_t value, uint32_t* label, int w, int h) {
    if (c.size() < 3) return;
    double top = c[0][1], bottom = c[0][1];
    for (const auto& p : c) top = std::min(top, p[1]), bottom = std::max(bottom, p[1]);
    const int y0 = std::max(0, static_cast<int>(std::ceil(top - 0.5))), y1 = std::min(h, static_cast<int>(std::ceil(bottom - 0.5)));
    std::vector<double> cuts;
    for (int y = y0; y < y1; ++y) {
        const double at = y + 0.5;
        cuts.clear();
        for (size_t i = 0, j = c.size() - 1; i < c.size(); j = i++)
            if ((c[i][1] > at) != (c[j][1] > at)) cuts.push_back(c[i][0] + (at - c[i][1]) * (c[j][0] - c[i][0]) / (c[j][1] - c[i][1]));
        std::sort(cuts.begin(), cuts.end());
        for (size_t k = 0; k + 1 < cuts.size(); k += 2) {
            const int x0 = static_cast<int>(std::ceil(std::clamp(cuts[k], 0.0, double(w)) - 0.5)), x1 = static_cast<int>(std::ceil(std::clamp(cuts[k + 1], 0.0, double(w)) - 0.5));
            for (int x = std::max(0, x0); x < std::min(w, x1); ++x) label[size_t(y) * w + x] = value;
        }
    }
}

namespace {

constexpr int kSide = kWorldTileSide;
constexpr size_t kPixels = size_t{kSide} * kSide;

/// A place's or an area's outline on a floor, in units.
struct Shape {
    uint32_t place = 0, area = 0;   ///< both from 1; area 0: the map's whole rectangle
    WorldRect box;
    std::vector<std::array<double, 2>> outline;
};

WorldRect box_of(const std::vector<std::array<double, 2>>& c) {
    WorldRect b{c[0][0], c[0][1], c[0][0], c[0][1]};
    for (const auto& p : c) b = {std::min(b.x0, p[0]), std::min(b.y0, p[1]), std::max(b.x1, p[0]), std::max(b.y1, p[1])};
    return b;
}

void over(uint8_t* o, const uint8_t (&c)[3], uint32_t a) {
    for (int k = 0; k < 3; ++k) o[k] = static_cast<uint8_t>((o[k] * (255 - a) + c[k] * a + 127) / 255);
}

} // namespace

struct WorldPainter::State {
    std::shared_ptr<Gw2Dat> dat;
    std::shared_ptr<const fmt::WorldMap> map;
    ex::PagedSource source;
    std::mutex mutex;
    /// The pages of a picture; empty when it did not read. A few KB each.
    std::map<uint32_t, std::shared_ptr<const ex::PagedImage>> grids;
    std::map<size_t, std::shared_ptr<const std::vector<Shape>>> shapes;             // by floor
    std::map<uint32_t, std::shared_ptr<const std::vector<uint8_t>>> plains;         // 256 x 256 RGBA
    std::map<uint32_t, std::shared_ptr<const std::vector<MapAreaShape>>> areas;     // by map file

    State(std::shared_ptr<Gw2Dat> d, std::shared_ptr<const fmt::WorldMap> m) : dat(std::move(d)), map(std::move(m)), source(dat->file_info.file_path) {}

    /// The value @p cache has for @p key, or what @p make gives (made without the lock: two threads may both make it).
    template <class K, class V, class Make>
    std::shared_ptr<const V> kept(std::map<K, std::shared_ptr<const V>>& cache, K key, const Make& make) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (const auto it = cache.find(key); it != cache.end()) return it->second;
        }
        auto v = std::make_shared<V>();
        try {
            make(*v);
        } catch (const std::exception&) {
            *v = V{};
        }
        std::lock_guard<std::mutex> lock(mutex);
        return cache.try_emplace(key, std::move(v)).first->second;
    }

    std::shared_ptr<const ex::PagedImage> grid(uint32_t file, bool water) {
        return kept<uint32_t, ex::PagedImage>(grids, file, [&](ex::PagedImage& g) {
            const auto bytes = read_file_bytes(*dat, file);
            if (!bytes || !ex::parse_paged_image(*bytes, false, g) || !g.within_limits()) {
                g = {};
                return;
            }
            g.water = water;
            ex::paged_locate(g, *dat);
        });
    }

    std::shared_ptr<const std::vector<uint8_t>> plain(uint32_t file) {
        return kept<uint32_t, std::vector<uint8_t>>(plains, file, [&](std::vector<uint8_t>& px) {
            ex::PagedImage one;
            one.page_w = one.page_h = 256;
            one.cols = one.rows = 1;
            one.cells = {0};
            one.pages.push_back({});
            one.pages[0].file_id = file;
            ex::paged_locate(one, *dat);
            px.resize(256 * 256 * 4);
            if (!source.decode(one.pages[0], 256, 256, px.data())) px.clear();
        });
    }

    std::shared_ptr<const std::vector<Shape>> outlines(size_t floor) {
        return kept<size_t, std::vector<Shape>>(shapes, floor, [&](std::vector<Shape>& out) {
            const fmt::WorldFloor& f = map->floors[floor];
            for (size_t i = 0; i < f.places.size(); ++i) {
                const fmt::WorldPlace& p = f.places[i];
                if (!p.shown) continue;
                bool any = false;
                for (const uint32_t m : p.markers) {
                    const fmt::MapMarker& a = map->markers.all[m];
                    if (a.kind != fmt::MarkerKind::Area) continue;
                    Shape s{static_cast<uint32_t>(i + 1), m + 1, {}, {}};
                    for (const auto& c : a.outline) s.outline.push_back(p.to_world(c[0], c[1]));
                    s.box = box_of(s.outline);
                    out.push_back(std::move(s));
                    any = true;
                }
                if (any) continue;
                const WorldRect& w = p.world;
                out.push_back({static_cast<uint32_t>(i + 1), 0, w, {{w.x0, w.y0}, {w.x1, w.y0}, {w.x1, w.y1}, {w.x0, w.y1}}});
            }
        });
    }

    std::shared_ptr<const std::vector<MapAreaShape>> floor_shapes(uint32_t map_file) {
        return kept<uint32_t, std::vector<MapAreaShape>>(areas, map_file, [&](std::vector<MapAreaShape>& out) { out = read_map_areas(*dat, map_file); });
    }

    /// @brief Draws picture @p file, a pixel of which is 2^@p unit units, over @p out where the tile is.
    /// @p blend: over what is there, by its own alpha; else copied. Cells the picture does not have stay.
    bool draw(uint32_t file, int unit, bool water, bool blend, const WorldTile& tile, uint8_t* out, int& missing) {
        const auto g = grid(file, water);
        if (!g->valid()) {
            ++missing;
            return false;
        }
        const WorldRect r = world_tile_rect(tile);
        const double page_w = std::ldexp(g->page_w, unit), page_h = std::ldexp(g->page_h, unit);   // units
        const int shrink = std::max(0, tile.level - unit), grow = std::max(0, unit - tile.level);
        const int pw = std::max(1, g->page_w >> shrink), ph = std::max(1, g->page_h >> shrink);   // pixels
        std::vector<uint8_t> page(size_t(pw) * ph * 4), scratch;
        const int c0 = std::max(0, static_cast<int>(std::floor(r.x0 / page_w)) - g->grid_x0), c1 = std::min(g->cols, static_cast<int>(std::ceil(r.x1 / page_w)) - g->grid_x0);
        const int r0 = std::max(0, static_cast<int>(std::floor(r.y0 / page_h)) - g->grid_y0), r1 = std::min(g->rows, static_cast<int>(std::ceil(r.y1 / page_h)) - g->grid_y0);
        bool any = false;
        for (int row = r0; row < r1; ++row)
            for (int col = c0; col < c1; ++col) {
                if (!g->at(col, row)) continue;
                missing += source.render_cell(*g, col, row, pw, ph, page.data(), scratch).missing;
                any = true;
                // The page's first pixel in the tile, and a page pixel's size there.
                const double px = std::ldexp((col + g->grid_x0) * page_w - r.x0, -tile.level), py = std::ldexp((row + g->grid_y0) * page_h - r.y0, -tile.level);
                const double size_x = std::ldexp(page_w, -tile.level) / pw, size_y = std::ldexp(page_h, -tile.level) / ph;
                const int x0 = std::max(0, static_cast<int>(std::ceil(px - 0.5))), x1 = std::min(kSide, static_cast<int>(std::ceil(px + pw * size_x - 0.5)));
                const int y0 = std::max(0, static_cast<int>(std::ceil(py - 0.5))), y1 = std::min(kSide, static_cast<int>(std::ceil(py + ph * size_y - 0.5)));
                for (int y = y0; y < y1; ++y) {
                    const double sy = (y + 0.5 - py) / size_y;
                    for (int x = x0; x < x1; ++x) {
                        const double sx = (x + 0.5 - px) / size_x;
                        uint8_t* o = out + (size_t(y) * kSide + x) * 4;
                        uint8_t mixed[4];
                        const uint8_t* s;
                        if (!grow) {
                            s = page.data() + (size_t(std::min(ph - 1, int(sy))) * pw + std::min(pw - 1, int(sx))) * 4;
                        } else {   // between four pixels
                            const double fx = std::clamp(sx - 0.5, 0.0, pw - 1.0), fy = std::clamp(sy - 0.5, 0.0, ph - 1.0);
                            const int ax = int(fx), ay = int(fy), bx = std::min(pw - 1, ax + 1), by = std::min(ph - 1, ay + 1);
                            const double tx = fx - ax, ty = fy - ay;
                            for (int k = 0; k < 4; ++k) {
                                const auto at = [&](int cx, int cy) { return double(page[(size_t(cy) * pw + cx) * 4 + k]); };
                                mixed[k] = static_cast<uint8_t>((at(ax, ay) * (1 - tx) + at(bx, ay) * tx) * (1 - ty) + (at(ax, by) * (1 - tx) + at(bx, by) * tx) * ty + 0.5);
                            }
                            s = mixed;
                        }
                        if (blend) over(o, {s[0], s[1], s[2]}, s[3]);
                        else std::memcpy(o, s, 4);
                    }
                }
            }
        return any;
    }

    /// The picture of @p set and how many units one of its pixels is, as a power of two.
    static std::pair<uint32_t, int> picture(const fmt::WorldPictures& p, int set, int level, const int (&unit)[4]) {
        if (p.backdrop && (level >= 5 || !p.zoom[set])) return {p.backdrop, 5};
        return {p.zoom[set], unit[set]};
    }
};

WorldPainter::WorldPainter(std::shared_ptr<Gw2Dat> dat, std::shared_ptr<const fmt::WorldMap> map) : state_(std::make_unique<State>(std::move(dat), std::move(map))) {}
WorldPainter::~WorldPainter() = default;

bool WorldPainter::paint(size_t floor, const WorldTile& tile, const WorldLayers& layers, uint8_t* rgba, const std::atomic<bool>* cancel, int* missing) const {
    State& s = *state_;
    const fmt::WorldFloor& f = s.map->floors.at(floor);
    const WorldRect r = world_tile_rect(tile);
    const int set = std::clamp(tile.set, 0, 3);
    int lost = 0;
    const auto stopped = [&] { return cancel && cancel->load(); };
    const auto solid = [&](uint8_t* px) {
        for (size_t i = 0; i < kPixels; ++i) px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = 0, px[4 * i + 3] = 255;
    };

    // Which map and area each pixel is in, with one pixel more on each side for the borders.
    constexpr int kWide = kSide + 2;
    std::vector<uint32_t> in(size_t{kWide} * kWide, 0);
    const auto shapes = s.outlines(floor);
    const double unit = std::ldexp(1.0, tile.level);
    const auto to_pixels = [&](std::vector<std::array<double, 2>> c) {
        for (auto& p : c) p = {(p[0] - r.x0) / unit + 1, (p[1] - r.y0) / unit + 1};
        return c;
    };
    const WorldRect wide{r.x0 - unit, r.y0 - unit, r.x1 + unit, r.y1 + unit};
    for (size_t i = 0; i < shapes->size(); ++i)
        if ((*shapes)[i].box.meets(wide)) fill_outline(to_pixels((*shapes)[i].outline), static_cast<uint32_t>(i + 1), in.data(), kWide, kWide);
    const auto at = [&](int x, int y) { return in[size_t(y + 1) * kWide + (x + 1)]; };
    size_t inside = 0;
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) inside += at(x, y) != 0;

    // The land no map covers. A map's soft edge needs it too, so only a tile that is full goes without.
    solid(rgba);
    if (inside < kPixels) {
        const auto [file, u] = State::picture(f.painted, set, tile.level, {1, 1, 2, 3});
        if (file && f.number >= 0) {
            s.draw(file, u, false, false, tile, rgba, lost);
            for (size_t i = 0; i < kPixels; ++i) rgba[4 * i + 3] = 255;
        } else if (f.plain) {
            if (const auto px = s.plain(f.plain); !px->empty()) {
                for (int y = 0; y < kSide; ++y)
                    for (int x = 0; x < kSide; ++x) std::memcpy(rgba + (size_t(y) * kSide + x) * 4, px->data() + (size_t(y % 256) * 256 + x % 256) * 4, 3);
            }
        }
        if (stopped()) return false;
    }

    if (inside) {
        std::vector<uint8_t> land(kWorldTileBytes);
        solid(land.data());
        for (size_t i = 0; i < kPixels; ++i) land[4 * i + 3] = 0;   // no page: dry
        const auto [file, u] = State::picture(f.explored, set, tile.level, {0, 1, 2, 3});
        if (file) s.draw(file, u, true, false, tile, land.data(), lost);
        if (stopped()) return false;
        fmt::paint_map_water(land.data(), kPixels);
        if (layers.insides && tile.level <= 1) {
            std::set<uint32_t> done;   // maps that share a building
            for (const fmt::WorldPlace& p : f.places) {
                if (!p.shown || !p.world.meets(r)) continue;
                for (const fmt::WorldInside& b : p.insides) {
                    if (b.floor != f.number || !b.at.meets(r) || !done.insert(b.picture).second) continue;
                    s.draw(b.picture, -static_cast<int>(std::lround(std::log2(b.px_per_unit))), false, true, tile, land.data(), lost);
                    if (stopped()) return false;
                }
            }
        }
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x) {
                uint8_t* o = rgba + (size_t(y) * kSide + x) * 4;
                const uint8_t* l = land.data() + (size_t(y) * kSide + x) * 4;
                if (inside == kPixels) {
                    std::memcpy(o, l, 3);
                    continue;
                }
                uint32_t around = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) around += at(x + dx, y + dy) != 0;
                if (around) over(o, {l[0], l[1], l[2]}, around * 255 / 9);
            }
    }

    if (layers.shapes && tile.level <= 2) {
        std::set<uint32_t> done;
        for (const fmt::WorldPlace& p : f.places) {
            if (!p.shown || !p.world.meets(r) || !done.insert(p.map_file).second) continue;
            std::vector<uint32_t> on(in.size(), 0);
            std::vector<int32_t> floors{0};
            for (const MapAreaShape& a : *s.floor_shapes(p.map_file)) {
                std::vector<std::array<double, 2>> c;
                for (const auto& q : a.outline) c.push_back(p.to_world(q[0], q[1]));
                if (!box_of(c).meets(wide)) continue;
                floors.push_back(a.flags & 0x100 ? p.usual_floor : a.floor);
                fill_outline(to_pixels(std::move(c)), static_cast<uint32_t>(floors.size() - 1), on.data(), kWide, kWide);
            }
            if (floors.size() == 1) continue;
            const auto id = [&](int x, int y) { return on[size_t(y + 1) * kWide + (x + 1)]; };
            for (int y = 0; y < kSide; ++y)
                for (int x = 0; x < kSide; ++x) {
                    const uint32_t me = id(x, y);
                    const bool edge = me != id(x + 1, y) || me != id(x, y + 1) || me != id(x - 1, y) || me != id(x, y - 1);
                    if (!me && !edge) continue;
                    const int32_t level = floors[me ? me : std::max({id(x + 1, y), id(x, y + 1), id(x - 1, y), id(x, y - 1)})];
                    static constexpr uint8_t kBelow[3] = {90, 160, 255}, kHere[3] = {255, 200, 80}, kAbove[3] = {255, 120, 200};
                    over(rgba + (size_t(y) * kSide + x) * 4, level == f.number ? kHere : level == 2 ? kAbove : kBelow, edge ? 230 : 60);
                }
            if (stopped()) return false;
        }
    }

    if (layers.borders) {
        const auto place = [&](int x, int y) { const uint32_t i = at(x, y); return i ? (*shapes)[i - 1].place : 0; };
        for (int y = 0; y < kSide; ++y)
            for (int x = 0; x < kSide; ++x) {
                const uint32_t me = at(x, y), right = at(x + 1, y), down = at(x, y + 1), left = at(x - 1, y), up = at(x, y - 1);
                if (me == right && me == down && me == left && me == up) continue;
                static constexpr uint8_t kGold[3] = {224, 193, 112}, kWhite[3] = {255, 255, 255};
                const uint32_t p = place(x, y);
                uint8_t* o = rgba + (size_t(y) * kSide + x) * 4;
                if (p != place(x + 1, y) || p != place(x, y + 1) || p != place(x - 1, y) || p != place(x, y - 1)) over(o, kGold, 220);
                else if (tile.level <= 3 && (me != right || me != down)) over(o, kWhite, 110);
            }
    }
    if (missing) *missing += lost;
    return !stopped();
}

bool WorldPainter::paint_piece(size_t floor, const WorldRect& at, int set, int level, const WorldLayers& layers, unsigned threads,
                               std::vector<uint8_t>& rgba, int& width, int& height, int* missing) const {
    const double unit = std::ldexp(1.0, level);
    const int x0 = static_cast<int>(std::floor(at.x0 / unit)), y0 = static_cast<int>(std::floor(at.y0 / unit));
    width = std::max(1, static_cast<int>(std::ceil(at.x1 / unit)) - x0);
    height = std::max(1, static_cast<int>(std::ceil(at.y1 / unit)) - y0);
    rgba.assign(size_t(width) * height * 4, 0);
    const std::vector<WorldTile> tiles = world_tiles_in(at, at, set, level);
    std::atomic<int> lost{0};
    side_by_side(tiles.size(), threads, {}, [&](size_t i) {
        std::vector<uint8_t> px(kWorldTileBytes);
        int gone = 0;
        paint(floor, tiles[i], layers, px.data(), nullptr, &gone);
        lost += gone;
        const int tx = tiles[i].x * kSide - x0, ty = tiles[i].y * kSide - y0;
        const int a = std::max(0, -tx), b = std::min(kSide, width - tx);
        for (int y = std::max(0, -ty); y < std::min(kSide, height - ty); ++y)
            if (b > a) std::memcpy(rgba.data() + (size_t(ty + y) * width + tx + a) * 4, px.data() + (size_t(y) * kSide + a) * 4, size_t(b - a) * 4);
    });
    if (missing) *missing += lost;
    return true;
}

} // namespace castlemist::world
