/// @file
/// @brief What the game's paged pictures are (castlemist/format/map_pictures.h).

#include "castlemist/format/map_pictures.h"

#include "castlemist/format/content_text_names.h"
#include "castlemist/format/map_names.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/format/strs_view.h"
#include "map_links.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <tuple>

namespace castlemist::format {
namespace {

using links::At;
using links::kFloorPictures;
using links::read_texts;
using links::Object;
using links::Packs;
using links::u32;

// Content types and the fields read of them: docs/research/gw2-engine-world-map.md, sections 3 and 4.
constexpr uint32_t kMap = 45, kFloor = 275, kFloorMap = 277, kPage = 283, kInside = 286;

bool needed(uint32_t type) {
    return type == kMap || type == kFloor || type == kFloorMap || type == kPage || type == kInside;
}

/// The clouds of the floors that name none: the program's own.
constexpr uint32_t kDefaultClouds[] = {157365, 157366};

constexpr uint32_t kTyriaWidth = 81920, kMistsWidth = 16384;

std::string floor_words(int32_t floor) { return "floor " + std::to_string(floor); }

std::string zoom_words(const MapPicture& p) {
    if (p.zoom == MapPicture::kBackdrop) return ", far view";
    if (p.zoom == MapPicture::kNoZoom) return {};
    if (p.kind == MapPictureKind::Unexplored && p.zoom == 0) return ", zoom 0 and 1";
    return ", zoom " + std::to_string(p.zoom);
}

std::string name_of(const MapPicture& p, const std::string& where) {
    switch (p.kind) {
    case MapPictureKind::Explored: return where + ", explored" + zoom_words(p);
    case MapPictureKind::Unexplored: return "World map, not explored" + zoom_words(p);
    case MapPictureKind::Plain: return "World map, plain ground";
    case MapPictureKind::Cloud: return "World map, clouds";
    case MapPictureKind::Inside: return "Inside a building, " + where + ", " + floor_words(p.floor);
    case MapPictureKind::Terrain: return where.empty() ? "Terrain paint" : "Terrain paint, " + where;
    }
    return {};
}

bool number(std::string_view s, uint32_t& out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

std::string one_line(std::string s) {
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

constexpr std::string_view kHeader = "castlemist map pictures 1\t";

std::mutex g_lock;
std::shared_ptr<const MapPictures> g_loaded = std::make_shared<const MapPictures>();   // never null

} // namespace

std::map<uint32_t, std::string> links::read_texts(const std::set<uint32_t>& wanted, const castlemist::cmap::TextSource& texts,
                                                  const std::function<bool()>& stop) {
    std::map<uint32_t, std::string> out;
    const uint32_t per_file = texts.manifest.per_file;
    if (!per_file || !texts.read) return out;
    const castlemist::skeys::Snapshot keys = castlemist::skeys::snapshot();
    for (auto at = wanted.begin(); at != wanted.end();) {   // sorted, so each text file is read once
        if (stop && stop()) return out;
        const uint32_t first = *at / per_file * per_file;
        std::vector<uint8_t> bytes;
        try {
            if (const uint32_t f = texts.manifest.file_of(first, texts.language)) bytes = texts.read(f);
        } catch (const std::exception&) {}   // those names stay unknown
        const std::vector<castlemist::strs::Record> records = castlemist::strs::records(bytes.data(), bytes.size());
        for (; at != wanted.end() && *at - first < per_file; ++at) {
            const uint32_t row = *at - first;
            if (row >= records.size()) continue;
            std::wstring text = records[row].text;
            if (records[row].locked)
                text = castlemist::skeys::decode_record_text(keys, bytes.data(), bytes.size(), static_cast<long long>(first), row);
            out[*at] = clean_map_name(links::utf8(text));
        }
    }
    return out;
}

// ------------------------------------------------------------------ water --

void paint_map_water(uint8_t* p) {
    // Water: light green at the shore, dark green where it is deep.
    constexpr float kShore[3] = {0.392f, 0.561f, 0.420f}, kDeeper[3] = {0.345f, 0.314f, 0.212f};
    const float a = p[3] / 255.0f, cover = std::min(1.0f, a * 3.33f);
    p[3] = 255;
    if (cover == 0) return;   // land
    for (int k = 0; k < 3; ++k) {
        const float c = p[k] / 255.0f, water = kShore[k] - a * kDeeper[k];
        p[k] = static_cast<uint8_t>(std::clamp((c + (water - c) * cover) * 255.0f + 0.5f, 0.0f, 255.0f));
    }
}

void paint_map_water(uint8_t* rgba, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i) paint_map_water(rgba + i * 4);
}

// --------------------------------------------------------------- pictures --

const char* map_picture_kind_name(MapPictureKind k) {
    switch (k) {
    case MapPictureKind::Explored: return "explored";
    case MapPictureKind::Unexplored: return "not explored";
    case MapPictureKind::Plain: return "plain";
    case MapPictureKind::Cloud: return "clouds";
    case MapPictureKind::Inside: return "inside a building";
    case MapPictureKind::Terrain: return "terrain";
    }
    return "";
}

MapPictures::MapPictures(std::vector<MapPicture> pictures, std::vector<std::pair<uint32_t, uint32_t>> pages)
    : pictures_(std::move(pictures)), pages_(std::move(pages)) {
    std::stable_sort(pictures_.begin(), pictures_.end(), [](const MapPicture& a, const MapPicture& b) { return a.file < b.file; });
    std::stable_sort(pages_.begin(), pages_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    pages_.erase(std::unique(pages_.begin(), pages_.end(), [](const auto& a, const auto& b) { return a.first == b.first; }), pages_.end());
}

const MapPicture* MapPictures::find(uint32_t file) const {
    const auto it = std::lower_bound(pictures_.begin(), pictures_.end(), file, [](const MapPicture& p, uint32_t f) { return p.file < f; });
    return it != pictures_.end() && it->file == file ? &*it : nullptr;
}

const MapPicture* MapPictures::of_page(uint32_t texture) const {
    const auto it = std::lower_bound(pages_.begin(), pages_.end(), texture, [](const auto& p, uint32_t t) { return p.first < t; });
    return texture && it != pages_.end() && it->first == texture ? find(it->second) : nullptr;
}

MarkerPack map_picture_part(cntc::Pack&& pack) { return links::part_of(std::move(pack), needed); }

const std::vector<MapPictureAnchor>& known_picture_anchors() {
    static const std::vector<MapPictureAnchor> anchors = {
        {100139, MapPictureKind::Explored, 0, 1},   // Tyria (Surface)
        {100054, MapPictureKind::Explored, MapPicture::kBackdrop, 1},
    };
    return anchors;
}

MapPictureLinks link_map_pictures(std::vector<MarkerPack> packs, const std::vector<MapPictureAnchor>& anchors) {
    MapPictureLinks out;
    const Packs p(std::move(packs));
    if (!p.usable()) {
        out.error = "the content database did not read";
        return out;
    }
    bool no_clouds = false;
    // An inside counts once, though several pages and maps list it: the story's copies of a map
    // have the real map's. It goes with the map players walk into first.
    struct Owner { size_t use; std::tuple<bool, int, uint32_t> rank; };
    std::map<At, Owner> insides;
    for (size_t k = 0; k < p.list.size(); ++k)
        for (const Object& o : p.list[k].objects) {
            const At at{k, &o};
            if (o.type == kMap) {
                out.maps.push_back({u32(o, 40), p.file_at(o, 104), u32(o, 44), u32(o, 360)});
            } else if (o.type == kFloor) {
                bool clouds = false;
                for (const auto& f : kFloorPictures)
                    if (const uint32_t file = p.file_at(o, f.field)) {
                        out.uses.push_back({file, f.kind, f.zoom, static_cast<int32_t>(u32(o, 56)), 0, u32(o, 68), u32(o, 60)});
                        clouds |= f.kind == MapPictureKind::Cloud;
                    }
                no_clouds |= !clouds;
            } else if (o.type == kPage) {
                const At map = p.follow(p.follow(at, 40, kFloorMap), 72, kMap);
                const uint32_t id = map ? u32(*map.o, 40) : 0, text = map ? u32(*map.o, 360) : 0;
                const std::tuple rank(text == 0, map ? map_type_rank(u32(*map.o, 44)) : 7, id);
                uint32_t n = 0;
                const size_t from = p.array(o, 80, 8, n);
                for (uint32_t i = 0; i < n; ++i) {
                    const At inside = p.follow(at, static_cast<uint32_t>(from) + 8 * i, kInside);
                    const uint32_t file = inside ? p.file_at(*inside.o, 40) : 0;
                    if (!file) continue;
                    const auto [it, first] = insides.try_emplace(inside, Owner{out.uses.size(), rank});
                    if (first) {
                        out.uses.push_back({file, MapPictureKind::Inside, MapPicture::kNoZoom, static_cast<int32_t>(u32(*inside.o, 48)), id, text, 0});
                    } else if (rank < it->second.rank) {
                        it->second.rank = rank;
                        out.uses[it->second.use].map = id;
                        out.uses[it->second.use].text = text;
                    }
                }
            }
        }
    if (no_clouds)
        for (const uint32_t file : kDefaultClouds) out.uses.push_back({file, MapPictureKind::Cloud, MapPicture::kNoZoom, 0, 0, 0, 0});

    size_t kept = 0;
    for (const MapPictureAnchor& a : anchors)
        kept += std::any_of(out.uses.begin(), out.uses.end(), [&](const MapPictureLinks::Use& u) {
            return u.file == a.file && u.kind == a.kind && u.zoom == a.zoom && u.floor == a.floor;
        });
    if (kept * 2 < anchors.size() || out.uses.empty()) {
        out = {};
        out.error = "the game changed how it keeps its map pictures, so they cannot be named";
    }
    return out;
}

MapPictures name_map_pictures(const MapPictureLinks& links, const std::vector<std::pair<uint32_t, uint32_t>>& terrain,
                              const std::vector<uint32_t>& rest, std::vector<std::pair<uint32_t, uint32_t>> pages,
                              const castlemist::cmap::TextSource& texts, const std::function<bool()>& stop) {
    using Use = MapPictureLinks::Use;
    const size_t key_count = castlemist::skeys::key_count();   // before the texts are read: never more than they had
    std::vector<Use> uses = links.uses;

    // The terrain's: called after the map the file is called after (map_type_rank).
    std::map<uint32_t, std::vector<const MapPictureLinks::Map*>> by_file;
    for (const auto& m : links.maps)
        if (m.file && m.file != kContentPlaceholderMapFile) by_file[m.file].push_back(&m);
    std::set<uint32_t> painted;
    for (const auto& [map_file, picture] : terrain) {
        const MapPictureLinks::Map* best = nullptr;
        for (const auto* m : by_file[map_file]) {
            const auto rank = [](const MapPictureLinks::Map& x) { return std::tuple(x.text == 0, map_type_rank(x.type), x.map); };
            if (!best || rank(*m) < rank(*best)) best = m;
        }
        uses.push_back({picture, MapPictureKind::Terrain, MapPicture::kNoZoom, 0, best ? best->map : 0, best ? best->text : 0, 0});
        painted.insert(picture);
    }
    for (const uint32_t file : rest)
        if (!painted.contains(file)) uses.push_back({file, MapPictureKind::Terrain, MapPicture::kNoZoom, 0, 0, 0, 0});

    std::set<uint32_t> wanted;
    for (const Use& u : uses)
        if (u.text) wanted.insert(u.text);
    const std::map<uint32_t, std::string> names = read_texts(wanted, texts, stop);
    if (stop && stop()) return {};
    const auto text = [&](uint32_t t) {
        const auto it = names.find(t);
        return it == names.end() ? std::string() : it->second;
    };

    // Floors of one name: told apart by their number.
    std::map<std::string, std::set<std::pair<uint32_t, int32_t>>> floors_called;
    for (const Use& u : uses)
        if (u.kind == MapPictureKind::Explored)
            if (const std::string n = text(u.text); !n.empty()) floors_called[n].emplace(u.world, u.floor);
    const auto where = [&](const Use& u) -> std::string {
        const std::string n = text(u.text);
        if (u.kind == MapPictureKind::Inside || u.kind == MapPictureKind::Terrain)
            return !n.empty() ? n : u.map ? "map " + std::to_string(u.map) : std::string();
        if (!n.empty()) return floors_called[n].size() > 1 ? n + ", " + floor_words(u.floor) : n;
        return (u.world == kTyriaWidth ? "Tyria, " : u.world == kMistsWidth ? "The Mists, " : "World map, ") + floor_words(u.floor);
    };

    // One picture for each file: its best use, and how many there are.
    std::stable_sort(uses.begin(), uses.end(), [&](const Use& a, const Use& b) {
        const auto key = [&](const Use& u) { return std::tuple(u.file, u.kind, u.zoom, text(u.text).empty(), std::abs(u.floor), u.floor, u.map); };
        return key(a) < key(b);
    });
    std::vector<MapPicture> out;
    for (const Use& u : uses) {
        if (!u.file) continue;
        if (!out.empty() && out.back().file == u.file) {
            ++out.back().uses;
            continue;
        }
        MapPicture m;
        m.file = u.file;
        m.kind = u.kind;
        m.zoom = u.zoom;
        m.floor = u.floor;
        m.map = u.map;
        m.place = text(u.text);
        m.name = name_of(m, where(u));
        out.push_back(std::move(m));
    }
    MapPictures table(std::move(out), std::move(pages));
    table.string_keys = key_count;
    table.error = links.error;
    return table;
}

std::string map_picture_label(const MapPicture& p) {
    return p.uses > 1 ? p.name + "  (+" + std::to_string(p.uses - 1) + ")" : p.name;
}

// ------------------------------------------------------------ the text file --
//
//     castlemist map pictures 1 <tab> revision
//     file, kind, zoom, floor, map, uses, place, name          a picture
//     + texture-count texture-count ...                        its pages: runs of ids that follow each other
//     end <tab> pictures <tab> string keys

std::string map_pictures_text(const MapPictures& pictures, const std::string& revision) {
    std::map<uint32_t, std::vector<uint32_t>> pages;   // picture -> textures, sorted
    for (const auto& [texture, file] : pictures.pages()) pages[file].push_back(texture);
    std::string s(kHeader);
    s += one_line(revision) + "\n";
    for (const MapPicture& p : pictures.all()) {
        s += std::to_string(p.file) + "\t" + std::to_string(static_cast<int>(p.kind)) + "\t" + std::to_string(p.zoom) + "\t" +
             std::to_string(static_cast<uint32_t>(p.floor)) + "\t" + std::to_string(p.map) + "\t" + std::to_string(p.uses) + "\t" +
             one_line(p.place) + "\t" + one_line(p.name) + "\n";
        const std::vector<uint32_t>& t = pages[p.file];
        if (t.empty()) continue;
        s += "+";
        for (size_t i = 0; i < t.size();) {
            size_t n = 1;
            while (i + n < t.size() && t[i + n] == t[i] + n) ++n;
            s += " " + std::to_string(t[i]);
            if (n > 1) s += "-" + std::to_string(n);
            i += n;
        }
        s += "\n";
    }
    return s + "end\t" + std::to_string(pictures.all().size()) + "\t" + std::to_string(pictures.string_keys) + "\n";
}

MapPictures parse_map_pictures(const std::string& text, const std::string& revision) {
    std::string_view rest = text;
    const auto cut = [](std::string_view& from, char at) {
        const size_t end = from.find(at);
        const std::string_view part = from.substr(0, end);
        from.remove_prefix(end == std::string_view::npos ? from.size() : end + 1);
        return part;
    };
    if (cut(rest, '\n') != std::string(kHeader) + one_line(revision)) return {};
    std::vector<MapPicture> out;
    std::vector<std::pair<uint32_t, uint32_t>> pages;
    while (!rest.empty()) {
        if (rest.find('\n') == std::string_view::npos) return {};   // cut off
        std::string_view line = cut(rest, '\n');
        if (line.starts_with("end\t")) {
            line.remove_prefix(4);
            uint32_t n = 0, keys = 0;
            const std::string_view count = cut(line, '\t');
            if (!number(count, n) || !number(line, keys) || n != out.size() || !rest.empty()) return {};
            MapPictures table(std::move(out), std::move(pages));
            table.string_keys = keys;
            return table;
        }
        if (line.starts_with("+ ")) {
            line.remove_prefix(2);
            if (out.empty()) return {};
            while (!line.empty()) {
                std::string_view run = cut(line, ' ');
                uint32_t first = 0, n = 1;
                const std::string_view start = cut(run, '-');
                if (!number(start, first) || (!run.empty() && !number(run, n)) || n > 1'000'000) return {};
                for (uint32_t i = 0; i < n; ++i) pages.emplace_back(first + i, out.back().file);
            }
            continue;
        }
        std::array<uint32_t, 6> v{};
        for (uint32_t& x : v)
            if (!number(cut(line, '\t'), x)) return {};
        if (v[1] >= kMapPictureKinds || v[2] > 0xff) return {};
        MapPicture p;
        p.file = v[0];
        p.kind = static_cast<MapPictureKind>(v[1]);
        p.zoom = static_cast<uint8_t>(v[2]);
        p.floor = static_cast<int32_t>(v[3]);
        p.map = v[4];
        p.uses = v[5];
        p.place = cut(line, '\t');
        p.name = line;
        out.push_back(std::move(p));
    }
    return {};   // no last line
}

std::shared_ptr<const MapPictures> loaded_map_pictures() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_loaded;
}

void set_loaded_map_pictures(std::shared_ptr<const MapPictures> pictures) {
    if (!pictures) pictures = std::make_shared<const MapPictures>();
    std::lock_guard<std::mutex> lock(g_lock);
    g_loaded = std::move(pictures);
}

}  // namespace castlemist::format
