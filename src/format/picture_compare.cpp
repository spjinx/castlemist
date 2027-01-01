/// @file
/// @brief Two pictures against each other (castlemist/format/picture_compare.h).

#include "castlemist/format/picture_compare.h"

#include "castlemist/format/sdk_image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace castlemist::img {
namespace {

uint32_t le32(std::span<const uint8_t> d, size_t at) {
    return static_cast<uint32_t>(d[at]) | static_cast<uint32_t>(d[at + 1]) << 8 | static_cast<uint32_t>(d[at + 2]) << 16 |
           static_cast<uint32_t>(d[at + 3]) << 24;
}

const std::array<double, 256>& linear_table() {
    static const std::array<double, 256> t = [] {
        std::array<double, 256> v{};
        for (size_t i = 0; i < 256; ++i) {
            const double c = static_cast<double>(i) / 255;
            v[i] = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        }
        return v;
    }();
    return t;
}

// ---------------------------------------------------------------- line up --

/// The steps of brightness from pixel to pixel: x and y.
struct Edges {
    int w = 0, h = 0;
    std::vector<float> x, y;
};

struct Grey {
    int w = 0, h = 0;
    std::vector<float> v;
};

Grey grey_of(const PictureView& p) {
    Grey g{p.width, p.height, {}};
    g.v.resize(static_cast<size_t>(p.width) * static_cast<size_t>(p.height));
    for (size_t i = 0; i < g.v.size(); ++i) {
        const uint8_t* c = p.rgba + i * 4;
        g.v[i] = 0.299f * static_cast<float>(c[0]) + 0.587f * static_cast<float>(c[1]) + 0.114f * static_cast<float>(c[2]);
    }
    return g;
}

/// Averages of 2 x 2.
Grey half(const Grey& g) {
    Grey o{g.w / 2, g.h / 2, {}};
    o.v.resize(static_cast<size_t>(o.w) * static_cast<size_t>(o.h));
    for (int y = 0; y < o.h; ++y)
        for (int x = 0; x < o.w; ++x) {
            const float* r = g.v.data() + static_cast<size_t>(2 * y) * static_cast<size_t>(g.w) + 2 * x;
            o.v[static_cast<size_t>(y) * static_cast<size_t>(o.w) + static_cast<size_t>(x)] = (r[0] + r[1] + r[g.w] + r[g.w + 1]) / 4;
        }
    return o;
}

Edges edges_of(const Grey& g) {
    Edges e{g.w, g.h, std::vector<float>(g.v.size()), std::vector<float>(g.v.size())};
    // Strong edges count little more than weak ones: signs and other things only one picture has are strong.
    const auto soft = [](float d) { return d / (1 + std::fabs(d) / 16); };
    for (int y = 1; y + 1 < g.h; ++y)
        for (int x = 1; x + 1 < g.w; ++x) {
            const size_t i = static_cast<size_t>(y) * static_cast<size_t>(g.w) + static_cast<size_t>(x);
            e.x[i] = soft(g.v[i + 1] - g.v[i - 1]);
            e.y[i] = soft(g.v[i + static_cast<size_t>(g.w)] - g.v[i - static_cast<size_t>(g.w)]);
        }
    return e;
}

struct Box {
    int x, y, w, h;
};

/// How well the box of @p a fits @p b moved by (@p dx, @p dy): 1 the same edges, 0 nothing in common.
/// Below -1 when it leaves the picture.
float fit(const Edges& a, const Edges& b, const Box& k, int dx, int dy) {
    if (k.x + dx < 1 || k.y + dy < 1 || k.x + k.w + dx >= b.w || k.y + k.h + dy >= b.h) return -2;
    float ab = 0, aa = 0, bb = 0;
    const int step = k.w * k.h > 40000 ? 2 : 1;
    for (int y = 0; y < k.h; y += step) {
        const size_t ia = static_cast<size_t>(k.y + y) * static_cast<size_t>(a.w) + static_cast<size_t>(k.x);
        const size_t ib = static_cast<size_t>(k.y + y + dy) * static_cast<size_t>(b.w) + static_cast<size_t>(k.x + dx);
        const float *ax = a.x.data() + ia, *ay = a.y.data() + ia, *bx = b.x.data() + ib, *by = b.y.data() + ib;
        for (int x = 0; x < k.w; ++x) {
            ab += ax[x] * bx[x] + ay[x] * by[x];
            aa += ax[x] * ax[x] + ay[x] * ay[x];
            bb += bx[x] * bx[x] + by[x] * by[x];
        }
    }
    const float n = static_cast<float>(k.w) * static_cast<float>(k.h) / static_cast<float>(step);
    if (aa < n * 0.5f || bb < n * 0.05f) return -1;   // plain sky: nothing to hold on to
    return ab / std::sqrt(aa * bb);
}

/// Between the best whole pixel and its neighbours.
double between(float left, float mid, float right) {
    const double d = static_cast<double>(left) - 2 * static_cast<double>(mid) + static_cast<double>(right);
    if (left < -1 || right < -1 || d > -1e-9) return 0;
    return std::clamp(0.5 * (static_cast<double>(left) - static_cast<double>(right)) / d, -0.5, 0.5);
}

struct Found {
    double x, y;      ///< the box's middle, from the picture's
    double dx, dy;
    bool good;
};

/// Least squares over the good ones: shift, size and turn. False when they cannot tell.
bool solve(const std::vector<Found>& all, double out[4]) {
    double n = 0, sx = 0, sy = 0, su = 0, sv = 0;
    for (const Found& f : all)
        if (f.good) ++n, sx += f.x, sy += f.y, su += f.dx, sv += f.dy;
    if (n < 4) return false;
    sx /= n, sy /= n, su /= n, sv /= n;
    double rr = 0, a = 0, b = 0;
    for (const Found& f : all) {
        if (!f.good) continue;
        const double x = f.x - sx, y = f.y - sy, u = f.dx - su, v = f.dy - sv;
        rr += x * x + y * y;
        a += x * u + y * v;
        b += x * v - y * u;
    }
    if (rr < 1) return false;
    a /= rr, b /= rr;
    out[0] = su - (a * sx - b * sy);
    out[1] = sv - (a * sy + b * sx);
    out[2] = a;
    out[3] = b;
    return true;
}

double off(const Found& f, const double s[4]) { return std::hypot(f.dx - (s[0] + s[2] * f.x - s[3] * f.y), f.dy - (s[1] + s[2] * f.y + s[3] * f.x)); }

} // namespace

