/// @file
/// @brief The state of a map in few words (map_note.h).

#include "castlemist/world/map_note.h"

#include "castlemist/format/map_markers.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/terrain.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace castlemist::world {
namespace {

using Ex = castlemist::model::Extractor;

// How a packed note rounds.
constexpr float kPlaceStep = 1;
constexpr int kTurnSteps = 1024;             // of a whole turn
constexpr float kSizeStep = 0.005f;          // of the logarithm: half a hundredth
constexpr float kFarthest = 4.0e6f;          // no map is that wide; what lies further is damaged
constexpr float kReachStep = 0.1f;           // of the logarithm

// ---------------------------------------------------------------- numbers --

/// FNV-1a over whole numbers: a shape stays the same shape when it was only stored a little differently.
struct Shape {
    uint64_t h = 1469598103934665603ull;
    Shape& add(uint64_t v) {
        for (int i = 0; i < 8; ++i, v >>= 8) h = (h ^ (v & 255)) * 1099511628211ull;
        return *this;
    }
    Shape& place(float v) { return add(static_cast<uint64_t>(std::isfinite(v) ? std::llround(std::clamp(v, -kFarthest, kFarthest) / 4) : 0)); }
};

bool finite(const float* p, int n) {
    return std::all_of(p, p + n, [](float v) { return std::isfinite(v) && std::fabs(v) < kFarthest; });
}

/// The middle and the reach of a list of points, @p step numbers apart.
void around(const std::vector<float>& p, size_t step, NotedPart& to) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i + step <= p.size(); i += step)
        for (size_t k = 0; k < step && k < 3; ++k) {
            if (!std::isfinite(p[i + k])) continue;
            lo[k] = std::min(lo[k], p[i + k]);
            hi[k] = std::max(hi[k], p[i + k]);
        }
    for (size_t k = 0; k < step && k < 3; ++k)
        if (lo[k] <= hi[k]) to.pos[k] = (lo[k] + hi[k]) / 2;
    if (lo[0] <= hi[0] && lo[1] <= hi[1]) to.reach = std::hypot(hi[0] - lo[0], hi[1] - lo[1]) / 2;
}

// ---------------------------------------------------------------- reading --

NotedGround ground_of(const Terrain& t, int squares) {
    NotedGround g;
    if (!t.present || t.chunks.empty()) return g;
    const TerrainChunk& first = t.chunks.front();
    const int seg = first.samples - 1;
    if (seg < 1) return g;
    const int per = std::gcd(std::max(1, squares), seg);   // squares with the same number of samples each
    const int step = seg / per;
    g.nx = t.chunksX * per;
    g.ny = t.chunksY * per;
    g.side = (first.rect[2] - first.rect[0]) / static_cast<float>(per);
    g.west = first.rect[0];
    g.north = first.rect[3];
    g.z.assign(static_cast<size_t>(g.nx) * static_cast<size_t>(g.ny), NotedGround::kNone);
    for (const TerrainChunk& c : t.chunks) {
        g.west = std::min(g.west, c.rect[0]);
        g.north = std::max(g.north, c.rect[3]);
        if (c.samples != first.samples || c.heights.size() != static_cast<size_t>(c.samples) * static_cast<size_t>(c.samples)) continue;
        for (int y = 0; y < per; ++y)
            for (int x = 0; x < per; ++x) {
                if (terrain_tile_is_hole(c, x * step, y * step)) continue;
                double sum = 0;
                for (int j = 0; j <= step; ++j)
                    for (int i = 0; i <= step; ++i)
                        sum += c.heights[static_cast<size_t>((y * step + j) * c.samples + x * step + i)];
                const double mean = sum / ((step + 1) * (step + 1));
                if (!std::isfinite(mean) || std::fabs(mean) > kFarthest) continue;
                g.z[static_cast<size_t>(c.cy * per + y) * static_cast<size_t>(g.nx) + static_cast<size_t>(c.cx * per + x)] = static_cast<float>(mean);
            }
    }
    return g;
}

