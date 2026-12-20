/// @file
/// @brief Hand-made Game Content Portal files (prlt / mfst) for the tests: the
///        template's layout, packed, with self-relative pointers.
#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <vector>

namespace cm_test_portal {

struct Model {
    uint32_t file_id = 0;   ///< 0 writes a null filename
    uint32_t flags = 0, type = 0;
    uint64_t permutation = 0;
};
struct Start {
    uint32_t token = 0;
    float pos[3] = {0, 0, 0};
    float radius = 0;
    std::vector<Model> models;
};
struct Redirector {
    uint8_t guid[16] = {};
    uint32_t map_id = 0;
    uint32_t token = 0;
    float pos[3] = {0, 0, 0};
    float radius = 0;
};
struct Map {
    uint8_t guid[16] = {};
    uint32_t map_id = 0;
    std::vector<Redirector> redirectors;
    std::vector<Start> starts;
};

/// Builds the mfst payload: root, then the arrays after it, each written where
/// alloc() puts it.
class Builder {
public:
    Builder(int pointer_size, uint16_t version) : p_(static_cast<size_t>(pointer_size)), v_(version) {}

    std::vector<uint8_t> build(const std::vector<Map>& maps) {
        d_.clear();
        const size_t root = alloc(4 + p_);
        const size_t map_stride = (v_ >= 2 ? 16 : 4) + 2 * (4 + p_);
        const size_t first = maps.empty() ? 0 : alloc(map_stride * maps.size());
        array(root, maps.size(), first);
        for (size_t i = 0; i < maps.size(); ++i) {
            const Map& m = maps[i];
            size_t at = first + i * map_stride;
            if (v_ >= 2) {
                std::memcpy(d_.data() + at, m.guid, 16);
                at += 16;
            } else {
                put(at, m.map_id, 4);
                at += 4;
            }
            write_redirectors(at, m.redirectors);
            write_starts(at + 4 + p_, m.starts);
        }
        return wrap();
    }

    /// The file around a payload: PF header, one mfst chunk.
    std::vector<uint8_t> wrap() const {
        std::vector<uint8_t> f(12 + 16, 0);
        std::memcpy(f.data(), "PF", 2);
        f[2] = p_ == 8 ? 5 : 1;
        f[6] = 12;
        std::memcpy(f.data() + 8, "prlt", 4);
        std::memcpy(f.data() + 12, "mfst", 4);
        const uint32_t len = static_cast<uint32_t>(8 + d_.size());
        std::memcpy(f.data() + 16, &len, 4);
        f[20] = static_cast<uint8_t>(v_);
        f[22] = 16;
        f.insert(f.end(), d_.begin(), d_.end());
        return f;
    }

    std::vector<uint8_t>& payload() { return d_; }

private:
    size_t alloc(size_t n) {
        const size_t at = d_.size();
        d_.resize(at + n, 0);
        return at;
    }
    void put(size_t at, uint64_t value, size_t size) {
        for (size_t i = 0; i < size; ++i) d_.at(at + i) = static_cast<uint8_t>(value >> (i * 8));
    }
    void putf(size_t at, float f) { put(at, std::bit_cast<uint32_t>(f), 4); }
    void pointer(size_t field, size_t target) { put(field, static_cast<uint64_t>(static_cast<int64_t>(target) - static_cast<int64_t>(field)), p_); }
    void array(size_t field, size_t count, size_t first) {
        put(field, count, 4);
        if (count) pointer(field + 4, first);
    }

    void write_redirectors(size_t field, const std::vector<Redirector>& rs) {
        const size_t stride = (v_ >= 2 ? 16 : 4) + 20;
        const size_t first = rs.empty() ? 0 : alloc(stride * rs.size());
        array(field, rs.size(), first);
        for (size_t i = 0; i < rs.size(); ++i) {
            size_t at = first + i * stride;
            if (v_ >= 2) {
                std::memcpy(d_.data() + at, rs[i].guid, 16);
                at += 16;
            } else {
                put(at, rs[i].map_id, 4);
                at += 4;
            }
            put(at, rs[i].token, 4);
            for (int k = 0; k < 3; ++k) putf(at + 4 + 4 * k, rs[i].pos[k]);
            putf(at + 16, rs[i].radius);
        }
    }

    void write_starts(size_t field, const std::vector<Start>& ss) {
        const size_t stride = 4 + (4 + p_) + 16;
        const size_t first = ss.empty() ? 0 : alloc(stride * ss.size());
        array(field, ss.size(), first);
        const size_t model_stride = p_ + 8 + (v_ >= 1 ? 8 : 0);
        for (size_t i = 0; i < ss.size(); ++i) {
            const size_t at = first + i * stride;
            put(at, ss[i].token, 4);
            const size_t after = at + 8 + p_;
            for (int k = 0; k < 3; ++k) putf(after + 4 * k, ss[i].pos[k]);
            putf(after + 12, ss[i].radius);
            const auto& ms = ss[i].models;
            const size_t mfirst = ms.empty() ? 0 : alloc(model_stride * ms.size());
            array(at + 4, ms.size(), mfirst);
            for (size_t j = 0; j < ms.size(); ++j) {
                const size_t m = mfirst + j * model_stride;
                if (ms[j].file_id) {
                    // The filename record: two biased halves, as the engine folds them.
                    const size_t rec = alloc(6);
                    const uint32_t id = ms[j].file_id + 0xFF00FF;
                    uint32_t lo = id % 0xFF00, hi = id / 0xFF00;
                    if (lo < 0x100) lo += 0xFF00, hi -= 1;
                    put(rec, lo, 2);
                    put(rec + 2, hi, 2);
                    pointer(m, rec);
                }
                put(m + p_, ms[j].flags, 4);
                put(m + p_ + 4, ms[j].type, 4);
                if (v_ >= 1) put(m + p_ + 8, ms[j].permutation, 8);
            }
        }
    }

    size_t p_;
    uint16_t v_;
    std::vector<uint8_t> d_;
};

} // namespace cm_test_portal
