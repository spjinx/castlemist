/// @file
/// @brief The model of Tools > World map (castlemist/ui/shell_world_map.h).

#include "castlemist/ui/shell_world_map.h"

#include "castlemist/format/map_names.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/shell_catalog.h"

#include "detail/app_state.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>

namespace castlemist::ui::shell {

namespace fmt = castlemist::format;
namespace cw = castlemist::world;
using fmt::MarkerKind;
using fmt::WorldRect;
using Clock = std::chrono::steady_clock;

namespace {

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

/// How strong a marker or a point's name is on a floor it is not on: the game's own number.
constexpr float kOtherFloor = 0.4f;
constexpr int kNoMarker = -1;
/// The coarsest tiles, which stay for as long as the floor does.
constexpr int kBaseLevel = 6;

uint32_t icon_of(const fmt::MapMarker& m) { return m.icon ? m.icon : fmt::marker_kind_icon(m.kind); }

/// "1-15" with a proper dash; "" when the game says none.
std::string levels(const fmt::WorldPlace& p) {
    if (!p.level_max || !p.level_min) return {};   // 0 to 80 is every city and battle ground: it says nothing
    return p.level_min == p.level_max ? std::to_string(p.level_max) : std::to_string(p.level_min) + "\xe2\x80\x93" + std::to_string(p.level_max);
}

/// "Map, levels 1-15", "Map, level 80" or "Map".
std::string map_line(const fmt::WorldPlace& p) {
    const std::string l = levels(p);
    return l.empty() ? "Map" : (p.level_min == p.level_max ? "Map, level " : "Map, levels ") + l;
}

std::string place_name(const fmt::WorldPlace& p) { return p.name.empty() ? "Map " + std::to_string(p.map_id) : p.name; }

std::string marker_name(const fmt::MapMarker& m) { return m.name.empty() ? fmt::marker_kind_name(m.kind) : m.name; }

std::string number(double v) { return std::to_string(static_cast<long long>(std::llround(v))); }

constexpr const char* kDot = "  \xe2\x80\xa2  ";

constexpr uint32_t kSpotPicture = UINT32_MAX;   // no file has this number
constexpr double kSpotSide = 12;                // pixels

/// A green dot in a dark ring in a white one: it shows on snow, sea and forest.
WorldMapTool::Picture spot_picture() {
    constexpr int kSide = 48;
    WorldMapTool::Picture out{kSide, kSide, std::vector<uint8_t>(size_t{kSide} * kSide * 4)};
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) {
            const double r = std::hypot(x + 0.5 - kSide / 2.0, y + 0.5 - kSide / 2.0) / (kSide / 2.0);
            if (r > 1) continue;
            const std::array<uint8_t, 3> c = r > 0.86 ? std::array<uint8_t, 3>{255, 255, 255} : r > 0.62 ? std::array<uint8_t, 3>{16, 40, 24} : std::array<uint8_t, 3>{70, 225, 110};
            uint8_t* p = out.px.data() + (static_cast<size_t>(y) * kSide + static_cast<size_t>(x)) * 4;
            std::copy(c.begin(), c.end(), p);
            p[3] = 255;
        }
    return out;
}

/// The layers that make a difference at @p level (world_paint.cpp).
uint8_t layer_bits(const cw::WorldLayers& l, int level) {
    return static_cast<uint8_t>((l.insides && level <= 1 ? 1 : 0) | (l.borders ? 2 : 0) | (l.shapes && level <= 2 ? 4 : 0));
}

} // namespace

// ------------------------------------------------------------------ the view --

double farthest_scale(const WorldRect& b, double w, double h) {
    if (w <= 0 || h <= 0 || b.empty()) return fmt::world_scale(3);
    return std::max(fmt::world_scale(3), std::max(b.width() / w, b.height() / h) * 1.04);
}

WorldView inside_bounds(WorldView v, const WorldRect& b) {
    const double w = v.w * v.scale, h = v.h * v.scale;
    v.x = w >= b.width() ? (b.x0 + b.x1 - w) / 2 : std::clamp(v.x, b.x0, b.x1 - w);
    v.y = h >= b.height() ? (b.y0 + b.y1 - h) / 2 : std::clamp(v.y, b.y0, b.y1 - h);
    return v;
}

WorldView zoomed(WorldView v, double notches, double px, double py, const WorldRect& b) {
    const double wx = v.x + px * v.scale, wy = v.y + py * v.scale;
    v.scale = std::clamp(fmt::world_scale(fmt::world_zoom(v.scale) - notches * fmt::kWorldNotch), kNearestScale, farthest_scale(b, v.w, v.h));
    v.x = wx - px * v.scale;
    v.y = wy - py * v.scale;
    return inside_bounds(v, b);
}

WorldView showing(WorldView v, const WorldRect& at, const WorldRect& b) {
    if (v.w <= 0 || v.h <= 0) return v;
    v.scale = std::clamp(std::max(at.width() / v.w, at.height() / v.h) * 1.15, kNearestScale, farthest_scale(b, v.w, v.h));
    v.x = (at.x0 + at.x1 - v.w * v.scale) / 2;
    v.y = (at.y0 + at.y1 - v.h * v.scale) / 2;
    return inside_bounds(v, b);
}

// ----------------------------------------------------------- names and markers --