void add_water(Ex& ex, MapNote& out) {
    const auto watr = ex.parseWater();
    if (!watr.chunk || (watr.hasPlane && (watr.flags & 1u))) {   // as build_water has it: without the chunk the sea is at 0
        NotedPart sea;
        sea.kind = NotedPart::Kind::Sea;
        sea.pos[2] = watr.chunk ? watr.planeZ : 0;
        sea.shape = Shape().place(sea.pos[2]).h;
        out.parts.push_back(std::move(sea));
    }
    for (const auto& s : watr.surfaces) {
        NotedPart p;
        p.kind = NotedPart::Kind::Lake;
        p.key = s.guid;
        around(s.points, 2, p);
        p.pos[2] = s.z;
        Shape shape;
        shape.place(s.z);
        for (float v : s.points) shape.place(v);
        p.shape = shape.h;
        out.parts.push_back(std::move(p));
    }
    for (const auto& r : ex.parseRivers().rivers) {
        NotedPart p;
        p.kind = NotedPart::Kind::River;
        p.key = r.guid;
        p.name = r.name;
        around(r.points, 3, p);
        Shape shape;
        for (float v : r.points) shape.place(v);
        p.shape = shape.h;
        out.parts.push_back(std::move(p));
    }
    for (const auto& v : ex.parseHavokWater().volumes) {
        NotedPart p;
        p.kind = v.flags & 1u ? NotedPart::Kind::DryRoom : NotedPart::Kind::Pool;
        p.key = v.guid;
        p.name = v.name;
        around(v.vertices, 2, p);
        p.pos[2] = v.verticalRange[0];
        Shape shape;
        shape.place(v.verticalRange[0]).place(v.verticalRange[1]);
        for (float f : v.vertices) shape.place(f);
        p.shape = shape.h;
        out.parts.push_back(std::move(p));
    }
}

void add_areas(Ex& ex, MapNote& out) {
    for (const auto& a : ex.parseMapAreas().areas) {
        NotedPart p;
        p.key = a.token;
        Shape shape;
        shape.add(a.type).add(a.floor).add(a.flags).place(a.height);
        for (float v : a.points) shape.place(v);
        for (float v : a.position) shape.place(v);
        for (float v : a.extents) shape.place(v);
        p.shape = shape.h;
        if (!a.points.empty()) around(a.points, 3, p);
        else if (finite(a.position, 3) && finite(a.extents, 3)) {
            std::copy_n(a.position, 3, p.pos.begin());
            p.reach = std::hypot(a.extents[0], a.extents[1]);
        }
        p.name = castlemist::model::labelName64(a.token);
        out.parts.push_back(std::move(p));
    }
}

/// The height of the ground in the middle of a field, 0 without any.
float ground_under(const NotedGround& g, float x, float y) {
    if (g.empty() || !(g.side > 0)) return 0;
    const float z = g.at(static_cast<int>(std::floor((x - g.west) / g.side)), static_cast<int>(std::floor((g.north - y) / g.side)));
    return z == NotedGround::kNone ? 0 : z;
}

