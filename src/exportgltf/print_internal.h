/// @file
/// @brief What the parts of the 3D print export share: small vectors, a parallel loop, and the
///        sparse grid of distances the body is built in.
///
/// @warning Not a public header: castlemist/exportgltf/print_export.h is.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

#include "castlemist/exportgltf/print_export.h"

namespace castlemist::exportgltf::print {

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float s) const { return {x * s, y * s, z * s}; }
    float operator[](int k) const { return k == 0 ? x : k == 1 ? y : z; }
};
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }

/// Thrown inside make_print() when the user cancels.
struct Stopped {};

/// How the work is shared out, and who may stop it.
struct Crew {
    int threads = 1;
    const std::atomic<bool>* stop = nullptr;
    void check() const {
        if (stop && stop->load(std::memory_order_relaxed)) throw Stopped{};
    }
    /// f(first, last) over 0..n in pieces of @p grain. What a piece throws is thrown here.
    template <class F>
    void run(size_t n, size_t grain, F&& f) const {
        check();
        if (!n) return;
        grain = std::max<size_t>(grain, 1);
        std::atomic<size_t> next{0};
        std::exception_ptr failed;
        std::mutex m;
        const auto work = [&] {
            try {
                for (;;) {
                    if (stop && stop->load(std::memory_order_relaxed)) return;
                    const size_t at = next.fetch_add(grain);
                    if (at >= n) return;
                    f(at, std::min(n, at + grain));
                }
            } catch (...) {
                const std::lock_guard<std::mutex> lock(m);
                if (!failed) failed = std::current_exception();
                next = n;
            }
        };
        const size_t helpers = std::min<size_t>(static_cast<size_t>(std::max(threads, 1)), (n + grain - 1) / grain);
        std::vector<std::thread> pool;
        try {
            for (size_t i = 1; i < helpers; ++i) pool.emplace_back(work);
        } catch (const std::system_error&) {   // no more threads: the ones there are do it
        }
        work();
        for (std::thread& t : pool) t.join();
        if (failed) std::rethrow_exception(failed);
        check();
    }
};

inline constexpr int kB = 8;                    ///< a block's side, in voxels
inline constexpr int kBlock = kB * kB * kB;

/// Blocks of 8 x 8 x 8 voxels where something is, over a box of blocks. A voxel's value sits at
/// its whole-number coordinates; the unit of length is the voxel.
struct Grid {
    std::array<int, 3> blocks{};                ///< the box
    std::vector<int32_t> index;                 ///< per block of the box: its number, or -1
    std::vector<int8_t> far;                    ///< per block of the box: +1 outside, -1 inside; for blocks without voxels
    std::vector<std::array<int, 3>> at;         ///< per numbered block: where

    void reset(const std::array<int, 3>& size) {
        blocks = size;
        const size_t n = static_cast<size_t>(size[0]) * static_cast<size_t>(size[1]) * static_cast<size_t>(size[2]);
        index.assign(n, -1);
        far.assign(n, 1);
        at.clear();
    }
    bool holds(int bx, int by, int bz) const {
        return bx >= 0 && by >= 0 && bz >= 0 && bx < blocks[0] && by < blocks[1] && bz < blocks[2];
    }
    size_t cell(int bx, int by, int bz) const {
        return static_cast<size_t>(bx) +
               static_cast<size_t>(blocks[0]) * (static_cast<size_t>(by) + static_cast<size_t>(blocks[1]) * static_cast<size_t>(bz));
    }
    std::array<int, 3> where(size_t c) const {
        const size_t w = static_cast<size_t>(blocks[0]), h = static_cast<size_t>(blocks[1]);
        return {static_cast<int>(c % w), static_cast<int>(c / w % h), static_cast<int>(c / w / h)};
    }
    int add(int bx, int by, int bz) {
        int32_t& i = index[cell(bx, by, bz)];
        if (i < 0) {
            i = static_cast<int32_t>(at.size());
            at.push_back({bx, by, bz});
        }
        return i;
    }
    static int in_block(int x, int y, int z) { return (x & 7) + kB * ((y & 7) + kB * (z & 7)); }
};

struct Bounds {
    double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
    double rough = 0;   ///< something may lie this far outside
    std::array<double, 3> size() const {
        if (lo[0] > hi[0]) return {0, 0, 0};
        return {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
    }
};
/// Round what the pictures leave of the triangles. @p cut_at: from which level up there is something of a
/// triangle; 0 = all of it, -1 = nothing.
Bounds box_of(const PrintSoup& soup, const std::function<int(const PrintSoup::Triangle&)>& cut_at);
/// That level, as @p options print the triangle.
int print_cut(const PrintSoup& soup, const PrintSoup::Triangle& t, const PrintOptions& options);

/// Which copy of a repeating picture a triangle lies in. One that stays inside a copy does not see what is
/// past its edges: the foot of a flame would come back as a line above its tip.
struct Tile {
    bool repeats[2] = {true, true};
    float first[2] = {0, 0};
};
Tile tile_of(const std::array<std::array<float, 2>, 3>& uv);

/// 0..255 at a point of the picture, by a cubic B-spline: an outline runs smoothly across the texels,
/// without steps.
float picture_at(const PrintSoup::Mask& m, float u, float v, const Tile& tile);

/// How much of a part (of its area) shows each level of its picture.
using Levels = std::array<double, 256>;
/// The outline a picture has at one level, in texels.
struct Outline {
    double all = 0;        ///< area of the part
    double inside = 0;     ///< of it, at that level or above
    double length = 0;
    double steepness = 0;  ///< mean change of level a texel, along the outline
};
/// True when the level falls off so slowly over the outline that there is no edge to see there: a soft shine.
bool soft_shine(const Outline& o, int level);

/// What the picture of a see-through or glowing part shows.
struct PictureShape {
    enum Kind {
        Nothing,   ///< invisible at this moment
        Whole,     ///< something everywhere
        Shape,     ///< something from level `cut` up
    } kind = Nothing;
    uint8_t cut = 0, low = 0, full = 0;   ///< as PrintSoup::Mask has them
    double solid = 0;                     ///< of what is there, the share that hides more than it shows
    double wall = 0;                      ///< of what is there, the share that hides nearly all
};
PictureShape shape_of(const Levels& area, bool glow);

/// The triangles one mesh of the model gave to a soup.
struct PartRange {
    size_t first = 0, last = 0;
    bool eyes = false;   ///< it is the model's eyes
};
/// Gives the see-through triangles of @p soup their PrintHint. @p rest: its points in the pose the model is made in.
void judge_parts(PrintSoup& soup, const std::vector<std::array<float, 3>>& rest, const std::vector<PartRange>& parts);

/// A triangle mesh in voxels, before it becomes millimetres.
struct Mesh {
    std::vector<V3> points;
    std::vector<std::array<uint32_t, 3>> triangles;
};

/// The surface between the voxels of @p value below zero and the others: closed, every edge
/// with two triangles, for any values at all. @p far_value: a voxel of a block without voxels.
/// Blocks without voxels must not touch ones of the other side.
Mesh surface_of(const Grid& grid, const std::vector<float>& value, float far_value, const Crew& crew);

/// Fewer triangles for the same shape: no point of the surface moves more than about
/// @p tolerance voxels. The mesh stays closed.
void simplify(Mesh& mesh, float tolerance, const Crew& crew, const std::function<void(double)>& progress = {});

} // namespace castlemist::exportgltf::print