void world_signs(const fmt::WorldMap& map, size_t floor, const WorldRect& at, double scale, const WorldShow& show,
                 std::vector<WorldText>& texts, std::vector<WorldIcon>& icons) {
    texts.clear();
    icons.clear();
    if (floor >= map.floors.size()) return;
    const fmt::WorldFloor& f = map.floors[floor];
    const double zoom = fmt::world_zoom(scale), shrink = fmt::world_name_size(scale, fmt::kKeepsWorldName);
    constexpr float kLeast = 0.01f;   // the game draws nothing weaker
    constexpr float kLeastName = 8;   // smaller ones can't be read
    // Farther out than the game goes, the signs would only be a carpet of dots.
    const float least_sign = scale > fmt::world_scale(3) * 1.01 ? 16.0f : 4.0f;

    if (show.names)
        for (size_t i = 0; i < f.labels.size(); ++i) {
            const fmt::WorldLabel& l = f.labels[i];
            const float s = fmt::world_strength(l.seen, zoom);
            if (s < kLeast || !at.holds(l.x, l.y)) continue;
            const bool of_map = l.kind == fmt::WorldLabel::Kind::Map, of_region = l.kind == fmt::WorldLabel::Kind::Region;
            WorldText t;
            t.id = uint64_t{1} << 40 | i;
            t.kind = of_map ? WorldText::Kind::Map : of_region ? WorldText::Kind::Region : WorldText::Kind::World;
            t.text = l.name;
            t.x = l.x;
            t.y = l.y;
            t.strength = s;
            t.size = static_cast<float>((of_map ? 20 : of_region ? 28 : 40) * fmt::world_name_size(scale, of_map ? fmt::kKeepsMapName : fmt::kKeepsWorldName));
            if (t.kind == WorldText::Kind::World) t.size = std::max(t.size, 16.0f);   // the game never goes out so far
            if (t.size < kLeastName) continue;
            if (of_map && l.place >= 0) t.sub = levels(f.places[static_cast<size_t>(l.place)]);
            texts.push_back(std::move(t));
        }

    std::set<uint32_t> done;   // maps can share a marker
    for (size_t p = 0; p < f.places.size(); ++p) {
        const fmt::WorldPlace& place = f.places[p];
        if (!place.shown || !place.world.meets(at)) continue;
        const auto add = [&](uint32_t index, bool here) {
            const fmt::MapMarker& m = map.markers.all[index];
            const bool this_floor = here && (m.floor == fmt::MapMarker::kAnyFloor || m.floor == f.number);
            const float s = fmt::world_strength(m.seen, zoom) * (this_floor ? 1 : kOtherFloor);
            if (s < kLeast || !done.insert(index).second) return;
            if (m.kind == MarkerKind::Area) {
                if (!show.names || !show.kinds[static_cast<size_t>(MarkerKind::Area)] || !here || m.name.empty()) return;
                double x = 0, y = 0;   // the game's place for it: the mean of the corners, and the shift
                for (const auto& c : m.outline) x += c[0], y += c[1];
                const double n = static_cast<double>(m.outline.size());
                const auto spot = place.to_world(x / n, y / n);
                if (!at.holds(spot[0] + m.shift[0], spot[1] + m.shift[1])) return;
                WorldText t;
                t.id = uint64_t{2} << 40 | index;
                t.kind = WorldText::Kind::Area;
                t.text = m.name;
                t.x = spot[0] + m.shift[0];
                t.y = spot[1] + m.shift[1];
                t.size = static_cast<float>(16 * fmt::world_name_size(scale, fmt::kKeepsAreaName));
                t.strength = s;
                if (t.size >= kLeastName) texts.push_back(std::move(t));
                return;
            }
            const auto spot = place.to_world(m.pos[0], m.pos[1]);
            if (!show.kinds[static_cast<size_t>(m.kind)] || !at.holds(spot[0], spot[1])) return;
            const bool way = m.kind == MarkerKind::Waypoint;
            const float side = static_cast<float>((way ? 64 * fmt::world_marker_size(zoom) : 32) * shrink);
            if (side < least_sign) return;
            icons.push_back({index, static_cast<int>(p), icon_of(m), spot[0], spot[1], side, s});
            if (m.kind != MarkerKind::Landmark || !show.names || m.name.empty()) return;
            WorldText t;   // under its sign, which would cover it
            t.id = uint64_t{3} << 40 | index;
            t.kind = WorldText::Kind::Point;
            t.text = m.name;
            t.x = spot[0] + m.shift[0];
            t.y = spot[1] + m.shift[1] + (side / 2 + 7) * scale;
            t.size = static_cast<float>(13 * fmt::world_name_size(scale, fmt::kKeepsPointName));
            t.strength = s;
            if (t.size >= kLeastName) texts.push_back(std::move(t));
        };
        for (const uint32_t i : place.markers) add(i, true);
        for (const uint32_t i : place.elsewhere) add(i, false);
    }
    // Waypoints on top of the rest, as in the game; the order is the same at every turn.
    std::stable_sort(icons.begin(), icons.end(), [&](const WorldIcon& a, const WorldIcon& b) {
        const auto rank = [&](const WorldIcon& i) { return std::pair(map.markers.all[i.marker].kind == MarkerKind::Waypoint, i.marker); };
        return rank(a) < rank(b);
    });
}

// ------------------------------------------------------------------ search --

WorldSearch::WorldSearch(const fmt::WorldMap& map) {
    std::set<uint32_t> maps, done;
    for (const fmt::WorldFloor& f : map.floors)
        for (const fmt::WorldPlace& p : f.places)
            if (p.shown) maps.insert(p.map_id);
    for (const uint32_t id : maps) {
        const fmt::WorldSpot at = fmt::world_place_of(map, id);
        if (at.floor < 0) continue;
        const fmt::WorldFloor& f = map.floors[static_cast<size_t>(at.floor)];
        const fmt::WorldPlace& p = f.places[static_cast<size_t>(at.place)];
        if (!p.name.empty()) {
            all_.push_back({{p.name, map_line(p), at.floor, at.place, kNoMarker}, lower_text(p.name), 0});
        }
        const auto add = [&](uint32_t i) {
            const fmt::MapMarker& m = map.markers.all[i];
            if (m.name.empty() || m.kind == MarkerKind::Heart || !done.insert(i).second) return;   // a heart's text is a sentence
            WorldFound found{m.name, std::string(fmt::marker_kind_name(m.kind)) + ", " + place_name(p), at.floor, at.place, static_cast<int>(i)};
            if (m.floor != fmt::MapMarker::kAnyFloor && m.floor != f.number)   // the floor of the same world it is on
                for (size_t k = 0; k < map.floors.size(); ++k) {
                    const fmt::WorldFloor& other = map.floors[k];
                    if (other.number != m.floor || other.width != f.width) continue;
                    const auto it = std::find_if(other.places.begin(), other.places.end(), [&](const fmt::WorldPlace& q) { return q.shown && q.map_id == id; });
                    if (it == other.places.end()) continue;
                    found.floor = static_cast<int>(k);
                    found.place = static_cast<int>(it - other.places.begin());
                    break;
                }
            all_.push_back({std::move(found), lower_text(m.name), m.kind == MarkerKind::Area ? 1 : 2});
        };
        for (const uint32_t i : p.markers) add(i);
        for (const uint32_t i : p.elsewhere) add(i);
    }
    std::stable_sort(all_.begin(), all_.end(), [](const One& a, const One& b) { return std::tie(a.rank, a.key) < std::tie(b.rank, b.key); });
}