/// One part for each chunk of the ground with plants: a map has thousands of small zones, and what a person
/// sees is that something else grows there.
void add_plants(Ex& ex, MapNote& out) {
    const auto z = ex.parseZon2();
    if (!z.present || !z.hasRect) return;
    constexpr int32_t kCells = 32;
    constexpr float kCell = 48;
    std::unordered_map<uint32_t, uint64_t> looks;   // what a kind of plants is made of, by its token
    for (const auto& d : z.defs) {
        Shape s;
        for (const auto& l : d.layers) {
            s.add(l.type);
            for (const auto& m : l.models) s.add(m.fileId);
        }
        looks[d.token] = s.h;
    }
    std::map<std::pair<int32_t, int32_t>, uint64_t> chunks;   // sums: the order of the zones does not matter
    const auto cell = [&](uint64_t look, int32_t c, int32_t r, uint8_t f) {
        const auto chunk = std::pair{static_cast<int32_t>(std::floor(static_cast<float>(c) / kCells)), static_cast<int32_t>(std::floor(static_cast<float>(r) / kCells))};
        uint64_t v = look ^ (static_cast<uint64_t>(static_cast<uint32_t>(c)) << 40) ^ (static_cast<uint64_t>(static_cast<uint32_t>(r)) << 16) ^ f;
        v = (v ^ (v >> 31)) * 0x9E3779B97F4A7C15ull;
        chunks[chunk] += v ^ (v >> 29);
    };
    for (const auto& zone : z.zones) {
        const uint64_t look = looks[zone.defToken];
        Ex::walkZoneFlags(zone, [&](uint32_t, int32_t c, int32_t r, uint8_t f) { cell(look, c, r, f); });
    }
    for (const auto& d : z.defs)
        for (const auto& page : d.pages)
            for (size_t i = 0; i < page.flags.size() && i < static_cast<size_t>(kCells * kCells); ++i)
                if (page.flags[i])
                    cell(looks[d.token], static_cast<int32_t>(page.chunk[0]) * kCells + static_cast<int32_t>(i) % kCells,
                         static_cast<int32_t>(page.chunk[1]) * kCells + static_cast<int32_t>(i) / kCells, page.flags[i]);
    for (const auto& [at, sum] : chunks) {
        NotedPart p;
        p.kind = NotedPart::Kind::Plants;
        p.key = static_cast<uint64_t>(static_cast<uint32_t>(at.first)) << 32 | static_cast<uint32_t>(at.second);
        p.shape = sum & 0xFFFFFFFFu;   // there are thousands: short ones
        p.pos = {z.rect[0] + (static_cast<float>(at.first) + 0.5f) * kCells * kCell, z.rect[1] + (static_cast<float>(at.second) + 0.5f) * kCells * kCell, 0};
        p.pos[2] = ground_under(out.ground, p.pos[0], p.pos[1]);
        p.reach = kCells * kCell / 2;
        out.parts.push_back(std::move(p));
    }
}

// ---------------------------------------------------------------- packing --

class Writer {
public:
    std::vector<uint8_t> out;
    void byte(uint8_t v) { out.push_back(v); }
    void number(uint64_t v) {
        for (; v >= 128; v >>= 7) out.push_back(static_cast<uint8_t>(v | 128));
        out.push_back(static_cast<uint8_t>(v));
    }
    void step(int64_t v) { number(static_cast<uint64_t>(v) << 1 ^ static_cast<uint64_t>(v >> 63)); }
    void real(float v) {
        const auto b = std::bit_cast<uint32_t>(v);
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(b >> (8 * i)));
    }
    void words(const std::string& s) {
        number(s.size());
        out.insert(out.end(), s.begin(), s.end());
    }
};

class Reader {
public:
    explicit Reader(std::span<const uint8_t> b) : b_(b) {}
    uint8_t byte() {
        if (at_ >= b_.size()) throw std::runtime_error("cut off");
        return b_[at_++];
    }
    uint64_t number() {
        uint64_t v = 0;
        for (int s = 0; s < 64; s += 7) {
            const uint8_t b = byte();
            v |= static_cast<uint64_t>(b & 127) << s;
            if (b < 128) return v;
        }
        throw std::runtime_error("no number");
    }
    int64_t step() {
        const uint64_t v = number();
        return static_cast<int64_t>(v >> 1 ^ (~(v & 1) + 1));
    }
    float real() {
        uint32_t b = 0;
        for (int i = 0; i < 4; ++i) b |= static_cast<uint32_t>(byte()) << (8 * i);
        return std::bit_cast<float>(b);
    }
    /// A count of things that take at least one byte each: more than there are bytes is damage.
    size_t count() {
        const uint64_t n = number();
        if (n > b_.size() - at_) throw std::runtime_error("too many");
        return static_cast<size_t>(n);
    }
    std::string words() {
        const size_t n = count();
        std::string s(b_.begin() + static_cast<ptrdiff_t>(at_), b_.begin() + static_cast<ptrdiff_t>(at_ + n));
        at_ += n;
        return s;
    }
    bool at_end() const { return at_ == b_.size(); }

private:
    std::span<const uint8_t> b_;
    size_t at_ = 0;
};

