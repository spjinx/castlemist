#include "castlemist/format/model_collision.h"

#include "castlemist/core/packfile.h"

#include <new>
#include <string>
#include <utility>

namespace castlemist::format {
namespace {

using core::Bytes;
using Status = ModelCollisionRead;

struct Malformed {
    const char* what;
};

/// The v15/v16 layout over one chunk's bytes (offset 0 = the chunk's root). Packed,
/// with self-relative pointers of the file's width.
class Reader {
public:
    Reader(Bytes data, size_t pointer_size) : data_(data), ptr_(pointer_size), arr_(4 + pointer_size) {}

    void read(ModelCollision& out) {
        // boundsMin, boundsMax, flags, waterSurfaceZ, then eight arrays.
        const size_t arrays = 32;
        if (!data_.has(0, arrays + 8 * arr_)) throw Malformed{"The file ends inside its header."};
        for (size_t k = 0; k < 3; ++k) {
            out.bounds_min[k] = data_.f32(4 * k);
            out.bounds_max[k] = data_.f32(12 + 4 * k);
        }
        out.flags = data_.u32(24);
        out.water_surface_z = data_.f32(28);

        // PackMapCollideCollision: indices, vertices, surfaces, moppCodeData (one array).
        const auto [parts, part_count] = array(arrays, 4 * arr_, kMaxCollisionElements);
        out.parts.resize(part_count);
        for (size_t i = 0; i < part_count; ++i) {
            const size_t e = parts + i * 4 * arr_;
            CollisionPart& p = out.parts[i];
            const auto [ix, ix_count] = values(e, 2);
            const auto [vx, vx_count] = values(e + arr_, 12);
            const auto [sf, sf_count] = values(e + 2 * arr_, 2);
            p.mopp_bytes = array(e + 3 * arr_, 1, data_.size()).second;
            p.vertices.reserve(vx_count * 3);
            for (size_t k = 0; k < vx_count * 3; ++k) p.vertices.push_back(data_.f32(vx + 4 * k));
            p.indices.reserve(ix_count - ix_count % 3);
            for (size_t k = 0; k + 2 < ix_count; k += 3) {
                const uint16_t a = data_.u16(ix + 2 * k), b = data_.u16(ix + 2 * k + 2), c = data_.u16(ix + 2 * k + 4);
                if (a >= vx_count || b >= vx_count || c >= vx_count) {
                    ++p.dropped_triangles;
                    continue;
                }
                p.indices.insert(p.indices.end(), {a, b, c});
            }
            p.surfaces.reserve(sf_count);
            for (size_t k = 0; k < sf_count; ++k) p.surfaces.push_back(data_.u16(sf + 2 * k));
        }

        // PackMapCollideBlocker: vertices.
        const auto [blockers, blocker_count] = array(arrays + arr_, arr_, kMaxCollisionElements);
        out.blockers.resize(blocker_count);
        for (size_t i = 0; i < blocker_count; ++i) {
            const auto [vx, n] = values(blockers + i * arr_, 12);
            out.blockers[i].vertices.reserve(n * 3);
            for (size_t k = 0; k < n * 3; ++k) out.blockers[i].vertices.push_back(data_.f32(vx + 4 * k));
        }

        // PackMapCollideAnimation: sequence (qword), collisionIndices, blockerIndices.
        const auto [states, state_count] = array(arrays + 2 * arr_, 8 + 2 * arr_, kMaxCollisionElements);
        out.states.resize(state_count);
        for (size_t i = 0; i < state_count; ++i) {
            const size_t e = states + i * (8 + 2 * arr_);
            CollisionState& s = out.states[i];
            s.sequence = data_.u64(e);
            s.parts = dwords(e + 8);
            s.blockers = dwords(e + 8 + arr_);
            for (uint32_t v : s.parts) out.bad_references += v >= part_count;
            for (uint32_t v : s.blockers) out.bad_references += v >= blocker_count;
        }

        // PackMapCollideGeometry: quantizedExtents (byte), animations, navMeshIndex (word).
        const auto [geoms, geom_count] = array(arrays + 3 * arr_, 3 + arr_, kMaxCollisionElements);
        out.geometries.resize(geom_count);
        for (size_t i = 0; i < geom_count; ++i) {
            const size_t e = geoms + i * (3 + arr_);
            CollisionGeometry& g = out.geometries[i];
            g.quantized_extents = data_.u8(e);
            g.states = dwords(e + 1);
            g.nav_mesh_index = data_.u16(e + 1 + arr_);
        }

        // The placement arrays: counts only (a model's file has none).
        size_t* counts[] = {&out.obs_models, &out.prop_models, &out.zone_models, &out.water_volumes};
        for (size_t k = 0; k < 4; ++k) {
            const size_t field = arrays + (4 + k) * arr_;
            *counts[k] = data_.u32(field);
        }
    }

private:
    /// Where the pointer at @p field leads. Null is an error here: callers ask only
    /// for arrays with a count.
    size_t follow(size_t field) const {
        if (!data_.has(field, ptr_)) throw Malformed{"The file ends inside a pointer."};
        const int64_t delta = ptr_ == 8 ? data_.i64(field) : data_.i32(field);
        if (delta == 0) throw Malformed{"A list has a count but no data."};
        if (delta < -static_cast<int64_t>(field) || delta >= static_cast<int64_t>(data_.size() - field))
            throw Malformed{"A pointer leads outside the file."};
        return static_cast<size_t>(static_cast<int64_t>(field) + delta);
    }