std::vector<WorldFound> WorldSearch::find(const std::string& typed, size_t most) const {
    std::vector<std::string> words;
    std::string word;
    for (const char c : lower_text(typed) + " ") {
        if (c != ' ') word += c;
        else if (!word.empty()) words.push_back(std::exchange(word, {}));
    }
    std::vector<WorldFound> out, rest;
    if (words.empty()) return out;
    for (const One& o : all_) {
        if (!std::all_of(words.begin(), words.end(), [&](const std::string& w) { return o.key.find(w) != std::string::npos; })) continue;
        const bool starts = o.key.compare(0, words[0].size(), words[0]) == 0;
        if (std::vector<WorldFound>& to = starts ? out : rest; to.size() < most) to.push_back(o.what);
    }
    for (size_t i = 0; i < rest.size() && out.size() < most; ++i) out.push_back(std::move(rest[i]));
    return out;
}

// ------------------------------------------------------------------ the workers --

struct WorldMapTool::Impl {
    using Make = std::function<std::shared_ptr<void>(std::vector<uint8_t>&&)>;
    /// Everything of one open archive.
    struct World {
        std::shared_ptr<const fmt::WorldMap> map;
        std::unique_ptr<cw::WorldPainter> painter;
        std::map<uint32_t, Picture> pictures;
        WorldSearch search;
        std::vector<fmt::WorldChoice> worlds;
        std::string problem;
    };
    struct Kept {
        std::shared_ptr<void> made;
        uint64_t used = 0;
    };

    // Shared with the workers, under the lock.
    std::mutex mutex;
    std::condition_variable more;
    bool quit = false;
    std::shared_ptr<World> read;        // the reader's result, once
    std::vector<TileKey> wanted;        // the first one last: taken from the back
    std::map<TileKey, std::shared_ptr<std::atomic<bool>>> doing;
    std::vector<Tile> done;

    std::shared_ptr<World> world;
    std::vector<std::thread> threads;
    std::thread reader;
    std::atomic<bool> stop{false};
    std::map<TileKey, Kept> kept;
    std::vector<TileKey> target;        // what the view needs, whole
    uint64_t turn = 0;

    ~Impl() {
        stop = true;
        {
            std::lock_guard<std::mutex> lock(mutex);
            quit = true;
            for (auto& [key, cancel] : doing) *cancel = true;
        }
        more.notify_all();
        if (reader.joinable()) reader.join();
        for (std::thread& t : threads) t.join();
    }

    /// The reader's whole work.
    void read_world(const std::string& path, const decltype(Host::picture)& picture) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const auto w = std::make_shared<World>();
        try {
            auto dat = std::make_shared<Gw2Dat>();
            load_dat_file(*dat, path);
            const auto map = std::make_shared<const fmt::WorldMap>(cw::read_world_map(*dat, 6, [&] { return stop.load(); }));
            w->problem = map->error;
            if (!map->floors.empty() && !stop) {
                w->worlds = fmt::world_choices(*map);
                w->search = WorldSearch(*map);
                std::set<uint32_t> files;
                for (const fmt::MapMarker& m : map->markers.all)
                    if (const uint32_t f = icon_of(m)) files.insert(f);
                for (const uint32_t f : files) {
                    if (stop || !picture) break;
                    try {
                        if (Picture p = picture(*dat, f, 64); !p.px.empty()) w->pictures.emplace(f, std::move(p));
                    } catch (const std::exception&) {}   // that sign has no picture
                }
                w->map = map;
                w->painter = std::make_unique<cw::WorldPainter>(dat, map);
            }
        } catch (const std::exception& e) {
            w->problem = std::string("The world map could not be read: ") + e.what();
        }
        std::lock_guard<std::mutex> lock(mutex);
        read = w;
    }

    void draw(const Make& make) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            TileKey key;
            const auto cancel = std::make_shared<std::atomic<bool>>(false);
            {
                std::unique_lock<std::mutex> lock(mutex);
                more.wait(lock, [&] { return quit || !wanted.empty(); });
                if (quit) return;
                key = wanted.back();
                wanted.pop_back();
                doing[key] = cancel;
            }
            std::shared_ptr<void> made;
            try {
                std::vector<uint8_t> px(cw::kWorldTileBytes);
                const cw::WorldLayers layers{(key.layers & 1) != 0, (key.layers & 2) != 0, (key.layers & 4) != 0};
                if (world->painter->paint(static_cast<size_t>(key.floor), key.tile, layers, px.data(), cancel.get())) made = make(std::move(px));
            } catch (const std::exception&) {}   // asked again when the view moves
            std::lock_guard<std::mutex> lock(mutex);
            doing.erase(key);
            if (made) done.push_back({key, std::move(made)});
        }
    }
};

// ------------------------------------------------------------------ the tool --

WorldMapTool::WorldMapTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {}
WorldMapTool::~WorldMapTool() = default;

void WorldMapTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

/// Another archive is open: its world takes this one's place, at the same spot when it has the floor.
void WorldMapTool::read_again() {
    if (map_ && floor_ >= 0) {
        const fmt::WorldFloor& f = map_->floors[static_cast<size_t>(floor_)];
        back_ = Back{f.number, f.width, f.name, view_};
    }
    impl_ = std::make_unique<Impl>();   // its threads end first: they use the lists
    map_.reset();
    worlds_.clear();
    search_ = {};
    found_.clear();
    pictures_.clear();
    texts_.clear();
    icons_.clear();
    signs_of_ = {};
    picked_ = {};
    pointed_.clear();
    problem_.clear();
    here_ = {};
    world_ = 0;
    floor_ = -1;
    missing_ = 0;
    times_ = {};
    reading_ = false;
    dirty_ = false;
    emit(Archive | Tiles | Signs | Card | Floors | Found | Here);
    start();
}

void WorldMapTool::come_back() {
    const std::optional<Back> back = std::exchange(back_, std::nullopt);
    if (!back) return pick_world(0);
    for (const fmt::WorldChoice& w : worlds_)
        for (const auto& c : w.floors) {
            const fmt::WorldFloor& f = map_->floors[c.index];
            if (f.number != back->number || f.width != back->width || f.name != back->name) continue;
            pick_floor(static_cast<int>(c.index));
            if (back->view.w > 0) look_at(back->view.x + back->view.w * back->view.scale / 2, back->view.y + back->view.h * back->view.scale / 2, back->view.scale);
            return;
        }
    pick_world(0);
}