bool picture_finished(std::span<const uint8_t> f) {
    const size_t n = f.size();
    if (is_jpeg(f.data(), n)) {
        // The end mark, with at most some padding behind it.
        for (size_t i = n; i >= 2 && n - i < 64; --i)
            if (f[i - 2] == 0xff && f[i - 1] == 0xd9) return true;
        return false;
    }
    if (is_png(f.data(), n)) return n >= 20 && std::memcmp(f.data() + n - 8, "IEND", 4) == 0;
    if (is_bmp(f.data(), n)) {
        if (n < 54) return false;
        const int64_t w = static_cast<int32_t>(le32(f, 18)), h = std::llabs(static_cast<int64_t>(static_cast<int32_t>(le32(f, 22))));
        const int64_t bits = f[28] | f[29] << 8;
        if (w <= 0 || h <= 0 || bits <= 0) return false;
        const int64_t need = static_cast<int64_t>(le32(f, 10)) + (w * bits + 31) / 32 * 4 * h;
        return le32(f, 30) == 0 || le32(f, 30) == 3 ? static_cast<int64_t>(n) >= need : n >= le32(f, 2);
    }
    return false;
}

std::vector<uint8_t> difference_picture(const PictureView& a, const PictureView& b, int boost) {
    if (!a.rgba || !b.rgba || a.width != b.width || a.height != b.height || a.width <= 0 || a.height <= 0) return {};
    std::vector<uint8_t> out(static_cast<size_t>(a.width) * static_cast<size_t>(a.height) * 4);
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = i % 4 == 3 ? uint8_t{255} : static_cast<uint8_t>(std::min(std::abs(int{a.rgba[i]} - int{b.rgba[i]}) * boost, 255));
    return out;
}

BoxColour box_colour(const PictureView& p, double x0, double y0, double x1, double y1) {
    BoxColour out;
    if (!p.rgba || p.width <= 0 || p.height <= 0) return out;
    const auto cut = [](double a, double b, int size, int& from, int& to) {
        if (a > b) std::swap(a, b);
        from = std::clamp(static_cast<int>(std::floor(a * size)), 0, size - 1);
        to = std::clamp(static_cast<int>(std::ceil(b * size)), from + 1, size);
    };
    int l, r, t, b;
    cut(x0, x1, p.width, l, r);
    cut(y0, y1, p.height, t, b);
    const auto& lin = linear_table();
    double sum[3] = {}, light[3] = {};
    for (int y = t; y < b; ++y)
        for (int x = l; x < r; ++x) {
            const uint8_t* c = p.rgba + (static_cast<size_t>(y) * static_cast<size_t>(p.width) + static_cast<size_t>(x)) * 4;
            for (int k = 0; k < 3; ++k) sum[k] += c[k], light[k] += lin[c[k]];
        }
    out.pixels = static_cast<int64_t>(r - l) * (b - t);
    const double n = static_cast<double>(out.pixels);
    out.r = sum[0] / n, out.g = sum[1] / n, out.b = sum[2] / n;
    out.light = (0.2126 * light[0] + 0.7152 * light[1] + 0.0722 * light[2]) / n;
    out.brightness = out.light <= 216.0 / 24389 ? out.light * 24389 / 27 : 116 * std::cbrt(out.light) - 16;
    return out;
}

