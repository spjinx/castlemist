/// @file
/// @brief A hand-built model collision file (hvkC, havk v16) for the data-free tests:
///        the reader's (test_format_model_collision.cpp), the view's
///        (test_extract_collision_preview.cpp) and the session's
///        (test_ui_shell_model_collision.cpp).
#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace collision_fixture {

struct Part {
    std::vector<float> vertices;      // x, y, z
    std::vector<uint16_t> indices;
    std::vector<uint16_t> surfaces;
    size_t mopp = 0;                  // bytes of stand-in MOPP code
};
struct State {
    uint64_t sequence = 0;
    std::vector<uint32_t> parts, blockers;
};
struct Geometry {
    uint8_t extents = 0;
    std::vector<uint32_t> states;
    uint16_t nav = 0;
};
struct File {
    uint32_t flags = 0;
    uint16_t version = 16;
    std::vector<Part> parts;
    std::vector<std::vector<float>> blockers;
    std::vector<State> states;
    std::vector<Geometry> geometries;
};

/// Five-bit letters, as the game packs a sequence name: token("open") = 464399.
inline uint64_t token(const std::string& name) {
    uint64_t t = 0;
    for (size_t i = name.size(); i-- > 0;) t = (t << 5) | static_cast<uint64_t>(name[i] - 'a' + 1);
    return t;
}

/// Writes @p file as a packfile with pointers of @p ptr bytes (4 or 8).
class Writer {
public:
    explicit Writer(size_t ptr) : ptr_(ptr), arr_(4 + ptr) {}

    std::vector<uint8_t> write(const File& f, const char* container = "hvkC") {
        b_.assign(12 + 16, 0);
        std::memcpy(b_.data(), "PF", 2);
        put(2, ptr_ == 8 ? 5 : 1, 2);
        put(6, 12, 2);
        std::memcpy(b_.data() + 8, container, 4);
        std::memcpy(b_.data() + 12, "havk", 4);
        put(20, f.version, 2);
        put(22, 16, 2);
        root_ = b_.size();
        b_.resize(root_ + 32 + 8 * arr_, 0);
        put(root_ + 24, f.flags, 4);

        // collisions
        size_t at = begin_array(root_ + 32, f.parts.size(), 4 * arr_);
        for (size_t i = 0; i < f.parts.size(); ++i) {
            const Part& p = f.parts[i];
            const size_t e = at + i * 4 * arr_;
            words(e, p.indices);
            floats(e + arr_, p.vertices, 3);
            words(e + 2 * arr_, p.surfaces);
            const size_t m = begin_array(e + 3 * arr_, p.mopp, 1);
            for (size_t k = 0; k < p.mopp; ++k) b_[m + k] = 0xAB;
        }
        // blockers
        at = begin_array(root_ + 32 + arr_, f.blockers.size(), arr_);
        for (size_t i = 0; i < f.blockers.size(); ++i) floats(at + i * arr_, f.blockers[i], 3);
        // animations
        at = begin_array(root_ + 32 + 2 * arr_, f.states.size(), 8 + 2 * arr_);
        for (size_t i = 0; i < f.states.size(); ++i) {
            const size_t e = at + i * (8 + 2 * arr_);
            put(e, f.states[i].sequence, 8);
            dwords(e + 8, f.states[i].parts);
            dwords(e + 8 + arr_, f.states[i].blockers);
        }
        // geometries
        at = begin_array(root_ + 32 + 3 * arr_, f.geometries.size(), 3 + arr_);
        for (size_t i = 0; i < f.geometries.size(); ++i) {
            const size_t e = at + i * (3 + arr_);
            b_[e] = f.geometries[i].extents;
            dwords(e + 1, f.geometries[i].states);
            put(e + 1 + arr_, f.geometries[i].nav, 2);
        }
        put(16, b_.size() - 20, 4);   // the chunk's size: the bytes after (name, size)
        return b_;
    }

    /// Offset of the root struct in the file written last (its arrays start at +32).
    size_t root() const { return root_; }
    size_t array_size() const { return arr_; }

    void put(size_t at, uint64_t value, size_t size) {
        for (size_t i = 0; i < size; ++i) b_.at(at + i) = static_cast<uint8_t>(value >> (i * 8));
    }
    std::vector<uint8_t>& bytes() { return b_; }

private:
    /// Writes the array_ptr at @p field for @p count elements of @p stride appended at the
    /// end; returns where element 0 is (0 for an empty array, written as count 0, null).
    size_t begin_array(size_t field, size_t count, size_t stride) {
        if (!count) return 0;
        const size_t base = b_.size();
        b_.resize(base + count * stride, 0);
        put(field, count, 4);
        put(field + 4, static_cast<uint64_t>(static_cast<int64_t>(base) - static_cast<int64_t>(field + 4)), ptr_);
        return base;
    }
    void words(size_t field, const std::vector<uint16_t>& v) {
        const size_t at = begin_array(field, v.size(), 2);
        for (size_t k = 0; k < v.size(); ++k) put(at + 2 * k, v[k], 2);
    }
    void dwords(size_t field, const std::vector<uint32_t>& v) {
        const size_t at = begin_array(field, v.size(), 4);
        for (size_t k = 0; k < v.size(); ++k) put(at + 4 * k, v[k], 4);
    }
    void floats(size_t field, const std::vector<float>& v, size_t per) {
        const size_t at = begin_array(field, v.size() / per, 4 * per);
        for (size_t k = 0; k < v.size() / per * per; ++k) put(at + 4 * k, std::bit_cast<uint32_t>(v[k]), 4);
    }

    size_t ptr_, arr_;
    size_t root_ = 0;
    std::vector<uint8_t> b_;
};

/// A box from (x0, y0, z0) to (x1, y1, z1): 8 corners, 12 triangles.
inline Part box(float x0, float y0, float z0, float x1, float y1, float z1) {
    Part p;
    for (int i = 0; i < 8; ++i) {
        p.vertices.push_back(i & 1 ? x1 : x0);
        p.vertices.push_back(i & 2 ? y1 : y0);
        p.vertices.push_back(i & 4 ? z1 : z0);
    }
    p.indices = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
    p.surfaces = {65535};
    p.mopp = 5;
    return p;
}

/// A gate: a frame that is always there, a door that only "close" uses, and a blocker
/// (the corners of a box, in no order) that goes with the door. Three states.
inline File gate() {
    File f;
    f.parts.push_back(box(-4, -1, 0, 4, 1, 6));      // 0 the frame
    f.parts.push_back(box(-2, -0.5f, 0, 2, 0.5f, 4)); // 1 the door
    f.blockers.push_back({2, 1, 4,  -2, -1, 0,  2, -1, 0,  -2, 1, 4,  2, 1, 0,  -2, -1, 4,  -2, 1, 0,  2, -1, 4});
    f.states.push_back({token("open"), {0}, {}});
    f.states.push_back({token("close"), {1, 0}, {0}});
    f.states.push_back({0x1F, {0}, {}});   // 31 is no letter: a state without a name
    f.geometries.push_back({2, {0, 1, 2}, 0});
    return f;
}

inline std::vector<uint8_t> gate_bytes(size_t ptr = 8) { return Writer(ptr).write(gate()); }

} // namespace collision_fixture