void WorldMapTool::start() {
    started_ = Clock::now();
    archive_ = host_.archive ? host_.archive() : 0;
    const std::string path = host_.dat_path ? host_.dat_path() : std::string();
    if (path.empty()) {
        problem_ = "Open Gw2.dat first: the world map comes from it.";
        return emit(Status);
    }
    reading_ = true;
    emit(Status);
    impl_->reader = std::thread([impl = impl_.get(), path, picture = host_.picture] { impl->read_world(path, picture); });
}

WorldRect WorldMapTool::bounds() const {
    if (!map_ || floor_ < 0) return {0, 0, 81920, 114688};
    return map_->floors[static_cast<size_t>(floor_)].view;
}

bool WorldMapTool::tick() {
    if (host_.archive && host_.archive() != archive_) read_again();
    unsigned changed = 0;
    std::vector<Tile> done;
    std::shared_ptr<Impl::World> read;
    bool waiting = false;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        read = std::exchange(impl_->read, nullptr);
        // A few at a time: each is a megabyte for the graphics card.
        auto& from = impl_->done;
        const auto end = from.begin() + static_cast<ptrdiff_t>(std::min<size_t>(from.size(), 4));
        done.assign(std::make_move_iterator(from.begin()), std::make_move_iterator(end));
        from.erase(from.begin(), end);
        waiting = !from.empty() || !impl_->wanted.empty() || !impl_->doing.empty();
    }
    for (Tile& t : done) {
        impl_->kept[t.key] = {std::move(t.made), ++impl_->turn};
        ++times_.tiles;
        dirty_ = true;
        changed |= Tiles;
    }
    if (read) {
        reading_ = false;
        times_.read = ms_since(started_);
        impl_->reader.join();
        problem_ = read->problem;
        changed |= Status;
        if (read->map) {
            impl_->world = read;
            map_ = read->map;
            worlds_ = std::move(read->worlds);
            search_ = std::move(read->search);
            pictures_ = std::move(read->pictures);
            for (int i = 0; i < 4; ++i) impl_->threads.emplace_back([impl = impl_.get(), make = host_.tile] { impl->draw(make); });
            changed |= Floors;
            if (!typed_.empty()) search(typed_);
            if (go_to_camera_) show_camera();
            if (floor_ < 0) come_back();
            back_.reset();
            pictures_[kSpotPicture] = spot_picture();
        }
    }
    if (spots_due_ && map_ && view_.w > 0) go_to_spots();
    if (map_ && ms_since(looked_) > 100) {
        looked_ = Clock::now();
        HereMark now;
        if (const std::optional<Camera> c = host_.camera ? host_.camera() : std::nullopt) {
            const auto at = camera_spot(*c);
            now.any = at && at->first.floor == floor_;
            now.elsewhere = !now.any;
            if (now.any) {
                now.x = at->second[0];
                now.y = at->second[1];
                now.degrees = std::atan2(c->ahead[0], c->ahead[1]) * 180 / 3.14159265358979;
            }
        }
        if (!(now == here_)) here_ = now, changed |= Here;
    }
    if (dirty_) plan();
    if (map_ && times_.first == 0 && !impl_->kept.empty()) times_.first = ms_since(started_);
    if (map_ && times_.sharp == 0 && missing_ == 0 && !impl_->target.empty()) times_.sharp = ms_since(started_);
    if (changed) emit(changed);
    return reading_ || waiting || missing_ > 0;
}

/// What the view needs, in the order it should come; and lets go of what is over the limit.
void WorldMapTool::plan() {
    dirty_ = false;
    impl_->target.clear();
    missing_ = 0;
    if (!map_ || floor_ < 0 || view_.w <= 0 || view_.h <= 0) return;
    const fmt::WorldFloor& f = map_->floors[static_cast<size_t>(floor_)];
    const WorldRect whole{0, 0, f.width, f.height}, seen = view_.rect();
    const int level = cw::world_tile_level(view_.scale / dpi_), set = cw::world_picture_set(view_.zoom());
    std::vector<TileKey> want;
    std::set<TileKey> asked;
    const auto ask = [&](const cw::WorldTile& t) {
        const TileKey k{floor_, t, layer_bits(show_.layers, t.level)};
        const auto it = impl_->kept.find(k);
        if (it != impl_->kept.end()) it->second.used = ++impl_->turn;
        else if (asked.insert(k).second) want.push_back(k);
        return std::pair(k, it != impl_->kept.end());
    };
    // The whole floor, coarse, stands in for everything.
    for (const auto& t : cw::world_tiles_in(whole, whole, 3, kBaseLevel)) ask(t);
    for (const auto& t : cw::world_tiles_in(whole, seen, set, level)) {
        const auto [k, here] = ask(t);
        impl_->target.push_back(k);
        missing_ += !here;
    }
    // A strip around the view, so that a drag finds it there.
    const double strip = std::ldexp(cw::kWorldTileSide, level) * 0.6;
    for (const auto& t : cw::world_tiles_in(whole, {seen.x0 - strip, seen.y0 - strip, seen.x1 + strip, seen.y1 + strip}, set, level)) ask(t);

    const size_t most = std::max(kTileBytes / cw::kWorldTileBytes, impl_->target.size() + 24);
    if (impl_->kept.size() > most) {
        std::vector<std::pair<uint64_t, TileKey>> old;
        for (const auto& [k, v] : impl_->kept) old.emplace_back(v.used, k);
        std::sort(old.begin(), old.end());
        old.resize(impl_->kept.size() - most);
        for (const auto& [used, k] : old) impl_->kept.erase(k);
    }
    times_.bytes = impl_->kept.size() * cw::kWorldTileBytes;
    times_.most_bytes = std::max(times_.most_bytes, times_.bytes);
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        for (auto& [k, cancel] : impl_->doing)
            if (!asked.count(k)) *cancel = true;
        // What is being drawn, or waits to be taken in, is not drawn twice.
        for (const auto& [k, cancel] : impl_->doing)
            if (!*cancel) asked.erase(k);
        for (const Tile& t : impl_->done) asked.erase(t.key);
        impl_->wanted.clear();
        for (auto it = want.rbegin(); it != want.rend(); ++it)
            if (asked.count(*it)) impl_->wanted.push_back(*it);
    }
    impl_->more.notify_all();
}

