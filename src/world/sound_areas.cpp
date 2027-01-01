/// @file
/// @brief The sound areas: reader and rules (world/sound_areas.h).
#include "castlemist/world/sound_areas.h"

#include "castlemist/format/content_objects.h"
#include "castlemist/world/map_sounds.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>

namespace castlemist::world {

namespace nd = castlemist::cntc;

namespace {

/// The domain of a map's folder in the root pack's folder list, and a map object's field with that folder's code.
constexpr uint32_t kMapFolderDomain = 7, kMapFolderField = 0xd8;
constexpr uint32_t kMapIdField = 0x28, kMapKindField = 0x2c, kOpenMapKind = 5;
constexpr uint32_t kMostPoints = 1u << 16, kMostExtras = 256;
constexpr float kTiny = 1e-6f;
/// How far a point may be above or below an indoor shape and still count.
constexpr float kIndoorSlack = 10.0f;
constexpr float kGlideSeconds = 0.5f;

/// Reads by place in the pack's content: a part of an area can lie in the bytes of another object.
struct Bytes {
    const nd::Pack& p;
    bool ok = true;

    bool has(uint64_t at, uint64_t n) const { return at <= p.content.size() && n <= p.content.size() - at; }
    uint32_t u32(uint64_t at) {
        if (!has(at, 4)) { ok = false; return 0; }
        uint32_t v;
        std::memcpy(&v, p.content.data() + at, 4);
        return v;
    }
    float num(uint64_t at) {
        const uint32_t v = u32(at);
        float f;
        std::memcpy(&f, &v, 4);
        if (!std::isfinite(f)) { ok = false; return 0; }
        return f;
    }
    const nd::Object* owner(uint64_t at) const {
        auto it = std::upper_bound(p.objects.begin(), p.objects.end(), at, [](uint64_t a, const nd::Object& o) { return a < o.begin; });
        if (it == p.objects.begin()) return nullptr;
        --it;
        return at < it->end ? &*it : nullptr;
    }
    /// Where the pointer at @p at goes in this pack.
    std::optional<uint32_t> pointer(uint64_t at) const {
        if (const nd::Object* o = owner(at))
            for (const nd::Ref& r : o->refs)
                if (r.field == at - o->begin) return r.external ? std::nullopt : std::optional(r.target_offset);
        return std::nullopt;
    }
    /// The file slot at @p at: its place in the file list plus one, 0 = none.
    uint32_t file(uint64_t at) const {
        if (const nd::Object* o = owner(at))
            for (const auto& [field, index] : o->files)
                if (field == at - o->begin) return index + 1;
        return 0;
    }
};

float from_decibels(float db) { return std::pow(10.0f, std::clamp(db, -200.0f, 0.0f) / 20.0f); }

bool read_shape(Bytes& b, uint32_t place, SoundAreaShape& s) {
    const uint32_t kind = b.u32(uint64_t(place) + 0x40);
    const auto at = b.pointer(uint64_t(place) + 0x48);
    if (!at) return false;
    const uint64_t o = *at;
    auto position = [&] { for (int k = 0; k < 3; ++k) s.pos[k] = b.num(o + 4 * static_cast<uint64_t>(k)); };
    auto points = [&](uint64_t field, uint32_t numbers) {
        const auto first = b.pointer(o + field);
        const uint32_t n = b.u32(o + field + 8);
        if (!first || n == 0 || n > kMostPoints || !b.has(*first, uint64_t(n) * numbers * 4)) return false;
        s.points.resize(size_t(n) * numbers);
        for (size_t i = 0; i < s.points.size(); ++i) s.points[i] = b.num(*first + 4 * i);
        return true;
    };
    switch (kind) {
    case 0:
        s.kind = SoundAreaShape::Kind::Cylinder;
        position();
        s.height = b.num(o + 0x10);
        s.radius = b.num(o + 0x14);
        return b.ok;
    case 2:
        s.kind = SoundAreaShape::Kind::Point;
        position();
        return b.ok;
    case 3:
        s.kind = SoundAreaShape::Kind::Prism;
        s.low = b.num(o + 0x14);
        s.high = b.num(o + 0x18);
        if (s.high < s.low) std::swap(s.low, s.high);
        return points(0, 2) && b.ok;
    case 4:
        s.kind = SoundAreaShape::Kind::Sphere;
        position();
        s.radius = b.num(o + 0x10);
        return b.ok;
    case 5:
        s.kind = SoundAreaShape::Kind::Tube;
        s.closed = (b.u32(o) & 1) != 0;
        return points(8, 4) && b.ok;
    default: return false;
    }
}

bool read_area(const nd::Pack& p, const nd::Object& o, SoundArea& a) {
    Bytes b{p};
    const uint64_t at = o.begin;
    const auto place = b.pointer(at + 0x38), body = b.pointer(at + 0x40);
    const uint32_t kind = b.u32(at + 0x28);
    if (!place || !body || kind > 1) return false;
    a.dataId = b.u32(at + 0x14);
    a.region = kind == 1;
    a.underwater = b.u32(at + 0x2c) != 0;
    a.offAtStart = b.u32(at + 0x30) != 0;
    a.switched = b.u32(at + 0x58) != 0;   // it has a tag
    a.volume = from_decibels(b.num(at + 0x48));
    a.script = b.file(*body);
    if (a.region) {
        const uint64_t r = *body;
        a.inside = b.file(r + 0x10);
        a.indoors = std::clamp(b.num(r + 0x18), 0.0f, 1.0f);
        a.fade = b.num(r + 0x1c);
        a.tall = b.num(r + 0x20);
        a.priority = static_cast<int32_t>(b.u32(r + 0x24));
        a.covers = b.u32(r + 0x28) == 1;
        const uint32_t n = b.u32(r + 0x38);
        if (n > kMostExtras) return false;
        if (n) {
            const auto first = b.pointer(r + 0x30);
            if (!first) return false;
            for (uint64_t i = 0; i < n; ++i) {
                const uint64_t e = *first + i * 0x28;
                SoundAreaExtra x{b.file(e + 0x10), from_decibels(b.num(e + 0x18))};
                if (x.script) a.extras.push_back(x);
            }
        }
    }
    return b.ok && read_shape(b, *place, a.shape);
}

float square(float v) { return v * v; }

/// Whether (x, y) is in the closed line of corners (x, y at 0 and 1 of every @p stride numbers): it winds around it.
bool in_polygon(const std::vector<float>& pts, size_t stride, float x, float y) {
    int winding = 0;
    const size_t n = pts.size() / stride;
    for (size_t i = 0; i < n; ++i) {
        const float* a = &pts[i * stride];
        const float* b = &pts[(i + 1) % n * stride];
        const float side = (b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1]);
        if (a[1] <= y) winding += b[1] > y && side > 0;
        else winding -= b[1] <= y && side < 0;
    }
    return winding != 0;
}

void nearest_of_prism(const SoundAreaShape& s, const float ear[3], float out[3]) {
    out[0] = ear[0], out[1] = ear[1];
    out[2] = std::clamp(ear[2], s.low, s.high);
    if (in_polygon(s.points, 2, ear[0], ear[1])) return;
    const size_t n = s.points.size() / 2;
    float best = std::numeric_limits<float>::max();
    for (size_t i = 0; i < n; ++i) {
        const float* a = &s.points[i * 2];
        const float* b = &s.points[(i + 1) % n * 2];
        const float d[2] = {b[0] - a[0], b[1] - a[1]};
        const float len = square(d[0]) + square(d[1]);
        const float t = len > 0 ? std::clamp(((ear[0] - a[0]) * d[0] + (ear[1] - a[1]) * d[1]) / len, 0.0f, 1.0f) : 0.0f;
        const float q[2] = {a[0] + d[0] * t, a[1] + d[1] * t};
        const float far = square(q[0] - ear[0]) + square(q[1] - ear[1]);
        if (far < best) best = far, out[0] = q[0], out[1] = q[1];
    }
}

/// The nearest point of the middle line's surface: each stretch is as thick as its two ends say.
void nearest_of_tube(const SoundAreaShape& s, const float ear[3], float out[3]) {
    std::copy(s.points.begin(), s.points.begin() + 3, out);
    const size_t n = s.points.size() / 4, stretches = s.closed ? n : n - 1;
    float best = std::numeric_limits<float>::max();
    for (size_t i = 0; i < stretches; ++i) {
        const float* a = &s.points[i * 4];
        const float* b = &s.points[(i + 1) % n * 4];
        const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float len = square(d[0]) + square(d[1]) + square(d[2]);
        if (!(len > 1e-12f) || (a[3] < kTiny && b[3] < kTiny)) continue;
        const float t = std::clamp(((ear[0] - a[0]) * d[0] + (ear[1] - a[1]) * d[1] + (ear[2] - a[2]) * d[2]) / len, 0.0f, 1.0f);
        const float q[3] = {a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t};
        const float far = std::sqrt(square(ear[0] - q[0]) + square(ear[1] - q[1]) + square(ear[2] - q[2]));
        const float thick = a[3] + (b[3] - a[3]) * t;
        if (far <= thick) {
            std::copy(ear, ear + 3, out);
            return;
        }
        if (far - thick >= best) continue;
        best = far - thick;
        for (int k = 0; k < 3; ++k) out[k] = q[k] + (ear[k] - q[k]) / far * thick;
    }
}

/// @p middle: the height lies half above and half below the point (a region); else the point is its foot (a source).
void nearest_of_cylinder(const SoundAreaShape& s, const float ear[3], bool middle, float out[3]) {
    const float dx = ear[0] - s.pos[0], dy = ear[1] - s.pos[1], far = std::sqrt(dx * dx + dy * dy), half = std::fabs(s.height) * 0.5f;
    if (!middle && far < s.radius && ear[2] <= s.pos[2] && ear[2] >= s.pos[2] - s.height) {
        std::copy(ear, ear + 3, out);
        return;
    }
    const float k = far >= s.radius && far > 0 ? s.radius / far : 1.0f;
    out[0] = s.pos[0] + dx * k;
    out[1] = s.pos[1] + dy * k;
    out[2] = std::clamp(ear[2], s.pos[2] - half, s.pos[2] + half);
}

} // namespace