LineUp line_up(const PictureView& a, const PictureView& b) {
    LineUp out;
    if (!a.rgba || !b.rgba || a.width != b.width || a.height != b.height || a.width < 160 || a.height < 90) return out;
    // From a small copy, where a big shift is a few pixels, up to the full size.
    std::vector<Edges> ea, eb;
    Grey ga = grey_of(a), gb = grey_of(b);
    for (;;) {
        ea.push_back(edges_of(ga));
        eb.push_back(edges_of(gb));
        if (ga.w < 400 || ga.h < 200) break;
        ga = half(ga);
        gb = half(gb);
    }
    const int top = static_cast<int>(ea.size()) - 1;
    constexpr int kAcross = 8, kDown = 6;
    const int bw = a.width / (kAcross + 2), bh = a.height / (kDown + 2);
    std::vector<Found> found;
    for (int j = 0; j < kDown; ++j)
        for (int i = 0; i < kAcross; ++i) {
            const Box full{bw + i * bw, bh + j * bh, bw, bh};
            Found f{full.x + bw / 2.0 - a.width / 2.0, full.y + bh / 2.0 - a.height / 2.0, 0, 0, false};
            int dx = 0, dy = 0;
            float best = -2;
            for (int level = top; level >= 0; --level) {
                const Box k{full.x >> level, full.y >> level, std::max(full.w >> level, 8), std::max(full.h >> level, 8)};
                const int reach = level == top ? std::max(6, ea[static_cast<size_t>(top)].w / 20) : 2;
                const int cx = level == top ? 0 : dx * 2, cy = level == top ? 0 : dy * 2;
                best = -2;
                for (int y = cy - reach; y <= cy + reach; ++y)
                    for (int x = cx - reach; x <= cx + reach; ++x)
                        if (const float s = fit(ea[static_cast<size_t>(level)], eb[static_cast<size_t>(level)], k, x, y); s > best) best = s, dx = x, dy = y;
                if (best < 0.1f) break;
            }
            if (best > 0.25f) {
                const auto at = [&](int x, int y) { return fit(ea[0], eb[0], full, dx + x, dy + y); };
                f.dx = dx + between(at(-1, 0), best, at(1, 0));
                f.dy = dy + between(at(0, -1), best, at(0, 1));
                f.good = true;
            }
            found.push_back(f);
        }
    out.of = static_cast<int>(found.size());
    // The shift most parts agree on: from each pair of them, the one with the most followers.
    const double near = std::max(1.5, a.width / 640.0);
    double best[4] = {};
    int most = 0;
    for (size_t i = 0; i < found.size(); ++i)
        for (size_t j = i + 1; j < found.size(); ++j) {
            const Found &p = found[i], &q = found[j];
            if (!p.good || !q.good) continue;
            const double x = q.x - p.x, y = q.y - p.y, u = q.dx - p.dx, v = q.dy - p.dy, rr = x * x + y * y;
            const double s = (x * u + y * v) / rr, t = (x * v - y * u) / rr;
            if (std::fabs(s) > 0.15 || std::fabs(t) > 0.1) continue;
            const double m[4] = {p.dx - (s * p.x - t * p.y), p.dy - (s * p.y + t * p.x), s, t};
            const int n = static_cast<int>(std::count_if(found.begin(), found.end(), [&](const Found& f) { return f.good && off(f, m) < near; }));
            if (n > most) most = n, std::copy_n(m, 4, best);
        }
    if (most < 8) return out;
    for (int round = 0; round < 3; ++round) {
        std::vector<Found> in = found;
        for (Found& f : in) f.good = f.good && off(f, best) < near;
        if (!solve(in, best)) return out;
    }
    out.used = static_cast<int>(std::count_if(found.begin(), found.end(), [&](const Found& f) { return f.good && off(f, best) < near; }));
    if (out.used < 8) return out;
    out.known = true;
    out.right = best[0];
    out.down = best[1];
    out.bigger = best[2] * 100;
    out.turned = std::atan2(best[3], 1 + best[2]) * 57.29577951308232;
    for (const double sx : {-0.5, 0.5})
        for (const double sy : {-0.5, 0.5}) {
            const double x = sx * a.width, y = sy * a.height;
            out.worst = std::max(out.worst, std::hypot(best[0] + best[2] * x - best[3] * y, best[1] + best[2] * y + best[3] * x));
        }
    return out;
}

std::vector<uint8_t> side_by_side(const PictureView& a, const PictureView& b, int gap) {
    if (!a.rgba || !b.rgba || a.height != b.height || gap < 0) return {};
    const size_t wide = static_cast<size_t>(a.width + gap + b.width);
    std::vector<uint8_t> out(wide * static_cast<size_t>(a.height) * 3, 0);
    const auto put = [&](const PictureView& p, size_t left) {
        for (size_t y = 0; y < static_cast<size_t>(p.height); ++y)
            for (size_t x = 0, w = static_cast<size_t>(p.width); x < w; ++x)
                std::copy_n(p.rgba + (y * w + x) * 4, 3, out.data() + (y * wide + left + x) * 3);
    };
    put(a, 0);
    put(b, static_cast<size_t>(a.width + gap));
    return out;
}

} // namespace castlemist::img