std::vector<WorldMapTool::Tile> WorldMapTool::tiles() const {
    std::vector<Tile> out;
    if (!map_ || floor_ < 0 || impl_->target.empty()) return out;
    const TileKey& like = impl_->target[0];
    const std::set<TileKey> target(impl_->target.begin(), impl_->target.end());
    const WorldRect seen = view_.rect();
    std::vector<WorldRect> holes;
    for (const TileKey& k : impl_->target)
        if (!impl_->kept.count(k)) holes.push_back(cw::world_tile_rect(k.tile));
    const double strip = std::ldexp(cw::kWorldTileSide, like.tile.level) * 0.6;
    const WorldRect wide{seen.x0 - strip, seen.y0 - strip, seen.x1 + strip, seen.y1 + strip};
    for (const auto& [k, v] : impl_->kept) {
        if (k.floor != floor_) continue;
        const WorldRect r = cw::world_tile_rect(k.tile);
        const bool alike = k.tile.level == like.tile.level && k.tile.set == like.tile.set && k.layers == like.layers;
        // Others only where a tile of the view is still on its way.
        const bool use = k.tile.level == kBaseLevel || (alike && r.meets(wide)) ||
                         (r.meets(seen) && std::any_of(holes.begin(), holes.end(), [&](const WorldRect& h) { return h.meets(r); }));
        if (use) out.push_back({k, v.made});
    }
    std::stable_sort(out.begin(), out.end(), [&](const Tile& a, const Tile& b) {
        return std::pair(-a.key.tile.level, target.count(a.key)) < std::pair(-b.key.tile.level, target.count(b.key));
    });
    return out;
}

const WorldMapTool::Picture* WorldMapTool::icon(uint32_t file) const {
    const auto it = pictures_.find(file);
    return it == pictures_.end() ? nullptr : &it->second;
}

namespace {

/// @p from fitted into a square of @p side pixels, colours times alpha.
std::vector<float> fitted(const WorldMapTool::Picture& from, int side) {
    std::vector<float> out(static_cast<size_t>(side) * static_cast<size_t>(side) * 4);
    if (from.w <= 0 || from.h <= 0 || from.px.size() < static_cast<size_t>(from.w) * static_cast<size_t>(from.h) * 4) return out;
    const double step = static_cast<double>(std::max(from.w, from.h)) / side;   // source pixels in one of ours
    const double left = (from.w - side * step) / 2, top = (from.h - side * step) / 2;
    const int fine = std::clamp(static_cast<int>(std::ceil(step)), 1, 8);
    const auto add = [&](int x, int y, double part, float* to) {
        if (x < 0 || y < 0 || x >= from.w || y >= from.h || part <= 0) return;
        const uint8_t* p = from.px.data() + (static_cast<size_t>(y) * static_cast<size_t>(from.w) + static_cast<size_t>(x)) * 4;
        const float a = p[3] / 255.0f * static_cast<float>(part);
        for (int c = 0; c < 3; ++c) to[c] += static_cast<float>(p[c]) * a;
        to[3] += a;
    };
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            float* to = out.data() + (static_cast<size_t>(y) * static_cast<size_t>(side) + static_cast<size_t>(x)) * 4;
            for (int j = 0; j < fine; ++j)
                for (int i = 0; i < fine; ++i) {
                    const double sx = left + (x + (i + 0.5) / fine) * step - 0.5, sy = top + (y + (j + 0.5) / fine) * step - 0.5;
                    const int ix = static_cast<int>(std::floor(sx)), iy = static_cast<int>(std::floor(sy));
                    const double fx = sx - ix, fy = sy - iy, part = 1.0 / (fine * fine);
                    add(ix, iy, (1 - fx) * (1 - fy) * part, to);
                    add(ix + 1, iy, fx * (1 - fy) * part, to);
                    add(ix, iy + 1, (1 - fx) * fy * part, to);
                    add(ix + 1, iy + 1, fx * fy * part, to);
                }
        }
    return out;
}

}  // namespace

WorldSignSheet paint_signs(const std::vector<WorldIcon>& icons, const std::map<uint32_t, WorldMapTool::Picture>& pictures, double units_per_pixel, double pixels_per_px) {
    struct Sign {
        const std::vector<float>* px;
        int x, y, side;
        float strength;
    };
    WorldSignSheet out;
    std::map<std::pair<uint32_t, int>, std::vector<float>> made;
    std::vector<Sign> signs;
    const auto pixel = [&](double units) { return static_cast<int>(std::lround(units / units_per_pixel)); };
    int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
    for (const WorldIcon& i : icons) {
        const auto from = pictures.find(i.file);
        if (from == pictures.end()) continue;
        const int side = std::max(1, static_cast<int>(std::lround(i.side * pixels_per_px)));
        const auto [it, fresh] = made.try_emplace({i.file, side});
        if (fresh) it->second = fitted(from->second, side);
        const Sign s{&it->second, pixel(i.x) - side / 2, pixel(i.y) - side / 2, side, i.strength};
        x0 = std::min(x0, s.x), y0 = std::min(y0, s.y), x1 = std::max(x1, s.x + side), y1 = std::max(y1, s.y + side);
        signs.push_back(s);
    }
    if (signs.empty()) return out;
    out.w = x1 - x0;
    out.h = y1 - y0;
    out.at = {x0 * units_per_pixel, y0 * units_per_pixel, x1 * units_per_pixel, y1 * units_per_pixel};
    out.px.assign(static_cast<size_t>(out.w) * static_cast<size_t>(out.h) * 4, 0);
    for (const Sign& s : signs)
        for (int y = 0; y < s.side; ++y) {
            const float* from = s.px->data() + static_cast<size_t>(y) * static_cast<size_t>(s.side) * 4;
            uint8_t* to = out.px.data() + (static_cast<size_t>(s.y - y0 + y) * static_cast<size_t>(out.w) + static_cast<size_t>(s.x - x0)) * 4;
            for (int x = 0; x < s.side; ++x, from += 4, to += 4) {
                const float a = from[3] * s.strength;
                if (a <= 0.002f) continue;
                const float below = to[3] / 255.0f * (1 - a), all = a + below;
                for (int c = 0; c < 3; ++c) to[c] = static_cast<uint8_t>(std::min(255.0f, (from[c] * s.strength + to[c] * below) / all + 0.5f));
                to[3] = static_cast<uint8_t>(std::min(255.0f, all * 255 + 0.5f));
            }
        }
    return out;
}

WorldSignSheet WorldMapTool::sign_sheet() const { return paint_signs(icons_, pictures_, view_.scale / dpi_, dpi_); }