std::vector<FoundSoundArea> find_sound_areas(const nd::Pack& pack, size_t* lost) {
    std::vector<FoundSoundArea> out;
    for (const nd::Object& o : pack.objects) {
        if (o.type != kSoundAreaType) continue;
        FoundSoundArea f;
        f.folder = o.namespace_index;
        if (!read_area(pack, o, f.area)) {
            if (lost) ++*lost;
            continue;
        }
        if (!o.name_from_owner) f.area.name = o.code_name;
        out.push_back(std::move(f));
    }
    return out;
}

SoundAreaTable join_sound_areas(std::vector<FoundSoundArea> found, const std::vector<uint32_t>& files,
                                std::span<const castlemist::cschema::ContentNamespace> folders) {
    SoundAreaTable out;
    if (found.empty()) return out;
    const castlemist::cschema::ContentObjectNames names;
    auto file = [&](uint32_t slot) { return slot && slot - 1 < files.size() ? files[slot - 1] : 0u; };
    for (FoundSoundArea& f : found) {
        std::optional<uint32_t> row = f.folder;
        // A folder is at most as deep as the list is long.
        for (size_t depth = 0; row && *row < folders.size() && folders[*row].domain != kMapFolderDomain; ++depth)
            row = depth < folders.size() ? folders[*row].parent_index : std::nullopt;
        if (!row || *row >= folders.size() || folders[*row].name_code.empty()) {
            ++out.lost;
            continue;
        }
        SoundArea& a = f.area;
        a.script = file(a.script);
        a.inside = file(a.inside);
        for (SoundAreaExtra& x : a.extras) x.script = file(x.script);
        const size_t dot = a.name.find('.');   // the code of its folder, a dot, the code of its own name
        a.name = dot == std::string::npos ? std::string()
                                          : std::string(names.find(folders[f.folder].name_code, std::string_view(a.name).substr(dot + 1)));
        std::string key;
        for (const char16_t c : folders[*row].name_code) key += c < 0x80 ? static_cast<char>(c) : '?';
        out.maps[key].push_back(std::move(a));
    }
    for (auto& [key, list] : out.maps)
        std::stable_sort(list.begin(), list.end(), [](const SoundArea& x, const SoundArea& y) { return x.dataId < y.dataId; });
    return out;
}