struct RoundProp {
    uint32_t file_id = 0;
    int32_t pos[3]{};
    int32_t turn[3]{};
    int32_t size = 0, reach = 0;
    auto operator<=>(const RoundProp&) const = default;
};

int32_t round_place(float v) { return static_cast<int32_t>(std::lround(std::clamp(v, -kFarthest, kFarthest) / kPlaceStep)); }
int32_t round_turn(float v) {
    const double turns = static_cast<double>(v) / (2 * std::numbers::pi);
    return static_cast<int32_t>(std::llround((turns - std::floor(turns)) * kTurnSteps)) % kTurnSteps;
}
int32_t round_log(float v, float step) { return v > 0 && std::isfinite(v) ? static_cast<int32_t>(std::lround(std::log(v) / step)) : INT16_MIN; }
float from_log(int32_t v, float step) { return v <= INT16_MIN ? 0 : std::exp(static_cast<float>(v) * step); }

void pack_props(const std::vector<NotedProp>& props, Writer& w) {
    std::vector<RoundProp> all;
    all.reserve(props.size());
    for (const NotedProp& p : props) {
        if (!finite(p.pos.data(), 3) || !finite(p.turn.data(), 3)) continue;
        RoundProp& r = all.emplace_back();
        r.file_id = p.file_id;
        for (size_t k = 0; k < 3; ++k) {
            r.pos[k] = round_place(p.pos[k]);
            r.turn[k] = round_turn(p.turn[k]);
        }
        r.size = round_log(p.size, kSizeStep);
        r.reach = round_log(p.reach, kReachStep);
    }
    std::ranges::sort(all);
    // Each kind of number in a row of its own: that packs best. The step from the prop before is small,
    // as the props of a model are sorted from west to east.
    w.number(all.size());
    const auto column = [&](auto&& of) {
        int64_t last = 0;
        for (const RoundProp& r : all) {
            const int64_t v = of(r);
            w.step(v - last);
            last = v;
        }
    };
    column([](const RoundProp& r) { return static_cast<int64_t>(r.file_id); });
    for (int k = 0; k < 3; ++k) column([k](const RoundProp& r) { return static_cast<int64_t>(r.pos[k]); });
    for (int k = 0; k < 3; ++k)
        for (const RoundProp& r : all) w.number(static_cast<uint64_t>(r.turn[k]));
    for (const RoundProp& r : all) w.step(r.size);
    column([](const RoundProp& r) { return static_cast<int64_t>(r.reach); });
    // Once for each model, in their order.
    std::map<uint32_t, uint32_t> shapes;
    for (const NotedProp& p : props) shapes.try_emplace(p.file_id, p.shape);
    for (size_t i = 0; i < all.size(); ++i)
        if (i == 0 || all[i].file_id != all[i - 1].file_id) w.number(shapes[all[i].file_id]);
}

void unpack_props(Reader& r, std::vector<NotedProp>& out) {
    const size_t n = r.count();
    out.resize(n);
    const auto column = [&](auto&& put) {
        int64_t last = 0;
        for (NotedProp& p : out) put(p, last += r.step());
    };
    column([](NotedProp& p, int64_t v) { p.file_id = static_cast<uint32_t>(v); });
    for (size_t k = 0; k < 3; ++k) column([k](NotedProp& p, int64_t v) { p.pos[k] = static_cast<float>(v) * kPlaceStep; });
    for (size_t k = 0; k < 3; ++k)
        for (NotedProp& p : out) p.turn[k] = static_cast<float>(static_cast<double>(r.number() % kTurnSteps) * 2 * std::numbers::pi / kTurnSteps);
    for (NotedProp& p : out) p.size = from_log(static_cast<int32_t>(r.step()), kSizeStep);
    column([](NotedProp& p, int64_t v) { p.reach = from_log(static_cast<int32_t>(v), kReachStep); });
    for (size_t i = 0; i < n; ++i)
        out[i].shape = i && out[i].file_id == out[i - 1].file_id ? out[i - 1].shape : static_cast<uint32_t>(r.number());
}