/// False when what is there still holds: a drag moves them with the map.
bool WorldMapTool::signs() {
    if (!map_ || floor_ < 0) return false;
    WorldRect at = view_.rect();
    if (signs_of_.map == map_ && signs_of_.floor == floor_ && signs_of_.scale == view_.scale && signs_of_.dpi == dpi_ && signs_of_.show == show_ && at.x0 >= signs_of_.at.x0 &&
        at.y0 >= signs_of_.at.y0 && at.x1 <= signs_of_.at.x1 && at.y1 <= signs_of_.at.y1)
        return false;
    // More than the view, so that a drag finds them there.
    const double mx = at.width() * 0.25, my = at.height() * 0.25;
    at = {at.x0 - mx, at.y0 - my, at.x1 + mx, at.y1 + my};
    signs_of_ = {map_, floor_, view_.scale, dpi_, show_, at};
    world_signs(*map_, static_cast<size_t>(floor_), at, view_.scale, show_, texts_, icons_);
    add_spots(at);
    return true;
}

/// The view, or what it shows, is another one.
void WorldMapTool::moved(unsigned also) {
    plan();
    if (signs()) also |= Signs;
    emit(View | Tiles | also);
    if (mouse_in_) point(mouse_[0], mouse_[1], true);
}

void WorldMapTool::resize(double w, double h, double pixels_per_px) {
    if (w <= 0 || h <= 0 || (w == view_.w && h == view_.h && pixels_per_px == dpi_)) return;
    const bool first = view_.w <= 0;
    const double cx = view_.x + view_.w * view_.scale / 2, cy = view_.y + view_.h * view_.scale / 2;
    view_.w = w;
    view_.h = h;
    dpi_ = pixels_per_px > 0 ? pixels_per_px : 1;
    if (first) return show_all();
    look_at(cx, cy, view_.scale);
}

void WorldMapTool::drag(double dx, double dy) {
    view_.x -= dx * view_.scale;
    view_.y -= dy * view_.scale;
    view_ = inside_bounds(view_, bounds());
    glide_ = false;
    moved();
}

void WorldMapTool::zoom(double notches, double px, double py) {
    const WorldView to = zoomed(view_, notches, px, py, bounds());
    if (to.scale == view_.scale) return;
    // At the world's edge another spot than the mouse's stands still: the one both views have in one place.
    const double by = view_.scale - to.scale;
    anchor_ = {std::clamp((to.x - view_.x) / by, 0.0, view_.w), std::clamp((to.y - view_.y) / by, 0.0, view_.h)};
    view_ = to;
    glide_ = true;
    moved();
}

void WorldMapTool::show_all() {
    view_ = showing(view_, bounds(), bounds());
    glide_ = false;
    moved();
}

void WorldMapTool::look_at(double x, double y, double scale) {
    view_.scale = std::clamp(scale, kNearestScale, farthest_scale(bounds(), view_.w, view_.h));
    view_.x = x - view_.w * view_.scale / 2;
    view_.y = y - view_.h * view_.scale / 2;
    view_ = inside_bounds(view_, bounds());
    glide_ = false;
    moved();
}

void WorldMapTool::pick_world(int w) {
    if (w < 0 || w >= static_cast<int>(worlds_.size()) || worlds_[static_cast<size_t>(w)].floors.empty()) return;
    const auto& floors = worlds_[static_cast<size_t>(w)].floors;
    const auto ground = std::find_if(floors.begin(), floors.end(), [](const auto& f) { return f.main && f.order == 0; });
    // Without a ground floor: the one with the most maps.
    const auto most = std::max_element(floors.begin(), floors.end(), [&](const auto& a, const auto& b) { return map_->floors[a.index].shown() < map_->floors[b.index].shown(); });
    pick_floor(static_cast<int>((ground != floors.end() ? ground : most)->index));
}

void WorldMapTool::pick_floor(int floor) {
    if (!map_ || floor < 0 || floor >= static_cast<int>(map_->floors.size()) || floor == floor_) return;
    const fmt::WorldFloor& f = map_->floors[static_cast<size_t>(floor)];
    const bool same_world = floor_ >= 0 && map_->floors[static_cast<size_t>(floor_)].width == f.width;
    floor_ = floor;
    for (size_t w = 0; w < worlds_.size(); ++w)
        if (std::any_of(worlds_[w].floors.begin(), worlds_[w].floors.end(), [&](const auto& c) { return static_cast<int>(c.index) == floor; })) world_ = static_cast<int>(w);
    picked_ = {};
    looked_ = {};
    glide_ = false;
    view_ = same_world ? inside_bounds(view_, bounds()) : showing(view_, bounds(), bounds());
    // A floor of a few maps: go where they are, when none of them is in view.
    WorldRect all;
    bool in_view = false;
    for (const fmt::WorldPlace& p : f.places) {
        if (!p.shown) continue;
        const WorldRect& r = p.world;
        all = all.empty() ? r : WorldRect{std::min(all.x0, r.x0), std::min(all.y0, r.y0), std::max(all.x1, r.x1), std::max(all.y1, r.y1)};
        in_view |= r.meets(view_.rect());
    }
    if (!all.empty() && f.shown() < 20 && (!in_view || !same_world)) view_ = showing(view_, all, bounds());
    moved(Floors | Card);
}

void WorldMapTool::set_show(const WorldShow& show) {
    if (show == show_) return;
    show_ = show;
    moved(Floors);
}

std::string WorldMapTool::where(double x, double y) const {
    std::string s = number(x) + ", " + number(y);
    const fmt::WorldFloor& f = map_->floors[static_cast<size_t>(floor_)];
    const int p = fmt::world_place_at(*map_, f, x, y);
    if (p < 0) return s;
    const fmt::WorldPlace& place = f.places[static_cast<size_t>(p)];
    s += kDot + place_name(place);
    const auto g = place.to_ground(x, y);
    if (const int a = fmt::marker_area_at(map_->markers.all, place.markers, static_cast<float>(g[0]), static_cast<float>(g[1])); a >= 0)
        if (const std::string& name = map_->markers.all[static_cast<size_t>(a)].name; !name.empty()) s += kDot + name;
    return s;
}

int WorldMapTool::icon_at(double px, double py) const {
    int hit = -1;
    double best = 1e9;
    for (size_t i = 0; i < icons_.size(); ++i) {
        const WorldIcon& c = icons_[i];
        const double d = std::hypot((c.x - view_.x) / view_.scale - px, (c.y - view_.y) / view_.scale - py);
        if (d <= std::max(8.0, c.side * 0.3) && d < best) best = d, hit = static_cast<int>(i);
    }
    return hit;
}

