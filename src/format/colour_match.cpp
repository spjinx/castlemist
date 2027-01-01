/// @file
/// @brief Colour differences and the main colours of a picture (castlemist/format/colour_match.h).

#include "castlemist/format/colour_match.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace castlemist::colour {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kWhite[3] = {0.95047, 1.0, 1.08883};   // D65

double to_linear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double from_linear(double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055; }

std::array<double, 3> linear_of(const Lab& c) {
    const double fy = (c.l + 16) / 116, f[3] = {fy + c.a / 500, fy, fy - c.b / 200};
    double xyz[3];
    for (int i = 0; i < 3; ++i) {
        const double t = f[i];
        xyz[i] = kWhite[i] * (t > 6.0 / 29 ? t * t * t : (t - 16.0 / 116) * 3 * 36 / 841);
    }
    return {3.2404542 * xyz[0] - 1.5371385 * xyz[1] - 0.4985314 * xyz[2],
            -0.9692660 * xyz[0] + 1.8760108 * xyz[1] + 0.0415560 * xyz[2],
            0.0556434 * xyz[0] - 0.2040259 * xyz[1] + 1.0572252 * xyz[2]};
}

bool on_screen(const std::array<double, 3>& rgb) {
    return std::all_of(rgb.begin(), rgb.end(), [](double c) { return c >= -0.0005 && c <= 1.0005; });
}

double square(double v) { return v * v; }

} // namespace

Lab to_lab(Rgb8 rgb) {
    const double r = to_linear(rgb[0] / 255.0), g = to_linear(rgb[1] / 255.0), b = to_linear(rgb[2] / 255.0);
    const double xyz[3] = {0.4124564 * r + 0.3575761 * g + 0.1804375 * b, 0.2126729 * r + 0.7151522 * g + 0.0721750 * b,
                           0.0193339 * r + 0.1191920 * g + 0.9503041 * b};
    double f[3];
    for (int i = 0; i < 3; ++i) {
        const double t = xyz[i] / kWhite[i];
        f[i] = t > 216.0 / 24389 ? std::cbrt(t) : t * 841 / 108 + 16.0 / 116;
    }
    return {116 * f[1] - 16, 500 * (f[0] - f[1]), 200 * (f[1] - f[2])};
}

Rgb8 to_rgb(const Lab& lab) {
    Lab c{std::clamp(lab.l, 0.0, 100.0), lab.a, lab.b};
    std::array<double, 3> rgb = linear_of(c);
    if (!on_screen(rgb)) {
        double low = 0, high = 1;   // how much of its chroma it can keep
        for (int i = 0; i < 20; ++i) {
            const double at = (low + high) / 2;
            (on_screen(linear_of({c.l, lab.a * at, lab.b * at})) ? low : high) = at;
        }
        rgb = linear_of({c.l, lab.a * low, lab.b * low});
    }
    Rgb8 out{};
    for (size_t i = 0; i < 3; ++i) out[i] = static_cast<uint8_t>(std::lround(255 * std::clamp(from_linear(std::max(0.0, rgb[i])), 0.0, 1.0)));
    return out;
}

// The formula as Sharma, Wu and Dalal write it out (2005); their pairs are in the test.
double difference(const Lab& x, const Lab& y) {
    const double c7 = std::pow((std::hypot(x.a, x.b) + std::hypot(y.a, y.b)) / 2, 7);
    const double g = 0.5 * (1 - std::sqrt(c7 / (c7 + 6103515625.0)));   // 25^7
    const double a1 = (1 + g) * x.a, a2 = (1 + g) * y.a, c1 = std::hypot(a1, x.b), c2 = std::hypot(a2, y.b);
    const auto hue = [](double b, double a) {
        const double h = a == 0 && b == 0 ? 0 : std::atan2(b, a) * 180 / kPi;
        return h < 0 ? h + 360 : h;
    };
    const double h1 = hue(x.b, a1), h2 = hue(y.b, a2), apart = std::abs(h1 - h2);
    double dh = h2 - h1, mean = h1 + h2;
    if (c1 * c2 == 0) dh = 0;
    else if (apart > 180) dh += h2 <= h1 ? 360 : -360, mean += h1 + h2 < 360 ? 360 : -360;
    if (c1 * c2 != 0) mean /= 2;
    const double rad = kPi / 180, dl = y.l - x.l, dc = c2 - c1, dH = 2 * std::sqrt(c1 * c2) * std::sin(dh * rad / 2);
    const double l50 = square((x.l + y.l) / 2 - 50), cm = (c1 + c2) / 2, cm7 = std::pow(cm, 7);
    const double t = 1 - 0.17 * std::cos((mean - 30) * rad) + 0.24 * std::cos(2 * mean * rad) + 0.32 * std::cos((3 * mean + 6) * rad) -
                     0.20 * std::cos((4 * mean - 63) * rad);
    const double sl = 1 + 0.015 * l50 / std::sqrt(20 + l50), sc = 1 + 0.045 * cm, sh = 1 + 0.015 * cm * t;
    const double rt = -2 * std::sqrt(cm7 / (cm7 + 6103515625.0)) * std::sin(60 * std::exp(-square((mean - 275) / 25)) * rad);
    return std::sqrt(square(dl / sl) + square(dc / sc) + square(dH / sh) + rt * (dc / sc) * (dH / sh));
}

