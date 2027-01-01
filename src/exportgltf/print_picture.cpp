/// @file
/// @brief What shape the picture of a see-through or glowing part shows (print_internal.h): where
///        there is something, and whether that is a shape at all or only a soft shine.

#include "print_internal.h"

namespace castlemist::exportgltf::print {
namespace {

/// The level that @p share of @p area lies below.
int level_at(const Levels& area, double share) {
    double all = 0, sum = 0;
    for (const double a : area) all += a;
    for (int v = 0; v < 256; ++v)
        if ((sum += area[static_cast<size_t>(v)]) >= share * all) return v;
    return 255;
}

double above(const Levels& area, double level) {
    double sum = 0;
    for (int v = 255; v >= 0 && v >= level; --v) sum += area[static_cast<size_t>(v)];
    return sum;
}

}  // namespace

Tile tile_of(const std::array<std::array<float, 2>, 3>& uv) {
    Tile t;
    for (size_t k = 0; k < 2; ++k) {
        const float lo = std::min({uv[0][k], uv[1][k], uv[2][k]}), hi = std::max({uv[0][k], uv[1][k], uv[2][k]}), first = std::floor(lo + 1e-3f);
        if (hi <= first + 1 + 1e-3f) t.repeats[k] = false, t.first[k] = first;
    }
    return t;
}

float picture_at(const PrintSoup::Mask& m, float u, float v, const Tile& tile) {
    u = tile.repeats[0] ? u - std::floor(u) : std::clamp(u - tile.first[0], 0.0f, 1.0f);
    v = tile.repeats[1] ? v - std::floor(v) : std::clamp(v - tile.first[1], 0.0f, 1.0f);
    u = u * static_cast<float>(m.width) - 0.5f;
    v = v * static_cast<float>(m.height) - 0.5f;
    const float x = std::floor(u), y = std::floor(v);
    const auto weights = [](float t) {
        const float s = 1 - t;
        return std::array<float, 4>{s * s * s / 6, (3 * t * t * t - 6 * t * t + 4) / 6, (3 * s * s * s - 6 * s * s + 4) / 6, t * t * t / 6};
    };
    const auto wx = weights(u - x), wy = weights(v - y);
    const auto texel = [&](int i, int n, size_t axis) { return tile.repeats[axis] ? ((i % n) + n) % n : std::clamp(i, 0, n - 1); };
    float sum = 0;
    for (int j = 0; j < 4; ++j) {
        const uint8_t* line = &m.cover[static_cast<size_t>(texel(static_cast<int>(y) + j - 1, m.height, 1)) * static_cast<size_t>(m.width)];
        float in_line = 0;
        for (int i = 0; i < 4; ++i) in_line += wx[static_cast<size_t>(i)] * static_cast<float>(line[texel(static_cast<int>(x) + i - 1, m.width, 0)]);
        sum += wy[static_cast<size_t>(j)] * in_line;
    }
    return sum;
}

PictureShape shape_of(const Levels& area, bool glow) {
    PictureShape out;
    const double all = above(area, 0);
    const int full = level_at(area, 0.995);   // a small bright shape in a large empty card counts
    if (!(all > 0) || full < 10) return out;  // as good as invisible
    // Where it gets clear: the emptiest level between "nothing" and "all of it". A shape with an edge has
    // few points there; of a soft one it takes the brighter part.
    const auto density = [&](double middle) {
        double sum = 0;
        for (int v = 0; v < 256; ++v) sum += area[static_cast<size_t>(v)] * std::exp(-0.5 * std::pow((v - middle) / (0.05 * full), 2));
        return sum;
    };
    const double from = 0.1 * full, to = (glow ? 0.4 : 0.35) * full;
    double cut = to, least = 1e300;
    for (int i = 0; i <= 30; ++i) {
        const double t = from + (to - from) * i / 30, d = density(t) * (1 + 1.5 * std::abs(t / full - 0.22));
        if (d < least) least = d, cut = t;
    }
    const double there = above(area, cut);
    out.solid = there > 0 ? above(area, 128) / there : 0;
    out.wall = there > 0 ? above(area, 200) / there : 0;
    out.cut = static_cast<uint8_t>(std::clamp(std::lround(cut), 1L, 255L));
    out.low = out.cut;
    out.full = static_cast<uint8_t>(full);
    // All of it there: no outline, only what the picture draws on it.
    if (level_at(area, 0.02) >= cut) {
        out.kind = PictureShape::Whole;
        out.cut = 0;
        out.low = static_cast<uint8_t>(level_at(area, 0.03));
        out.full = static_cast<uint8_t>(level_at(area, 0.97));
        if (out.full - out.low < 0.15 * full) out.low = out.full;
        return out;
    }
    out.kind = PictureShape::Shape;
    return out;
}

bool soft_shine(const Outline& o, int level) {
    if (!(o.length > 0) || !(o.steepness > 0)) return false;
    const double fades_over = level / o.steepness;   // from the outline out to nothing
    const double half_width = 2 * o.inside / o.length;
    return fades_over > 0.2 * half_width && fades_over > 0.04 * std::sqrt(o.all);
}

}  // namespace castlemist::exportgltf::print
