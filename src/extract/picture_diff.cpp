/// @file
/// @brief The texture compare (castlemist/extract/picture_diff.h).

#include "castlemist/extract/picture_diff.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace castlemist::extract {

std::vector<uint8_t> shrink(const std::vector<uint8_t>& rgba, int width, int height, int w, int h) {
    std::vector<uint8_t> out(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const int y0 = static_cast<int>(int64_t{y} * height / h), y1 = std::max(y0 + 1, static_cast<int>(int64_t{y + 1} * height / h));
        for (int x = 0; x < w; ++x) {
            const int x0 = static_cast<int>(int64_t{x} * width / w), x1 = std::max(x0 + 1, static_cast<int>(int64_t{x + 1} * width / w));
            uint64_t sum[4] = {};
            for (int v = y0; v < y1; ++v) {
                const uint8_t* p = rgba.data() + (static_cast<size_t>(v) * width + x0) * 4;
                for (int u = x0; u < x1; ++u)
                    for (int c = 0; c < 4; ++c) sum[c] += *p++;
            }
            const uint64_t n = static_cast<uint64_t>(y1 - y0) * (x1 - x0);
            for (int c = 0; c < 4; ++c) out[(static_cast<size_t>(y) * w + x) * 4 + c] = static_cast<uint8_t>((sum[c] + n / 2) / n);
        }
    }
    return out;
}

PictureDiff compare_pictures(const ComparePicture& a, const ComparePicture& b) {
    PictureDiff d;
    if (!a.rgba || !b.rgba || a.rgba->empty() || b.rgba->empty()) return d;
    d.width = std::min(a.width, b.width);
    d.height = std::min(a.height, b.height);
    d.resized = a.width != b.width || a.height != b.height;
    const auto fit = [&](const ComparePicture& p) {
        if (p.width == d.width && p.height == d.height) return p.rgba;
        return std::shared_ptr<const std::vector<uint8_t>>(std::make_shared<std::vector<uint8_t>>(shrink(*p.rgba, p.width, p.height, d.width, d.height)));
    };
    d.left = fit(a), d.right = fit(b);
    d.pixels = static_cast<uint64_t>(d.width) * d.height;
    uint64_t sum = 0, colours = 0, alpha = 0;
    const uint8_t *x = d.left->data(), *y = d.right->data();
    for (uint64_t i = 0; i < d.pixels; ++i, x += 4, y += 4) {
        int far = 0;
        for (int c = 0; c < 4; ++c) {
            const int off = std::abs(int(x[c]) - int(y[c]));
            sum += static_cast<uint64_t>(off);
            far = std::max(far, off);
            (c < 3 ? colours : alpha) += static_cast<uint64_t>(off);
        }
        d.differ += far != 0;
        d.most = std::max(d.most, far);
    }
    d.mean = static_cast<double>(sum) / static_cast<double>(d.pixels * 4);
    d.same_colours = colours == 0;
    d.same_alpha = alpha == 0;
    return d;
}

std::string picture_words(const ComparePicture& a, const ComparePicture& b, const PictureDiff& d) {
    if (!d.width) return "One of the pictures could not be read";
    constexpr double kLooksSame = 3;   // of 255, on average: less than another compression makes
    const std::string size = d.resized ? "other size" : "";
    if (!d.differ) {
        std::string other = size;
        if (a.format != b.format) other += (other.empty() ? "" : " and ") + std::string("other format");
        else if (a.mips != b.mips && !d.resized) other = "other number of mips";
        return "Same picture, " + (other.empty() ? "other bytes in the file" : other);
    }
    if (d.mean <= kLooksSame && (d.resized || a.format != b.format))
        return "Looks the same, " + (d.resized ? size : std::string("other format"));
    if (!d.resized && d.same_colours) return "Same colors, other alpha";
    const double share = 100.0 * static_cast<double>(d.differ) / static_cast<double>(d.pixels);
    std::string out = "Less than 0.1% of the pixels differ";
    if (share >= 0.1) {
        char text[64];
        std::snprintf(text, sizeof text, "%.*f%% of the pixels differ", share < 10 ? 1 : 0, share);
        out = text;
    }
    if (d.mean <= kLooksSame && d.most <= 24) out += ", only a little";
    if (!d.resized && d.same_alpha) out += ", same alpha";
    return out + (d.resized ? ", " + size : "");
}

} // namespace castlemist::extract