std::optional<Rgb8> parse_hex(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) text.remove_suffix(1);
    if (!text.empty() && text.front() == '#') text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 3) return std::nullopt;
    std::array<uint8_t, 6> digits{};
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c >= '0' && c <= '9') digits[i] = static_cast<uint8_t>(c - '0');
        else if (c >= 'a' && c <= 'f') digits[i] = static_cast<uint8_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digits[i] = static_cast<uint8_t>(c - 'A' + 10);
        else return std::nullopt;
    }
    Rgb8 out{};
    for (size_t i = 0; i < 3; ++i)
        out[i] = static_cast<uint8_t>(text.size() == 3 ? digits[i] * 17 : digits[2 * i] * 16 + digits[2 * i + 1]);
    return out;
}

std::string to_hex(Rgb8 rgb) {
    char b[8];
    std::snprintf(b, sizeof b, "#%02X%02X%02X", rgb[0], rgb[1], rgb[2]);
    return b;
}

std::vector<MainColour> main_colours(const uint8_t* rgba, int w, int h, size_t most) {
    if (!rgba || w <= 0 || h <= 0 || !most) return {};
    // About 16,000 pixels, evenly spread. Not a smaller picture: that would mix colours that are not there.
    const int step = std::max(1, static_cast<int>(std::sqrt(static_cast<double>(w) * h / 16000.0)));
    std::vector<Lab> seen;
    for (int y = step / 2; y < h; y += step)
        for (int x = step / 2; x < w; x += step) {
            const uint8_t* p = rgba + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
            if (p[3] >= 128) seen.push_back(to_lab({p[0], p[1], p[2]}));
        }
    if (seen.empty()) return {};
    const auto far2 = [](const Lab& p, const Lab& q) { return square(p.l - q.l) + square(p.a - q.a) + square(p.b - q.b); };
    struct Group {
        Lab at;
        size_t n = 0;
    };
    // Groups that start as far from each other as the picture allows, then settle.
    Lab mean;
    for (const Lab& c : seen) mean.l += c.l, mean.a += c.a, mean.b += c.b;
    mean = {mean.l / static_cast<double>(seen.size()), mean.a / static_cast<double>(seen.size()), mean.b / static_cast<double>(seen.size())};
    std::vector<Group> groups;
    const size_t want = std::max<size_t>(8, most * 2);
    std::vector<double> nearest(seen.size(), 1e30);
    size_t next = static_cast<size_t>(std::min_element(seen.begin(), seen.end(), [&](const Lab& p, const Lab& q) { return far2(p, mean) < far2(q, mean); }) - seen.begin());
    while (groups.size() < want) {
        groups.push_back({seen[next], 0});
        double most_far = 0;
        for (size_t i = 0; i < seen.size(); ++i) {
            nearest[i] = std::min(nearest[i], far2(seen[i], groups.back().at));
            if (nearest[i] > most_far) most_far = nearest[i], next = i;
        }
        if (most_far < 25) break;
    }
    for (int round = 0; round < 16; ++round) {
        std::vector<Lab> sum(groups.size());
        for (Group& g : groups) g.n = 0;
        for (const Lab& c : seen) {
            size_t at = 0;
            for (size_t k = 1; k < groups.size(); ++k)
                if (far2(c, groups[k].at) < far2(c, groups[at].at)) at = k;
            sum[at].l += c.l, sum[at].a += c.a, sum[at].b += c.b;
            ++groups[at].n;
        }
        for (size_t k = 0; k < groups.size(); ++k)
            if (const double n = static_cast<double>(groups[k].n); n > 0) groups[k].at = {sum[k].l / n, sum[k].a / n, sum[k].b / n};
    }
    std::erase_if(groups, [&](const Group& g) { return g.n * 200 < seen.size(); });   // under half a percent: a speck
    // Two that look alike are one.
    for (bool again = true; again;) {
        again = false;
        for (size_t i = 0; i < groups.size() && !again; ++i)
            for (size_t k = i + 1; k < groups.size() && !again; ++k) {
                if (difference(groups[i].at, groups[k].at) >= 9) continue;
                Group& a = groups[i];
                const Group& b = groups[k];
                const double n = static_cast<double>(a.n), m = static_cast<double>(b.n), all = n + m;
                a = {{(a.at.l * n + b.at.l * m) / all, (a.at.a * n + b.at.a * m) / all, (a.at.b * n + b.at.b * m) / all}, a.n + b.n};
                groups.erase(groups.begin() + static_cast<std::ptrdiff_t>(k));
                again = true;
            }
    }
    const auto weight = [](const Group& g) { return static_cast<double>(g.n) * (1 + std::hypot(g.at.a, g.at.b) / 25); };
    std::stable_sort(groups.begin(), groups.end(), [&](const Group& p, const Group& q) { return weight(p) > weight(q); });
    std::vector<MainColour> out;
    for (const Group& g : groups) {
        if (out.size() == most) break;
        out.push_back({to_rgb(g.at), static_cast<float>(g.n) / static_cast<float>(seen.size())});
    }
    return out;
}

} // namespace castlemist::colour
