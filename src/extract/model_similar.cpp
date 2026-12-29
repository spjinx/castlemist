/// @file
/// @brief Fingerprints of models and the search for similar ones (model_similar.h).

#include "castlemist/extract/model_similar.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace castlemist::extract {

namespace {

constexpr uint8_t kLayout = 1;          // the first byte of a packed fingerprint
constexpr uint64_t kHashMask = (uint64_t(1) << 48) - 1;

// ---- thresholds, chosen on pictures (docs/research/gw2-similar-models.md)

constexpr uint32_t kRealMesh = 60;       // triangles: a smaller mesh (a box, a card) is in everything
constexpr float kRealShare = 0.05f;      // of the larger model's triangles
constexpr uint32_t kShapeTriangles = 30; // below this a shape says nothing
constexpr int kShapePoints = 8;          // places of the sample two models fill between them
constexpr float kNearlyPoints = 0.6f, kAlikePoints = 0.3f;
constexpr float kNearlySpread = 0.03f, kAlikeSpread = 0.06f;
constexpr float kPartSpread = 0.25f, kPartPoints = 0.4f;   // two pots with other flowers share the pot's points only
constexpr int kSameSize = 15, kNearlySize = 43, kAlikeSize = 141;  // 1, 3 and 10 %, in ModelPrint::size steps
constexpr int kAlikeArea = 295;                                     // 22 %
constexpr uint32_t kRealSkeleton = 4;    // bones: "root" alone is in 92,000 models

uint64_t mix(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ull;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

struct Point {
    float v[3];
};

Point point_at(const MeshBytes& m, uint32_t i) {
    Point p;
    std::memcpy(p.v, m.points + static_cast<size_t>(i) * m.stride, 12);
    for (float& f : p.v)
        if (!(std::fabs(f) < 1e6f)) f = 0;   // not a number, or no place in a model
    return p;
}

// The point's cell in a grid of @p per_unit cells a unit. The grid's offset keeps cell walls
// off the round numbers modellers snap to, where float noise would decide the cell.
uint64_t cell(const Point& p, float per_unit) {
    uint64_t h = 0;
    for (float f : p.v)
        h = mix(h * 31 + static_cast<uint64_t>(static_cast<int64_t>(std::floor(f * per_unit + 0.3719f))) +
                0x9e3779b97f4a7c15ull);
    return h;
}

uint16_t steps(double v) {   // 1024 a doubling, from 1/64
    return static_cast<uint16_t>(std::clamp(std::lround((std::log2(std::max(v, 1.0 / 64)) + 6) * 1024), 0l, 65535l));
}

} // namespace

uint32_t ModelPrint::triangles() const {
    uint64_t n = 0;
    for (const MeshPrint& m : meshes) n += m.triangles;
    return static_cast<uint32_t>(std::min<uint64_t>(n, UINT32_MAX));
}

ModelPrint make_model_print(std::span<const MeshBytes> meshes, const std::vector<std::string>& bone_names) {
    ModelPrint out;
    std::array<uint32_t, 32> least;
    least.fill(UINT32_MAX);
    struct Face {
        float at[3];
        float area;
    };
    std::vector<Face> faces;
    std::vector<uint64_t> fine, coarse;
    float lo[3] = {}, hi[3] = {};
    double area = 0, centre[3] = {};
    bool any = false;
    for (const MeshBytes& m : meshes) {
        if (!m.points || !m.indices || m.stride < 12) continue;
        fine.resize(m.vertices);
        coarse.resize(m.vertices);
        for (uint32_t i = 0; i < m.vertices; ++i) {
            const Point p = point_at(m, i);
            fine[i] = cell(p, 32);
            coarse[i] = cell(p, 4);
        }
        // A triangle's three vertices; false when one is missing.
        const auto corners = [&m](uint32_t t, uint32_t (&id)[3]) {
            const uint8_t* p = m.indices + static_cast<size_t>(t) * 6;
            for (int k = 0; k < 3; ++k) id[k] = static_cast<uint32_t>(p[2 * k] | (p[2 * k + 1] << 8));
            return id[0] < m.vertices && id[1] < m.vertices && id[2] < m.vertices;
        };
        // All in one cell, a mesh has no shape (a speck, or points that are no numbers): its
        // hash would be that of every other such mesh.
        std::optional<uint64_t> first;
        bool shaped = false;
        for (uint32_t t = 0; t < m.triangles && !shaped; ++t) {
            uint32_t id[3];
            if (!corners(t, id)) continue;
            if (!first) first = fine[id[0]];
            shaped = fine[id[0]] != *first || fine[id[1]] != *first || fine[id[2]] != *first;
        }
        if (!shaped) continue;
        MeshPrint s;
        for (uint32_t t = 0; t < m.triangles; ++t) {
            uint32_t id[3];
            if (!corners(t, id)) continue;
            s.hash += mix(fine[id[0]] + fine[id[1]] + fine[id[2]]);
            ++s.triangles;
            Point c[3];
            Face f{};
            for (int q = 0; q < 3; ++q) {
                c[q] = point_at(m, id[q]);
                const uint64_t h = coarse[id[q]];
                uint32_t& place = least[h & 31];
                place = std::min(place, static_cast<uint32_t>(h >> 32));
                for (int k = 0; k < 3; ++k) {
                    lo[k] = any ? std::min(lo[k], c[q].v[k]) : c[q].v[k];
                    hi[k] = any ? std::max(hi[k], c[q].v[k]) : c[q].v[k];
                    f.at[k] += c[q].v[k] / 3;
                }
                any = true;
            }
            float a[3], b[3];
            for (int k = 0; k < 3; ++k) {
                a[k] = c[1].v[k] - c[0].v[k];
                b[k] = c[2].v[k] - c[0].v[k];
            }
            const float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
            f.area = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) / 2;
            area += f.area;
            for (int k = 0; k < 3; ++k) centre[k] += static_cast<double>(f.area) * f.at[k];
            faces.push_back(f);
        }
        if (!s.triangles) continue;
        s.hash &= kHashMask;
        out.meshes.push_back(s);
    }
    if (!out.meshes.empty()) {
        for (size_t i = 0; i < 32; ++i)
            if (least[i] != UINT32_MAX) out.points[i] = static_cast<uint8_t>(1 + least[i] % 255);
        double diagonal = 0;
        for (size_t k = 0; k < 3; ++k) {
            const double d = static_cast<double>(hi[k]) - lo[k];
            out.size[k] = steps(d);
            diagonal += d * d;
        }
        out.area = steps(area);
        if (area > 0) {
            double part[32] = {};
            for (const Face& f : faces) {
                double away = 0;
                for (int k = 0; k < 3; ++k) {
                    const float d = hi[k] - lo[k];
                    const int slice = d > 0 ? std::clamp(static_cast<int>((f.at[k] - lo[k]) / d * 8), 0, 7) : 0;
                    part[k * 8 + slice] += f.area;
                    const double r = f.at[k] - centre[k] / area;
                    away += r * r;
                }
                part[24 + std::clamp(static_cast<int>(std::sqrt(away / std::max(diagonal, 1e-9)) * 12), 0, 7)] += f.area;
            }
            for (size_t i = 0; i < 32; ++i) out.spread[i] = static_cast<uint8_t>(std::lround(part[i] / area * 255));
        }
    }
    uint64_t names = 0;
    for (const std::string& n : bone_names) {
        uint64_t h = 1469598103934665603ull;
        for (char c : n) h = (h ^ static_cast<uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 1099511628211ull;
        names += mix(h);
    }
    out.bones = static_cast<uint32_t>(bone_names.size());
    if (out.bones) out.bone_hash = std::max<uint32_t>(1, static_cast<uint32_t>(mix(names) >> 32));
    return out;
}

// ------------------------------------------------------------ the bytes --

namespace {

void put(std::vector<uint8_t>& o, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) o.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void put_count(std::vector<uint8_t>& o, uint32_t v) {
    for (; v >= 128; v >>= 7) o.push_back(static_cast<uint8_t>(v | 128));
    o.push_back(static_cast<uint8_t>(v));
}

struct Bytes {
    std::span<const uint8_t> d;
    size_t at = 0;
    bool ok = true;
    uint64_t take(int n) {
        if (d.size() - at < static_cast<size_t>(n)) {
            ok = false;
            at = d.size();
            return 0;
        }
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) v |= static_cast<uint64_t>(d[at++]) << (8 * i);
        return v;
    }
    uint32_t count() {
        uint64_t v = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            const uint64_t b = take(1);
            v |= (b & 127) << shift;
            if (b & 128) continue;
            if (v > UINT32_MAX) ok = false;
            return static_cast<uint32_t>(v);
        }
        ok = false;
        return 0;
    }
};

} // namespace