void pack_ground(const NotedGround& g, Writer& w) {
    w.number(static_cast<uint64_t>(g.nx));
    w.number(static_cast<uint64_t>(g.ny));
    w.real(g.side);
    w.real(g.west);
    w.real(g.north);
    if (g.z.size() != static_cast<size_t>(g.nx) * static_cast<size_t>(g.ny)) throw std::runtime_error("ground without its squares");
    std::vector<int32_t> z(g.z.size());
    for (size_t i = 0; i < z.size(); ++i) z[i] = g.z[i] == NotedGround::kNone ? INT32_MIN : round_place(g.z[i]);
    // First where there is ground, then each height as the step from what its neighbours say.
    for (size_t i = 0; i < z.size();) {
        size_t to = i;
        while (to < z.size() && (z[to] == INT32_MIN) == (z[i] == INT32_MIN)) ++to;
        if (i == 0) w.byte(z[0] != INT32_MIN);
        w.number(to - i);
        i = to;
    }
    const auto nx = static_cast<size_t>(g.nx);
    for (size_t i = 0; i < z.size(); ++i) {
        if (z[i] == INT32_MIN) continue;
        const int64_t left = i % nx && z[i - 1] != INT32_MIN ? z[i - 1] : INT32_MIN;
        const int64_t up = i >= nx && z[i - nx] != INT32_MIN ? z[i - nx] : INT32_MIN;
        const int64_t said = left != INT32_MIN && up != INT32_MIN ? (left + up) / 2 : left != INT32_MIN ? left : up != INT32_MIN ? up : 0;
        w.step(z[i] - said);
    }
}

void unpack_ground(Reader& r, NotedGround& g) {
    const uint64_t nx = r.number(), ny = r.number();
    if (nx > 1u << 14 || ny > 1u << 14) throw std::runtime_error("ground too large");
    g.nx = static_cast<int>(nx);
    g.ny = static_cast<int>(ny);
    g.side = r.real();
    g.west = r.real();
    g.north = r.real();
    const size_t n = static_cast<size_t>(nx * ny);
    if (n == 0) return;
    std::vector<int32_t> z(n, INT32_MIN);
    bool there = r.byte() != 0;
    for (size_t i = 0; i < n; there = !there) {
        const uint64_t run = r.number();
        if (run == 0 || run > n - i) throw std::runtime_error("ground damaged");
        if (there) std::fill_n(z.begin() + static_cast<ptrdiff_t>(i), run, 0);
        i += static_cast<size_t>(run);
    }
    g.z.assign(n, NotedGround::kNone);
    for (size_t i = 0; i < n; ++i) {
        if (z[i] == INT32_MIN) continue;
        const int64_t left = i % nx && z[i - 1] != INT32_MIN ? z[i - 1] : INT32_MIN;
        const int64_t up = i >= nx && z[i - nx] != INT32_MIN ? z[i - nx] : INT32_MIN;
        const int64_t said = left != INT32_MIN && up != INT32_MIN ? (left + up) / 2 : left != INT32_MIN ? left : up != INT32_MIN ? up : 0;
        z[i] = static_cast<int32_t>(std::clamp<int64_t>(said + r.step(), -static_cast<int64_t>(kFarthest), static_cast<int64_t>(kFarthest)));
        g.z[i] = static_cast<float>(z[i]) * kPlaceStep;
    }
}

