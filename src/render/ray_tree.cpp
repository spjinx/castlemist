/// @file
/// @brief Building the tree of boxes over a model's triangles (detail/ray_tree.h).

#include "detail/ray_tree.h"

namespace castlemist::render::soft {
namespace {

struct Box {
    float lo[3] = {kFar, kFar, kFar}, hi[3] = {-kFar, -kFar, -kFar};
    void take(const float* l, const float* h) {
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], l[i]);
            hi[i] = std::max(hi[i], h[i]);
        }
    }
    float area() const {
        const float x = hi[0] - lo[0], y = hi[1] - lo[1], z = hi[2] - lo[2];
        return x < 0 ? 0.0f : x * y + y * z + z * x;
    }
};

struct Part {
    Box box;
    float middle[3];
    uint32_t index;
};

constexpr int kBins = 16;
constexpr int kDeep = 36;   // from here on it halves: 36 + log2(2^32) is less than the walk's list holds

/// Which of the bins along an axis a triangle's middle is in.
struct Binning {
    int axis = -1, last = 0;   ///< the last bin of the first half
    float from = 0, to_bin = 0;
    int bin(const Part& p) const { return std::min(kBins - 1, static_cast<int>((p.middle[axis] - from) * to_bin)); }
};

/// The best place to split parts [begin, end); axis -1: better kept together.
Binning best_split(const std::vector<Part>& parts, uint32_t begin, uint32_t end, const Box& box, const Box& middles) {
    const uint32_t count = end - begin;
    Binning best;
    float least = static_cast<float>(count) * box.area();   // as one leaf
    for (int k = 0; k < 3; ++k) {
        const float wide = middles.hi[k] - middles.lo[k];
        if (!(wide > 0)) continue;
        const Binning way{k, 0, middles.lo[k], kBins * 0.9999f / wide};
        if (!std::isfinite(way.to_bin)) continue;
        struct Bin {
            Box box;
            uint32_t count = 0;
        } bins[kBins];
        for (uint32_t i = begin; i < end; ++i) {
            Bin& b = bins[way.bin(parts[i])];
            b.box.take(parts[i].box.lo, parts[i].box.hi);
            ++b.count;
        }
        float right[kBins] = {};
        Box r;
        uint32_t in_right = 0;
        for (int b = kBins - 1; b > 0; --b) {
            r.take(bins[b].box.lo, bins[b].box.hi);
            in_right += bins[b].count;
            right[b] = r.area() * static_cast<float>(in_right);
        }
        Box l;
        uint32_t in_left = 0;
        for (int b = 0; b + 1 < kBins; ++b) {
            l.take(bins[b].box.lo, bins[b].box.hi);
            in_left += bins[b].count;
            if (in_left == 0 || in_left == count) continue;
            const float cost = 1.2f * box.area() + l.area() * static_cast<float>(in_left) + right[b + 1];
            if (cost < least) {
                least = cost;
                best = way;
                best.last = b;
            }
        }
    }
    return best;
}

} // namespace

bool RayTree::build(const std::stop_token& stop) {
    const uint32_t n = static_cast<uint32_t>(triangles.size());
    nodes.clear();
    if (n == 0) return true;
    std::vector<Part> parts(n);
    for (uint32_t i = 0; i < n; ++i) {
        const Triangle& t = triangles[i];
        for (const V3 p : {t.a, t.a + t.ab, t.a + t.ac}) {
            const float f[3] = {p.x, p.y, p.z};
            parts[i].box.take(f, f);
        }
        for (int k = 0; k < 3; ++k) parts[i].middle[k] = 0.5f * (parts[i].box.lo[k] + parts[i].box.hi[k]);
        parts[i].index = i;
    }

    struct Todo {
        uint32_t node, begin, end;
        int depth;
    };
    std::vector<Todo> todo = {{0, 0, n, 0}};
    nodes.reserve(n / 2 + 2);
    nodes.push_back({});
    while (!todo.empty()) {
        if (stop.stop_requested()) return false;
        const Todo t = todo.back();
        todo.pop_back();
        Box box, middles;
        for (uint32_t i = t.begin; i < t.end; ++i) {
            box.take(parts[i].box.lo, parts[i].box.hi);
            middles.take(parts[i].middle, parts[i].middle);
        }
        const uint32_t count = t.end - t.begin;
        Node node{};
        std::copy_n(box.lo, 3, node.lo);
        std::copy_n(box.hi, 3, node.hi);
        uint32_t split = t.begin;
        if (count > 2) {
            const Binning way = t.depth < kDeep ? best_split(parts, t.begin, t.end, box, middles) : Binning{};
            const auto first = parts.begin();
            if (way.axis >= 0) {
                split = static_cast<uint32_t>(std::partition(first + t.begin, first + t.end,
                                                             [&](const Part& p) { return way.bin(p) <= way.last; }) - first);
            } else if (count > 8) {
                int k = 0;
                for (int i = 1; i < 3; ++i)
                    if (middles.hi[i] - middles.lo[i] > middles.hi[k] - middles.lo[k]) k = i;
                split = t.begin + count / 2;
                std::nth_element(first + t.begin, first + split, first + t.end,
                                 [k](const Part& a, const Part& b) { return a.middle[k] < b.middle[k]; });
            }
        }
        if (split <= t.begin || split >= t.end) {
            node.first = t.begin;
            node.count = count;
        } else {
            node.first = static_cast<uint32_t>(nodes.size());
            nodes.push_back({});
            nodes.push_back({});
            todo.push_back({node.first, t.begin, split, t.depth + 1});
            todo.push_back({node.first + 1, split, t.end, t.depth + 1});
        }
        nodes[t.node] = node;
    }

    std::vector<Triangle> sorted(n);
    std::vector<Corners> info(n);
    for (uint32_t i = 0; i < n; ++i) {
        sorted[i] = triangles[parts[i].index];
        info[i] = corners[parts[i].index];
    }
    triangles = std::move(sorted);
    corners = std::move(info);
    nodes.shrink_to_fit();
    return true;
}

} // namespace castlemist::render::soft