std::vector<uint8_t> pack_model_print(const ModelPrint& s) {
    std::vector<uint8_t> o;
    o.reserve(90 + s.meshes.size() * 8);
    o.push_back(kLayout);
    put_count(o, s.bones);
    if (s.bones) put(o, s.bone_hash, 4);
    for (uint16_t v : s.size) put(o, v, 2);
    put(o, s.area, 2);
    o.insert(o.end(), s.points.begin(), s.points.end());
    o.insert(o.end(), s.spread.begin(), s.spread.end());
    put_count(o, static_cast<uint32_t>(s.meshes.size()));
    for (const MeshPrint& m : s.meshes) {
        put(o, m.hash, 6);
        put_count(o, m.triangles);
    }
    return o;
}

std::optional<ModelPrint> unpack_model_print(std::span<const uint8_t> bytes) {
    Bytes in{bytes};
    if (in.take(1) != kLayout) return std::nullopt;
    ModelPrint s;
    s.bones = in.count();
    if (s.bones) s.bone_hash = static_cast<uint32_t>(in.take(4));
    for (uint16_t& v : s.size) v = static_cast<uint16_t>(in.take(2));
    s.area = static_cast<uint16_t>(in.take(2));
    for (uint8_t& v : s.points) v = static_cast<uint8_t>(in.take(1));
    for (uint8_t& v : s.spread) v = static_cast<uint8_t>(in.take(1));
    const uint32_t n = in.count();
    if (!in.ok || n > (bytes.size() - in.at) / 7) return std::nullopt;   // a mesh takes seven bytes or more
    s.meshes.resize(n);
    for (MeshPrint& m : s.meshes) {
        m.hash = in.take(6);
        m.triangles = in.count();
    }
    if (!in.ok || in.at != bytes.size()) return std::nullopt;
    return s;
}