void pack_place(const std::array<float, 3>& p, Writer& w) {
    for (float v : p) w.step(std::isfinite(v) ? round_place(v) : 0);
}
std::array<float, 3> unpack_place(Reader& r) {
    std::array<float, 3> p{};
    for (float& v : p) v = static_cast<float>(r.step()) * kPlaceStep;
    return p;
}

void pack_marker(const NotedMarker& m, Writer& w) {
    w.byte(m.kind);
    w.number(m.id);
    w.number(m.name_text);
    pack_place(m.pos, w);
    w.number(m.shape);
    w.words(m.name);
}
NotedMarker unpack_marker(Reader& r) {
    NotedMarker m;
    m.kind = r.byte();
    m.id = static_cast<uint32_t>(r.number());
    m.name_text = static_cast<uint32_t>(r.number());
    m.pos = unpack_place(r);
    m.shape = r.number();
    m.name = r.words();
    return m;
}

constexpr uint8_t kMapMark = 'm', kMarkersMark = 'k';

std::vector<NotedMarker> markers_on(const castlemist::format::MapMarkers& markers, uint32_t map_file) {
    std::vector<NotedMarker> out;
    for (const uint32_t i : castlemist::format::markers_of_file(markers, map_file)) {
        const castlemist::format::MapMarker& from = markers.all[i];
        NotedMarker& m = out.emplace_back();
        m.kind = static_cast<uint8_t>(from.kind);
        m.id = from.id;
        m.name_text = from.name_text;
        std::copy_n(from.pos, 3, m.pos.begin());
        Shape shape;
        for (const auto& p : from.outline) shape.place(p[0]).place(p[1]);
        m.shape = from.outline.empty() ? 0 : shape.h;
        m.name = from.name;
    }
    return out;
}

} // namespace

const char* noted_part_name(NotedPart::Kind k) {
    switch (k) {
    case NotedPart::Kind::Area: return "Zone";
    case NotedPart::Kind::Plants: return "Plants";
    case NotedPart::Kind::Sea: return "Sea";
    case NotedPart::Kind::Lake: return "Water";
    case NotedPart::Kind::River: return "River";
    case NotedPart::Kind::Pool: return "Pool";
    case NotedPart::Kind::DryRoom: return "Dry room in the sea";
    }
    return "";
}

uint32_t lowest_file_id(Gw2Dat& dat, uint32_t file_id) {
    const std::vector<uint32_t> ids = get_by_file_id(dat, get_by_base_id(dat, file_id));
    return ids.empty() ? file_id : ids.front();
}

MapNote read_map_note(const std::vector<uint8_t>& bytes, const nlohmann::json& struct_template,
                      const std::function<NotedModel(uint32_t)>& model, int squares) {
    Ex ex(bytes, struct_template);
    const auto chunks = ex.chunkList();
    if (std::ranges::none_of(chunks, [](const auto& c) { return c.first == "trn" || c.first == "parm" || c.first == "prp2" || c.first == "havk"; }))
        throw std::runtime_error("this file is not a map");

    MapNote out;
    std::unordered_map<uint32_t, NotedModel> known;
    const auto props = ex.parseMapProps();
    out.props.reserve(props.size());
    for (size_t i = 0; i < props.size(); ++i) {
        const auto& p = props[i];
        NotedProp& to = out.props.emplace_back();
        const auto [it, fresh] = known.try_emplace(p.fileId, NotedModel{p.fileId});
        if (fresh && model) it->second = model(p.fileId);
        to.file_id = it->second.file_id;
        to.shape = it->second.shape;
        std::copy_n(p.pos, 3, to.pos.begin());
        std::copy_n(p.rot, 3, to.turn.begin());
        to.size = p.scale;
        // One prop in four has the square of land it stands on with it: from west and south to east and north.
        to.reach = it->second.reach > 0 ? it->second.reach * std::fabs(p.scale) : std::max(p.bounds[2] - p.bounds[0], p.bounds[3] - p.bounds[1]) / 2;
        if (!std::isfinite(to.reach) || to.reach < 0) to.reach = 0;
        to.prop = static_cast<uint32_t>(i);
    }
    std::vector<std::string> warnings;
    out.ground = ground_of(build_terrain(ex.parseTerrain(), warnings), squares);
    add_areas(ex, out);
    add_plants(ex, out);
    add_water(ex, out);
    return out;
}