void WorldMapTool::point(double px, double py, bool in) {
    mouse_ = {px, py};
    mouse_in_ = in;
    const int hit = in && map_ ? icon_at(px, py) : -1;
    pointed_.clear();
    if (hit >= 0) {
        const WorldIcon& i = icons_[static_cast<size_t>(hit)];
        pointed_ = i.spot >= 0 ? spots_.name : marker_name(map_->markers.all[i.marker]);
    }
    emit(Status);
}

void WorldMapTool::pick_place(int place, int marker, double x, double y) {
    const fmt::WorldFloor& f = map_->floors[static_cast<size_t>(floor_)];
    const fmt::WorldPlace& p = f.places[static_cast<size_t>(place)];
    picked_ = {};
    picked_.any = true;
    picked_.place = place;
    picked_.marker = marker;
    picked_.x = x;
    picked_.y = y;
    picked_.can_open = p.map_file != 0 && p.map_file != fmt::kDummyMapFile;
    if (marker >= 0) {
        const fmt::MapMarker& m = map_->markers.all[static_cast<size_t>(marker)];
        picked_.title = marker_name(m);
        picked_.line = (m.name.empty() ? std::string() : std::string(fmt::marker_kind_name(m.kind)) + ", ") + place_name(p);
        picked_.link = fmt::marker_chat_link(m);
        if (m.kind == MarkerKind::Vista && picked_.can_open) picked_.vista = m.id;
        if (m.level && m.kind == MarkerKind::Heart) picked_.more = "Level " + std::to_string(m.level);
        if (m.floor != fmt::MapMarker::kAnyFloor && m.floor != f.number)
            for (const auto& c : worlds_[static_cast<size_t>(world_)].floors)
                if (c.main && map_->floors[c.index].number == m.floor) picked_.more = c.order == 0 ? "On the ground floor" : "On floor " + c.name;
    } else {
        picked_.title = place_name(p);
        picked_.line = map_line(p);
        const auto g = p.to_ground(x, y);
        if (const int a = fmt::marker_area_at(map_->markers.all, p.markers, static_cast<float>(g[0]), static_cast<float>(g[1])); a >= 0)
            picked_.more = map_->markers.all[static_cast<size_t>(a)].name;
    }
    emit(Card);
}

void WorldMapTool::click(double px, double py) {
    if (!map_ || floor_ < 0) return;
    if (const int hit = icon_at(px, py); hit >= 0) {
        const WorldIcon c = icons_[static_cast<size_t>(hit)];
        if (c.spot >= 0) return pick_spot(static_cast<size_t>(c.spot));
        return pick_place(c.place, static_cast<int>(c.marker), c.x, c.y);
    }
    const double x = view_.x + px * view_.scale, y = view_.y + py * view_.scale;
    const int p = fmt::world_place_at(*map_, map_->floors[static_cast<size_t>(floor_)], x, y);
    if (p < 0) return unpick();
    pick_place(p, kNoMarker, x, y);
}

void WorldMapTool::unpick() {
    if (!picked_.any) return;
    picked_ = {};
    emit(Card);
}

void WorldMapTool::open_3d() {
    if (picked_.spot >= 0 && static_cast<size_t>(picked_.spot) < spots_.at.size() && spots_.open) return spots_.open(static_cast<size_t>(picked_.spot));
    if (!picked_.any || !picked_.can_open || !host_.open_map) return;
    const fmt::WorldPlace& p = map_->floors[static_cast<size_t>(floor_)].places[static_cast<size_t>(picked_.place)];
    if (picked_.marker >= 0) return host_.open_map(p.map_file, map_->markers.all[static_cast<size_t>(picked_.marker)].pos, false);
    const auto g = p.to_ground(picked_.x, picked_.y);
    float pos[3] = {static_cast<float>(g[0]), static_cast<float>(g[1]), 0};
    double nearest = 1e18;   // the height of the nearest sign: streets and halls have other heights than the land below
    for (const uint32_t i : p.markers) {
        const fmt::MapMarker& m = map_->markers.all[i];
        const double d = std::hypot(m.pos[0] - g[0], m.pos[1] - g[1]);
        if (m.kind != MarkerKind::Area && d < nearest) nearest = d, pos[2] = m.pos[2];
    }
    host_.open_map(p.map_file, pos, true);
}

void WorldMapTool::fly_vista() {
    if (!picked_.any || !picked_.vista || picked_.marker < 0 || !host_.fly) return;
    const fmt::WorldPlace& p = map_->floors[static_cast<size_t>(floor_)].places[static_cast<size_t>(picked_.place)];
    host_.fly(p.map_file, map_->markers.all[static_cast<size_t>(picked_.marker)].pos, picked_.vista);
}

std::optional<std::pair<fmt::WorldSpot, std::array<double, 2>>> WorldMapTool::camera_spot(const Camera& c) const {
    if (!map_ || !c.map_file) return std::nullopt;
    const fmt::WorldSpot at = fmt::world_place_of_file(*map_, c.map_file, floor_);
    if (at.floor < 0) return std::nullopt;
    const fmt::WorldPlace& p = map_->floors[static_cast<size_t>(at.floor)].places[static_cast<size_t>(at.place)];
    return std::pair(at, p.to_world(c.pos[0], c.pos[1]));
}

void WorldMapTool::show_camera() {
    if (!map_) {
        go_to_camera_ = true;   // once the lists are read
        return;
    }
    go_to_camera_ = false;
    const std::optional<Camera> c = host_.camera ? host_.camera() : std::nullopt;
    const auto at = c ? camera_spot(*c) : std::nullopt;
    if (!at) return;
    looked_ = {};
    pick_floor(at->first.floor);
    look_at(at->second[0], at->second[1], 1.5);
}

// -------------------------------------------------------- the spots of a prop --

fmt::WorldSpot WorldMapTool::spots_place(int floor) const {
    if (!map_ || !spots_.map_file || spots_.at.empty()) return {-1, -1};
    return fmt::world_place_of_file(*map_, spots_.map_file, floor);
}