const std::vector<SoundArea>* sound_areas_of(const SoundAreaTable& table, const nd::PackSet& packs, uint32_t mapFile) {
    if (!mapFile) return nullptr;
    const std::vector<uint32_t>& files = packs.shared_file_refs();
    struct Best { const std::vector<SoundArea>* areas; bool open; uint32_t id; };
    std::optional<Best> best;
    for (const nd::Pack& p : packs.packs)
        for (const nd::Object& o : p.objects) {
            if (o.type != kMapObjectType) continue;
            if (std::none_of(o.files.begin(), o.files.end(), [&](const auto& f) { return f.second < files.size() && files[f.second] == mapFile; }))
                continue;
            const auto folder = std::find_if(o.strings.begin(), o.strings.end(), [](const auto& s) { return s.first == kMapFolderField; });
            const auto it = folder != o.strings.end() ? table.maps.find(folder->second) : table.maps.end();
            if (it == table.maps.end()) continue;
            const Best b{&it->second, p.u32(o, kMapKindField) == kOpenMapKind, p.u32(o, kMapIdField)};
            const bool better = !best || (b.open != best->open ? b.open
                                          : b.open || b.areas->size() == best->areas->size() ? b.id < best->id
                                                                                             : b.areas->size() > best->areas->size());
            if (better) best = b;
        }
    return best ? best->areas : nullptr;
}