// ------------------------------------------------------------- comparing --

bool ModelPrints::add(uint32_t base_id, std::span<const uint8_t> packed, uint32_t rig_base) {
    const std::optional<ModelPrint> s = unpack_model_print(packed);
    if (s) add(base_id, *s, rig_base);
    return s.has_value();
}

void ModelPrints::add(uint32_t base_id, const ModelPrint& s, uint32_t rig_base) {
    Row r;
    r.base = base_id;
    r.rig = rig_base;
    r.first = static_cast<uint32_t>(meshes_.size());
    r.count = static_cast<uint32_t>(s.meshes.size());
    r.triangles = s.triangles();
    r.bones = s.bones;
    r.bone_hash = s.bone_hash;
    for (const MeshPrint& m : s.meshes) r.all += mix(m.hash + 1);
    r.points = s.points;
    r.spread = s.spread;
    r.size = s.size;
    r.area = s.area;
    meshes_.insert(meshes_.end(), s.meshes.begin(), s.meshes.end());
    // The index hands them over by base id: nearly always the end.
    const auto at = rows_.empty() || rows_.back().base < base_id
                        ? rows_.end()
                        : std::lower_bound(rows_.begin(), rows_.end(), base_id,
                                           [](const Row& x, uint32_t b) { return x.base < b; });
    if (at != rows_.end() && at->base == base_id) *at = r;
    else rows_.insert(at, r);
}

const ModelPrints::Row* ModelPrints::row_of(uint32_t base_id) const {
    const auto at = std::lower_bound(rows_.begin(), rows_.end(), base_id,
                                     [](const Row& x, uint32_t b) { return x.base < b; });
    return at != rows_.end() && at->base == base_id ? &*at : nullptr;
}

uint32_t ModelPrints::meshes_of(uint32_t base_id) const {
    const Row* r = row_of(base_id);
    return r ? r->count : 0;
}