void note_markers(MapNote& note, const castlemist::format::MapMarkers& markers, uint32_t map_file) {
    note.markers = markers_on(markers, map_file);
    note.markers_known = markers.error.empty() && !markers.all.empty();
}

std::vector<uint8_t> pack_note(const MapNote& note) {
    Writer w;
    w.byte(kMapMark);
    w.number(kNoteVersion);
    pack_props(note.props, w);
    pack_ground(note.ground, w);
    w.number(note.parts.size());
    for (const NotedPart& p : note.parts) {
        w.byte(static_cast<uint8_t>(p.kind));
        w.number(p.key);
        w.number(p.shape);
        pack_place(p.pos, w);
        w.number(static_cast<uint64_t>(std::isfinite(p.reach) ? std::clamp(p.reach, 0.0f, kFarthest) : 0));
        w.words(p.name);
    }
    w.byte(note.markers_known);
    w.number(note.markers.size());
    for (const NotedMarker& m : note.markers) pack_marker(m, w);
    return std::move(w.out);
}

std::optional<MapNote> unpack_note(std::span<const uint8_t> bytes) {
    try {
        Reader r(bytes);
        if (r.byte() != kMapMark || r.number() != kNoteVersion) return std::nullopt;
        MapNote out;
        unpack_props(r, out.props);
        unpack_ground(r, out.ground);
        out.parts.resize(r.count());
        for (NotedPart& p : out.parts) {
            const uint8_t kind = r.byte();
            if (kind > static_cast<uint8_t>(NotedPart::Kind::DryRoom)) return std::nullopt;
            p.kind = static_cast<NotedPart::Kind>(kind);
            p.key = r.number();
            p.shape = r.number();
            p.pos = unpack_place(r);
            p.reach = static_cast<float>(r.number());
            p.name = r.words();
        }
        out.markers_known = r.byte() != 0;
        out.markers.resize(r.count());
        for (NotedMarker& m : out.markers) m = unpack_marker(r);
        if (!r.at_end()) return std::nullopt;
        return out;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<std::pair<uint32_t, std::vector<NotedMarker>>> marker_notes(const castlemist::format::MapMarkers& markers) {
    std::map<uint32_t, std::vector<NotedMarker>> of;
    for (const castlemist::format::MarkerMap& m : markers.maps)
        if (m.map_file && !of.contains(m.map_file)) of.emplace(m.map_file, markers_on(markers, m.map_file));
    return {std::make_move_iterator(of.begin()), std::make_move_iterator(of.end())};
}

std::vector<uint8_t> pack_marker_notes(const std::vector<std::pair<uint32_t, std::vector<NotedMarker>>>& by_map_file) {
    Writer w;
    w.byte(kMarkersMark);
    w.number(kNoteVersion);
    w.number(by_map_file.size());
    for (const auto& [file, markers] : by_map_file) {
        w.number(file);
        w.number(markers.size());
        for (const NotedMarker& m : markers) pack_marker(m, w);
    }
    return std::move(w.out);
}

std::optional<std::vector<std::pair<uint32_t, std::vector<NotedMarker>>>> unpack_marker_notes(std::span<const uint8_t> bytes) {
    try {
        Reader r(bytes);
        if (r.byte() != kMarkersMark || r.number() != kNoteVersion) return std::nullopt;
        std::vector<std::pair<uint32_t, std::vector<NotedMarker>>> out(r.count());
        for (auto& [file, markers] : out) {
            file = static_cast<uint32_t>(r.number());
            markers.resize(r.count());
            for (NotedMarker& m : markers) m = unpack_marker(r);
        }
        if (!r.at_end()) return std::nullopt;
        return out;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace castlemist::world