void nearest_of_source(const SoundAreaShape& s, const float ear[3], float out[3]) {
    switch (s.kind) {
    case SoundAreaShape::Kind::Point: std::copy(s.pos, s.pos + 3, out); return;
    case SoundAreaShape::Kind::Cylinder: nearest_of_cylinder(s, ear, false, out); return;
    case SoundAreaShape::Kind::Prism: nearest_of_prism(s, ear, out); return;
    case SoundAreaShape::Kind::Tube: nearest_of_tube(s, ear, out); return;
    case SoundAreaShape::Kind::Sphere: {
        const float d[3] = {ear[0] - s.pos[0], ear[1] - s.pos[1], ear[2] - s.pos[2]};
        const float far = std::sqrt(square(d[0]) + square(d[1]) + square(d[2]));
        const float k = far > s.radius ? s.radius / far : 1.0f;
        for (int i = 0; i < 3; ++i) out[i] = s.pos[i] + d[i] * k;
        return;
    }
    }
}

float sound_area_share(const SoundArea& a, const float ear[3]) {
    const SoundAreaShape& s = a.shape;
    const float tall = std::max(a.tall, kTiny);
    float far;
    if (s.kind == SoundAreaShape::Kind::Point) return 0;   // the game gives such a region no room
    if (s.kind == SoundAreaShape::Kind::Sphere) {
        const float flat = square(ear[0] - s.pos[0]) + square(ear[1] - s.pos[1]), dz = ear[2] - s.pos[2];
        if (std::sqrt(flat + square(dz)) < s.radius) return 1;
        far = std::max(std::sqrt(flat + square(dz / tall)) - s.radius, 0.0f);
    } else {
        float q[3];
        if (s.kind == SoundAreaShape::Kind::Cylinder) nearest_of_cylinder(s, ear, true, q);
        else nearest_of_source(s, ear, q);
        far = std::sqrt(square(q[0] - ear[0]) + square(q[1] - ear[1]) + square((q[2] - ear[2]) / tall));
    }
    return far < a.fade ? std::clamp(1.0f - far / a.fade, 0.0f, 1.0f) : 0.0f;
}

int room_at(const std::vector<castlemist::model::Extractor::MapAreas::Area>& areas, const float ear[3]) {
    for (size_t k = 0; k < areas.size(); ++k) {
        const auto& a = areas[k];
        if ((a.flags & 2) || a.points.size() < 9) continue;
        float top = std::numeric_limits<float>::max(), foot = -top;
        for (size_t i = 2; i < a.points.size(); i += 3) top = std::min(top, a.points[i]), foot = std::max(foot, a.points[i]);
        if (ear[2] < top - a.height - kIndoorSlack || ear[2] > foot + kIndoorSlack) continue;
        if (in_polygon(a.points, 3, ear[0], ear[1])) return static_cast<int>(k);
    }
    return -1;
}

bool ear_indoors(const std::vector<castlemist::model::Extractor::MapAreas::Area>& areas, const float ear[3]) { return room_at(areas, ear) >= 0; }

SoundAreaMix mix_sound_areas(std::span<const SoundArea> areas, const float ear[3], bool indoors, bool underwater) {
    SoundAreaMix out;
    std::vector<SoundAreaMix::Level> cover;
    for (size_t i = 0; i < areas.size(); ++i) {
        const SoundArea& a = areas[i];
        if (!a.region || a.offAtStart || (underwater && !a.underwater)) continue;
        const float share = sound_area_share(a, ear);
        if (share > 0) (a.covers ? cover : out.levels).push_back({static_cast<uint32_t>(i), share, share});
    }
    std::stable_sort(cover.begin(), cover.end(), [&](const auto& x, const auto& y) { return areas[x.area].priority > areas[y.area].priority; });
    float left = 1, outside = 1;
    bool found = !indoors;
    for (SoundAreaMix::Level& l : cover) {
        if (!found && areas[l.area].inside) found = true, outside = areas[l.area].indoors;
        l.outside = l.inside = left * l.outside;
        left = std::max(left - l.outside, 0.0f);
        if (left < kTiny) left = 0;
    }
    for (SoundAreaMix::Level& l : cover) l.outside *= outside;
    // The ear is in what is heard most; what is only added counts where nothing covers.
    const std::vector<SoundAreaMix::Level>& who = cover.empty() ? out.levels : cover;
    const auto most = std::max_element(who.begin(), who.end(), [](const auto& x, const auto& y) { return x.inside < y.inside; });
    if (most != who.end()) out.in = static_cast<int>(most->area);
    out.levels.insert(out.levels.begin(), cover.begin(), cover.end());
    out.map = left * outside;
    return out;
}

void SoundGlide::step(float seconds, float target) {
    // A spring that does not swing over, solved for one step of any length.
    const float w = 2.0f / kGlideSeconds, x = w * seconds;
    const float e = 1.0f / (1.0f + x + 0.5f * x * x + x * x * x / 6.0f);
    const float off = at - target, push = (speed + w * off) * seconds;
    speed = (speed - w * push) * e;
    at = target + (off + push) * e;
}

} // namespace castlemist::world