std::vector<SimilarModel> ModelPrints::find(uint32_t base_id) const {
    std::vector<SimilarModel> out;
    const Row* const q = row_of(base_id);
    if (!q || !q->count) return out;
    std::unordered_map<uint64_t, uint32_t> mine;   // hash -> how many of its meshes
    for (uint32_t i = 0; i < q->count; ++i) ++mine[meshes_[q->first + i].hash];
    std::unordered_map<uint64_t, uint32_t> used;

    for (const Row& r : rows_) {
        if (r.base == q->base || !r.count) continue;
        SimilarModel m;
        m.base_id = r.base;
        m.meshes = r.count;

        int same = 0, filled = 0;
        for (size_t i = 0; i < 32; ++i) {
            filled += (q->points[i] | r.points[i]) != 0;
            same += q->points[i] != 0 && q->points[i] == r.points[i];
        }
        m.points = filled ? static_cast<float>(same) / static_cast<float>(filled) : 0;
        int size_off = 0;
        for (size_t k = 0; k < 3; ++k) size_off = std::max(size_off, std::abs(int(q->size[k]) - int(r.size[k])));
        const int area_off = std::abs(int(q->area) - int(r.area));
        const bool same_size = size_off <= kAlikeSize && area_off <= kAlikeArea;
        if (same_size || same) {
            int off = 0;
            for (size_t i = 0; i < 32; ++i) off += std::abs(int(q->spread[i]) - int(r.spread[i]));
            m.spread = static_cast<float>(off) / (4 * 255);
        }

        // The meshes in common; one the model has twice counts twice when both do.
        uint64_t shared = 0;
        bool real = false;
        used.clear();
        for (uint32_t i = 0; i < r.count; ++i) {
            const MeshPrint& s = meshes_[r.first + i];
            const auto it = mine.find(s.hash);
            if (it == mine.end() || used[s.hash] >= it->second) continue;
            ++used[s.hash];
            ++m.shared_meshes;
            shared += s.triangles;
            real = real || s.triangles >= kRealMesh;
        }
        const uint32_t larger = std::max(q->triangles, r.triangles);
        const bool telling = std::min(q->triangles, r.triangles) >= kShapeTriangles;
        // An export writes the same mesh again with other float noise, or splits its quads the
        // other way: as many triangles, and the points or the surface in the same places.
        const bool again = q->triangles == r.triangles && q->count == r.count && size_off <= kSameSize &&
                           ((filled >= 4 && m.points >= 0.9f) || (telling && m.spread <= 0.01f && area_off <= kSameSize));
        if ((q->all == r.all && q->count == r.count) || again) {
            m.kind = SimilarKind::SameMesh;   // similar_models() knows the textures
            m.shared_meshes = r.count;
        } else if (real && static_cast<float>(shared) >= kRealShare * static_cast<float>(larger)) {
            m.kind = SimilarKind::SharesMeshes;
        } else if (telling && ((filled >= kShapePoints && m.points >= kNearlyPoints) ||
                               (same_size && size_off <= kNearlySize && m.spread <= kNearlySpread))) {
            m.kind = SimilarKind::NearlySame;
        } else if (telling && ((filled >= kShapePoints && m.points >= (m.spread <= kPartSpread ? kAlikePoints : kPartPoints)) ||
                               (same_size && m.spread <= kAlikeSpread))) {
            m.kind = SimilarKind::Alike;
        } else if ((q->rig && (q->rig == r.rig || q->rig == r.base)) || (r.rig && r.rig == q->base) ||
                   (q->bones >= kRealSkeleton && q->bones == r.bones && q->bone_hash == r.bone_hash)) {
            m.kind = SimilarKind::SameSkeleton;
        } else {
            continue;
        }
        out.push_back(m);
    }
    const auto closeness = [](const SimilarModel& m) {
        return m.kind == SimilarKind::SharesMeshes
                   ? static_cast<float>(m.shared_meshes) / static_cast<float>(std::max(1u, m.meshes)) + m.points
                   : m.points - m.spread;
    };
    std::sort(out.begin(), out.end(), [&](const SimilarModel& a, const SimilarModel& b) {
        if (a.kind != b.kind) return a.kind < b.kind;
        const float x = closeness(a), y = closeness(b);
        return x != y ? x > y : a.base_id < b.base_id;
    });
    return out;
}

// ----------------------------------------------------------- the open index --

namespace {

/// The fingerprints of the index that answered last.
struct Kept {
    std::mutex m;
    db::ConnectionState of;
    int64_t version = 0;
    std::shared_ptr<const ModelPrints> shapes;
};
Kept& kept() {
    static Kept k;
    return k;
}

} // namespace