    /// The array_ptr at @p field: (offset of element 0, count), every element inside the chunk.
    std::pair<size_t, size_t> array(size_t field, size_t stride, size_t max_count) const {
        if (!data_.has(field, arr_)) throw Malformed{"The file ends inside a list header."};
        const size_t count = data_.u32(field);
        if (count == 0) return {0, 0};
        if (count > max_count) throw Malformed{"A list is longer than any real file's."};
        const size_t base = follow(field + 4);
        if (count > (data_.size() - base) / stride) throw Malformed{"A list runs past the end of the file."};
        return {base, count};
    }

    /// An array of plain values, counted against the reader's total.
    std::pair<size_t, size_t> values(size_t field, size_t stride) {
        const auto r = array(field, stride, kMaxCollisionValues - values_);
        values_ += r.second;
        // Lists of a real file do not share bytes; ones that do would grow without end.
        bytes_ += r.second * stride;
        if (bytes_ > 2 * data_.size()) throw Malformed{"The lists use the same data over and over."};
        return r;
    }

    std::vector<uint32_t> dwords(size_t field) {
        const auto [base, n] = values(field, 4);
        std::vector<uint32_t> v;
        v.reserve(n);
        for (size_t k = 0; k < n; ++k) v.push_back(data_.u32(base + 4 * k));
        return v;
    }

    Bytes data_;
    size_t ptr_;
    size_t arr_;
    size_t values_ = 0;
    size_t bytes_ = 0;
};

Status fail(Status s, const char* text, ModelCollision& out, std::string* error) {
    out = {};
    if (error) *error = text;
    return s;
}

} // namespace

ModelCollisionRead read_model_collision(const std::vector<uint8_t>& bytes, ModelCollision& out, std::string* error) {
    out = {};
    if (error) error->clear();
    core::PackfileHeader header;
    if (!core::read_header(bytes, header)) return fail(Status::NotCollision, "This is not a collision file.", out, error);
    const Bytes file(bytes);
    constexpr size_t kMaxChunks = 64;
    const core::PackfileChunk* havk = nullptr;
    const auto chunks = core::chunks(bytes, kMaxChunks);
    for (const auto& chunk : chunks) {
        if (!file.match(chunk.offset, "havk", 4)) continue;
        havk = &chunk;
        break;
    }
    if (!havk) {
        // A collision file cut off before its first chunk header is still a collision file.
        if (core::is_packfile(bytes, "hvkC") && chunks.empty())
            return fail(Status::Malformed, "The collision file is cut off: its data ends early.", out, error);
        return fail(Status::NotCollision, "This file has no collision data (no havk chunk).", out, error);
    }
    if (havk->size < 8 || !file.has(havk->offset + 8, havk->size))
        return fail(Status::Malformed, "The collision file is cut off: its data ends early.", out, error);
    if (havk->version < kModelCollisionVersionMin || havk->version > kModelCollisionVersionMax) {
        out = {};
        if (error) *error = "Collision version " + std::to_string(havk->version) + " is not supported (15 and 16 are).";
        return Status::Unsupported;
    }
    const size_t header_size = file.u16(havk->offset + 10);
    const size_t chunk_size = 8ull + havk->size;
    if (header_size < 16 || header_size > chunk_size)
        return fail(Status::Malformed, "The collision file is damaged: bad chunk header.", out, error);
    const Bytes data(file.data() + havk->offset + header_size, chunk_size - header_size);
    try {
        out.version = havk->version;
        Reader(data, static_cast<size_t>(header.pointer_size)).read(out);
        return Status::Ok;
    } catch (const Malformed& m) {
        out = {};
        if (error) *error = std::string("The collision file is damaged. ") + m.what;
        return Status::Malformed;
    } catch (const std::bad_alloc&) {
        return fail(Status::Malformed, "The collision file is too large to read.", out, error);
    }
}

} // namespace castlemist::format