/// Dots that would lie on each other are one dot: a prop can stand thousands of times on a map.
void WorldMapTool::add_spots(const WorldRect& at) {
    const fmt::WorldSpot here = spots_place(floor_);
    if (here.floor != floor_ || floor_ < 0) return;
    const fmt::WorldPlace& p = map_->floors[static_cast<size_t>(floor_)].places[static_cast<size_t>(here.place)];
    std::set<std::pair<long long, long long>> taken;
    const double cell = view_.scale * kSpotSide / 2;
    for (size_t i = 0; i < spots_.at.size(); ++i) {
        const auto w = p.to_world(spots_.at[i][0], spots_.at[i][1]);
        if (!at.holds(w[0], w[1])) continue;
        const bool fresh = taken.emplace(std::llround(w[0] / cell), std::llround(w[1] / cell)).second;
        if (!fresh && static_cast<int>(i) != spots_.current) continue;
        WorldIcon dot;
        dot.place = here.place;
        dot.file = kSpotPicture;
        dot.x = w[0];
        dot.y = w[1];
        dot.side = static_cast<float>(kSpotSide);
        dot.spot = static_cast<int>(i);
        icons_.push_back(dot);
    }
}

void WorldMapTool::show_spots(Spots spots) {
    spots_ = std::move(spots);
    spots_due_ = true;
    if (map_ && view_.w > 0) go_to_spots();
}

void WorldMapTool::go_to_spots() {
    spots_due_ = false;
    go_to_camera_ = false;
    const fmt::WorldSpot to = spots_place(floor_);
    signs_of_ = {};
    if (to.floor < 0) {
        picked_ = {};
        return moved(Signs | Card | Status);
    }
    pick_floor(to.floor);
    const fmt::WorldPlace& p = map_->floors[static_cast<size_t>(to.floor)].places[static_cast<size_t>(to.place)];
    WorldRect all;
    for (const auto& at : spots_.at) {
        const auto w = p.to_world(at[0], at[1]);
        const WorldRect one{w[0], w[1], w[0], w[1]};
        all = &at == &spots_.at.front() ? one : WorldRect{std::min(all.x0, one.x0), std::min(all.y0, one.y0), std::max(all.x1, one.x1), std::max(all.y1, one.y1)};
    }
    signs_of_ = {};
    // Not closer than a stone's throw around them.
    const double least = 200;
    if (all.width() < least) all.x0 -= least / 2, all.x1 += least / 2;
    if (all.height() < least) all.y0 -= least / 2, all.y1 += least / 2;
    view_ = showing(view_, all, bounds());
    glide_ = false;
    moved(Signs);
    if (spots_.current >= 0) pick_spot(static_cast<size_t>(spots_.current));
    else unpick();
}

void WorldMapTool::pick_spot(size_t spot) {
    if (spot >= spots_.at.size()) return;
    spots_.current = static_cast<int>(spot);
    if (spots_due_) return;
    const fmt::WorldSpot here = spots_place(floor_);
    if (here.floor < 0) return;
    if (here.floor != floor_) pick_floor(here.floor);
    const fmt::WorldPlace& p = map_->floors[static_cast<size_t>(here.floor)].places[static_cast<size_t>(here.place)];
    const auto w = p.to_world(spots_.at[spot][0], spots_.at[spot][1]);
    if (!view_.rect().holds(w[0], w[1])) look_at(w[0], w[1], view_.scale);
    pick_place(here.place, kNoMarker, w[0], w[1]);
    picked_.line = "Place " + format_count(spot + 1) + " of " + format_count(spots_.at.size()) + ", " + (spots_.map.empty() ? picked_.title : spots_.map);
    picked_.title = spots_.name;
    picked_.spot = static_cast<int>(spot);
    picked_.can_open = spots_.open != nullptr;
    emit(Card);
}

void WorldMapTool::clear_spots() {
    if (spots_.at.empty()) return;
    spots_ = {};
    spots_due_ = false;
    signs_of_ = {};
    if (picked_.spot >= 0) picked_ = {};
    moved(Signs | Card | Status);
}

std::string WorldMapTool::spots_line() const {
    if (spots_.at.empty()) return {};
    const std::string map = spots_.map.empty() ? "that map" : spots_.map;
    if (map_ && spots_place(floor_).floor < 0) return "The world map has no place for " + map + ".";
    return format_count(spots_.at.size()) + (spots_.at.size() == 1 ? " place of " : " places of ") + spots_.name + " in " + map;
}

void WorldMapTool::search(const std::string& typed) {
    typed_ = typed;
    found_ = search_.find(typed);
    emit(Found);
}

void WorldMapTool::go(size_t i) {
    if (i < found_.size()) go_to(WorldFound(found_[i]));
}

void WorldMapTool::go_to(WorldFound f) {
    if (!map_ || f.floor < 0 || f.floor >= static_cast<int>(map_->floors.size())) return;
    const auto place = [&]() -> const fmt::WorldPlace& { return map_->floors[static_cast<size_t>(f.floor)].places[static_cast<size_t>(f.place)]; };
    // The floor on show will do when it has the place too.
    if (floor_ >= 0 && f.floor != floor_) {
        const fmt::WorldSpot here = fmt::world_place_of(*map_, place().map_id, floor_);
        if (here.floor == floor_) {
            const fmt::WorldPlace& p = map_->floors[static_cast<size_t>(here.floor)].places[static_cast<size_t>(here.place)];
            if (p.shown && (f.marker < 0 || std::count(p.markers.begin(), p.markers.end(), static_cast<uint32_t>(f.marker)))) f.floor = here.floor, f.place = here.place;
        }
    }
    pick_floor(f.floor);
    const fmt::WorldPlace& p = place();
    if (f.marker < 0) {
        view_ = showing(view_, p.world, bounds());
        glide_ = false;
        moved();
        pick_place(f.place, kNoMarker, (p.world.x0 + p.world.x1) / 2, (p.world.y0 + p.world.y1) / 2);
        picked_.whole = true;   // the map, not the spot in its middle
        picked_.more.clear();
        return emit(Card);
    }
    const fmt::MapMarker& m = map_->markers.all[static_cast<size_t>(f.marker)];
    const auto at = p.to_world(m.pos[0], m.pos[1]);
    look_at(at[0], at[1], 1);
    pick_place(f.place, f.marker, at[0], at[1]);
}

std::string WorldMapTool::status() const {
    if (!problem_.empty()) return problem_;
    if (reading_) return "Reading the world map...";
    if (!map_ || floor_ < 0) return {};
    if (mouse_in_) return where(view_.x + mouse_[0] * view_.scale, view_.y + mouse_[1] * view_.scale);
    return "Drag to move, turn the wheel to zoom, double-click a place to see it in 3D.";
}

} // namespace castlemist::ui::shell