SimilarAnswer similar_models(uint32_t base_id, size_t max) {
    SimilarAnswer a;
    const auto answer = [&](SimilarAnswer::State s, const char* why) {
        a.state = s;
        a.why = why;
        return a;
    };
    const db::ConnectionState now = db::connection_state();
    if (!now.connection || !now.usable)
        return answer(SimilarAnswer::NoIndex, "Similar models need the index. Open or build it first.");
    if (db::clue_revision_of(db::status().clue_provenance) < db::kModelShapeClueRevision)
        return answer(SimilarAnswer::OldIndex, "This index is from an older version. To see similar models, update it with File > Build Index DB.");
    constexpr const char* kUnread = "The index could not be read. Open it again to see similar models.";

    std::shared_ptr<const ModelPrints> shapes;
    {
        Kept& k = kept();
        const std::lock_guard<std::mutex> lock(k.m);
        const db::ChangeToken token = db::change_token(now.connection);
        if (!token.current) return answer(SimilarAnswer::Failed, kUnread);
        if (!k.shapes || !(k.of == now) || k.version != token.version) {
            k.shapes.reset();
            auto fresh = std::make_shared<ModelPrints>();
            if (!db::load_model_shapes([&](uint32_t base, std::span<const uint8_t> bytes, uint32_t rig) {
                    fresh->add(base, bytes, rig);
                }))
                return answer(SimilarAnswer::Failed, kUnread);
            k.of = now;
            k.version = token.version;
            k.shapes = std::move(fresh);
        }
        shapes = k.shapes;
    }
    if (!shapes->meshes_of(base_id))
        return answer(SimilarAnswer::NoMeshes, "This file has no meshes to compare.");

    std::vector<SimilarModel> all = shapes->find(base_id);
    // The same meshes come first: whether the textures are the same too decides the kind.
    std::vector<uint32_t> bases{base_id};
    size_t same = 0;
    while (same < all.size() && all[same].kind <= SimilarKind::SameMesh) bases.push_back(all[same++].base_id);
    const std::optional<std::vector<std::vector<uint32_t>>> textures = db::model_texture_bases(bases);
    if (!textures) return answer(SimilarAnswer::Failed, kUnread);
    for (size_t i = 0; i < same; ++i)
        all[i].kind = same_mesh_kind((*textures)[0], (*textures)[i + 1]);
    std::stable_sort(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(same),
                     [](const SimilarModel& x, const SimilarModel& y) { return x.kind < y.kind; });
    a.total = all.size();
    for (const SimilarModel& m : all) ++a.found[static_cast<size_t>(m.kind)];
    if (all.size() > max) all.resize(max);

    bases.assign(1, base_id);
    for (const SimilarModel& m : all) bases.push_back(m.base_id);
    const std::optional<std::vector<uint32_t>> files = db::lowest_file_ids(bases);
    if (!files) return answer(SimilarAnswer::Failed, kUnread);
    for (size_t i = 0; i < all.size(); ++i) {
        all[i].file_id = (*files)[i + 1];
        all[i].older = all[i].file_id && all[i].file_id < (*files)[0];
    }
    a.models = std::move(all);
    a.state = SimilarAnswer::Ready;
    return a;
}

SimilarKind same_mesh_kind(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    if (a.empty() || b.empty()) return SimilarKind::SameMesh;
    return a == b ? SimilarKind::SameModel : SimilarKind::Recolour;
}

std::string similar_text(const SimilarModel& m) {
    switch (m.kind) {
    case SimilarKind::SameModel: return "Same model, same textures";
    case SimilarKind::Recolour: return "Same mesh, other textures";
    case SimilarKind::SameMesh: return "Same mesh";
    case SimilarKind::SharesMeshes:
        if (m.shared_meshes == m.meshes) return m.meshes == 1 ? "Shares its only mesh" : "Shares all its " + std::to_string(m.meshes) + " meshes";
        return "Shares " + std::to_string(m.shared_meshes) + " of " + std::to_string(m.meshes) + " meshes";
    case SimilarKind::NearlySame:
        if (!m.file_id) return "Nearly the same shape";
        return m.older ? "Nearly the same shape, older file" : "Nearly the same shape, newer file";
    case SimilarKind::Alike: return "Looks much alike";
    case SimilarKind::SameSkeleton: return "Same skeleton";
    }
    return {};
}

const char* similar_word(SimilarKind k) {
    switch (k) {
    case SimilarKind::SameModel: return "same-model";
    case SimilarKind::Recolour: return "recolour";
    case SimilarKind::SameMesh: return "same-mesh";
    case SimilarKind::SharesMeshes: return "shares-meshes";
    case SimilarKind::NearlySame: return "nearly-same";
    case SimilarKind::Alike: return "alike";
    case SimilarKind::SameSkeleton: return "same-skeleton";
    }
    return "?";
}

} // namespace castlemist::extract
