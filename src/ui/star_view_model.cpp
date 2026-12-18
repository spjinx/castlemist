/// @file
/// @brief The star-field preview's pure parts (detail/star_view.h).

#include "detail/star_view.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace castlemist::ui::stars {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kHalfPi = kPi / 2;
constexpr float kTwoPi = 2 * kPi;
/// The atlas size a star is sized against when there is no atlas.
constexpr int kNominalAtlas = 256;

/// Half-extents in pixels before the half-pixel floor: 0.5 x size x S x rectangle px.
void raw_half_px(const View& view, float scale, const Star& s, float& hu, float& hv) {
    const float aw = static_cast<float>(view.atlas_w > 0 ? view.atlas_w : kNominalAtlas);
    const float ah = static_cast<float>(view.atlas_h > 0 ? view.atlas_h : kNominalAtlas);
    hu = 0.5f * view.size * scale * std::fabs(s.u1 - s.u0) * aw;
    hv = 0.5f * view.size * scale * std::fabs(s.v1 - s.v0) * ah;
    if (!std::isfinite(hu)) hu = 0;
    if (!std::isfinite(hv)) hv = 0;
}

/// Bilinear atlas sample at (u, v), clamped to the edge; channels 0..1.
void sample(const Image& img, float u, float v, float out[3]) {
    const float x = std::clamp(u * img.width - 0.5f, 0.0f, static_cast<float>(img.width - 1));
    const float y = std::clamp(v * img.height - 0.5f, 0.0f, static_cast<float>(img.height - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, img.width - 1), y1 = std::min(y0 + 1, img.height - 1);
    const float fx = x - x0, fy = y - y0;
    auto at = [&](int xx, int yy, int c) {
        return img.rgba[(static_cast<size_t>(yy) * img.width + xx) * 4 + c] * (1.0f / 255.0f);
    };
    for (int c = 0; c < 3; ++c) {
        const float top = at(x0, y0, c) + (at(x1, y0, c) - at(x0, y0, c)) * fx;
        const float bot = at(x0, y1, c) + (at(x1, y1, c) - at(x0, y1, c)) * fx;
        out[c] = top + (bot - top) * fy;
    }
}

} // namespace

Layout make_layout(Projection proj, int width, int height) {
    Layout l;
    l.proj = proj;
    l.width = std::max(0, width);
    l.height = std::max(0, height);
    const float w = static_cast<float>(l.width), h = static_cast<float>(l.height);
    if (proj == Projection::Dome) {
        l.cx = w / 2;
        l.cy = h / 2;
        l.radius = std::max(0.0f, std::min(w, h) / 2 - kMargin);
    } else {
        const float aw = std::max(0.0f, w - 2 * kMargin), ah = std::max(0.0f, h - 2 * kMargin);
        l.w = std::min(aw, 4 * ah);
        l.h = l.w / 4;
        l.left = (w - l.w) / 2;
        l.top = (h - l.h) / 2;
    }
    return l;
}

bool project(const Layout& layout, float e0, float e1, float& x, float& y) {
    if (!std::isfinite(e0) || !std::isfinite(e1) || e1 < 0 || e1 > kHalfPi + 1e-4f) return false;
    e1 = std::min(e1, kHalfPi);
    if (layout.proj == Projection::Dome) {
        const float r = layout.radius * (1 - e1 / kHalfPi);
        x = layout.cx - r * std::cos(e0);
        y = layout.cy + r * std::sin(e0);
    } else {
        float t = std::fmod(e0 + kHalfPi, kTwoPi);   // 0 at north
        if (t < 0) t += kTwoPi;
        x = layout.left + layout.w * (t / kTwoPi);
        y = layout.top + layout.h * (1 - e1 / kHalfPi);
    }
    return true;
}

float compass_azimuth(Compass c) {
    switch (c) {
    case Compass::E: return 0.0f;
    case Compass::S: return kHalfPi;
    case Compass::W: return kPi;
    case Compass::N: break;
    }
    return -kHalfPi;
}

void compass_point(const Layout& layout, Compass c, float& x, float& y) {
    const float a = compass_azimuth(c);
    if (layout.proj == Projection::Dome) {
        const float r = layout.radius + kMargin / 2.0f;
        x = layout.cx - r * std::cos(a);
        y = layout.cy + r * std::sin(a);
    } else {
        float hy;
        project(layout, a, 0.0f, x, hy);
        y = layout.top + layout.h + kMargin / 2.0f;
    }
}

Axes sprite_axes(const Layout& layout, float e0) {
    Axes a;
    if (layout.proj == Projection::Dome) {
        // eL = (sin e0, cos e0, 0) and eD's horizontal part (cos e0, -sin e0) in the
        // §8.3 frame (+x east, +y north), seen from below: east -> left, north -> up.
        a.lx = -std::sin(e0);
        a.ly = -std::cos(e0);
        a.dx = -std::cos(e0);
        a.dy = std::sin(e0);
    } else {
        a.lx = -1;
        a.ly = 0;
        a.dx = 0;
        a.dy = 1;
    }
    return a;
}

void sprite_half_px(const View& view, float scale, const Star& s, float& hu, float& hv) {
    raw_half_px(view, scale, s, hu, hv);
    hu = std::max(hu, 0.5f);
    hv = std::max(hv, 0.5f);
}

int hit_test(const View& view, const StarField& field, float mx, float my, float pick_px) {
    int best = -1;
    float best_d2 = 0;
    for (size_t i = 0; i < field.stars.size(); ++i) {
        const Star& s = field.stars[i];
        float x, y;
        if (!project(view.layout, s.e0, s.e1, x, y)) continue;
        float hu, hv;
        sprite_half_px(view, field.scale, s, hu, hv);
        const float reach = std::max(pick_px, std::sqrt(hu * hu + hv * hv));
        const float d2 = (x - mx) * (x - mx) + (y - my) * (y - my);
        if (d2 > reach * reach) continue;
        if (best < 0 || d2 < best_d2) {
            best = static_cast<int>(i);
            best_d2 = d2;
        }
    }
    return best;
}

void render_stars(const View& view, const StarField& field, const Image* atlas, std::vector<uint32_t>& bgra) {
    const int W = view.layout.width, H = view.layout.height;
    if (W <= 0 || H <= 0) {
        bgra.clear();
        return;
    }
    const bool sprites = atlas && atlas->ok();
    std::vector<float> acc(static_cast<size_t>(W) * H * 3, 0.0f);
    for (const Star& s : field.stars) {
        float px, py;
        if (!project(view.layout, s.e0, s.e1, px, py)) continue;
        float hu0, hv0;
        raw_half_px(view, field.scale, s, hu0, hv0);
        if (!(hu0 > 0) || !(hv0 > 0)) continue;
        const float hu = std::max(hu0, 0.5f), hv = std::max(hv0, 0.5f);
        // Drawn no smaller than a pixel, a tiny sprite is dimmed by the area it
        // gained, so it adds the light its true size would.
        const float energy = (hu0 * hv0) / (hu * hv);
        const Axes ax = sprite_axes(view.layout, s.e0);
        const float ex = std::fabs(ax.lx) * hu + std::fabs(ax.dx) * hv;
        const float ey = std::fabs(ax.ly) * hu + std::fabs(ax.dy) * hv;
        const int x0 = std::max(0, static_cast<int>(std::floor(px - ex)));
        const int x1 = std::min(W - 1, static_cast<int>(std::floor(px + ex)));
        const int y0 = std::max(0, static_cast<int>(std::floor(py - ey)));
        const int y1 = std::min(H - 1, static_cast<int>(std::floor(py + ey)));
        const float small = std::min(hu, hv);
        const int n = small < 2 ? 4 : (small < 6 ? 2 : 1);   // subsamples per axis
        const float weight = energy / static_cast<float>(n * n);
        for (int j = y0; j <= y1; ++j) {
            for (int i = x0; i <= x1; ++i) {
                float sum[3] = {0, 0, 0};
                for (int sj = 0; sj < n; ++sj) {
                    for (int si = 0; si < n; ++si) {
                        const float qx = i + (si + 0.5f) / n - px, qy = j + (sj + 0.5f) / n - py;
                        const float a = (qx * ax.lx + qy * ax.ly) / hu;
                        const float b = (qx * ax.dx + qy * ax.dy) / hv;
                        if (std::fabs(a) > 1 || std::fabs(b) > 1) continue;
                        if (sprites) {
                            // §8.5: u from the u0 side (a = +1), v toward the v1 side (b = +1).
                            float t[3];
                            sample(*atlas, s.u0 + (s.u1 - s.u0) * (1 - a) / 2, s.v0 + (s.v1 - s.v0) * (1 + b) / 2, t);
                            for (int c = 0; c < 3; ++c) sum[c] += 2 * t[c] * t[c];   // §8.4, tw = 0
                        } else {
                            const float f = std::max(0.0f, 1 - (a * a + b * b));
                            for (int c = 0; c < 3; ++c) sum[c] += f;
                        }
                    }
                }
                float* o = &acc[(static_cast<size_t>(j) * W + i) * 3];
                for (int c = 0; c < 3; ++c) o[c] += sum[c] * weight;
            }
        }
    }
    bgra.resize(static_cast<size_t>(W) * H);
    for (size_t k = 0; k < bgra.size(); ++k) {
        uint32_t ch[3];
        for (int c = 0; c < 3; ++c)
            ch[c] = static_cast<uint32_t>(std::lround(std::clamp(acc[k * 3 + c] * 255.0f, 0.0f, 255.0f)));
        bgra[k] = 0xFF000000u | (ch[0] << 16) | (ch[1] << 8) | ch[2];
    }
}

PixelRect atlas_rect_px(const Star& s, int atlas_w, int atlas_h) {
    PixelRect r;
    auto span = [](float a, float b, int size, int& at, int& len) {
        if (!std::isfinite(a) || !std::isfinite(b) || size <= 0) return;
        const long p = std::lround(std::min(a, b) * size), q = std::lround(std::max(a, b) * size);
        at = static_cast<int>(p);
        len = static_cast<int>(q - p);
    };
    span(s.u0, s.u1, atlas_w, r.x, r.w);
    span(s.v0, s.v1, atlas_h, r.y, r.h);
    return r;
}

std::wstring hover_text(const StarField& field, int index, int atlas_w, int atlas_h) {
    if (index < 0 || static_cast<size_t>(index) >= field.stars.size()) return {};
    const Star& s = field.stars[static_cast<size_t>(index)];
    wchar_t buf[512];
    // Compass bearing: degrees clockwise from north (e0 = -pi/2), for reading the map.
    double bearing = std::fmod(degrees(s.e0) + 90.0, 360.0);
    if (bearing < 0) bearing += 360.0;
    int n = std::swprintf(buf, 512,
                          L"Star #%d of %zu\r\n"
                          L"Azimuth    %.2f°  (%.4f rad)\r\n"
                          L"Elevation  %.2f°  (%.4f rad)\r\n"
                          L"Bearing    %.1f° from north\r\n",
                          index, field.stars.size(), degrees(s.e0), static_cast<double>(s.e0), degrees(s.e1),
                          static_cast<double>(s.e1), bearing);
    std::wstring out(buf, n > 0 ? static_cast<size_t>(n) : 0);
    if (atlas_w > 0 && atlas_h > 0) {
        const PixelRect r = atlas_rect_px(s, atlas_w, atlas_h);
        n = std::swprintf(buf, 512, L"Atlas rect x %d, y %d, %d x %d px\r\n", r.x, r.y, r.w, r.h);
    } else {
        n = std::swprintf(buf, 512, L"Atlas rect u %.4f-%.4f, v %.4f-%.4f\r\n", static_cast<double>(s.u0),
                          static_cast<double>(s.u1), static_cast<double>(s.v0), static_cast<double>(s.v1));
    }
    out.append(buf, n > 0 ? static_cast<size_t>(n) : 0);
    return out;
}

std::wstring info_text(const StarField& field, const std::string& atlas_status) {
    std::wstring t = L"\r\n--- Star field (STAR) ---\r\n";
    if (!field.ok()) {
        const std::string why = field.error.empty() ? std::string("no STAR chunk") : field.error;
        t += L"This star field could not be read: " + std::wstring(why.begin(), why.end()) + L"\r\n";
        return t;
    }
    wchar_t buf[512];
    int n = std::swprintf(buf, 512, L"Stars: %zu\r\nSize scale S: %g\r\n", field.stars.size(),
                          static_cast<double>(field.scale));
    t.append(buf, n > 0 ? static_cast<size_t>(n) : 0);
    if (field.atlas) {
        t += L"Atlas fileId: " + std::to_wstring(field.atlas);
        if (!atlas_status.empty()) t += L"  (" + std::wstring(atlas_status.begin(), atlas_status.end()) + L")";
        t += L"\r\n";
    } else {
        t += L"Atlas fileId: none\r\n";
    }
    const castlemist::format::StarFieldRange r = castlemist::format::star_field_range(field);
    if (r.any) {
        n = std::swprintf(buf, 512,
                          L"Azimuth e0: %.4f .. %.4f rad  (%.2f° .. %.2f°)\r\n"
                          L"Elevation e1: %.4f .. %.4f rad  (%.2f° .. %.2f°)\r\n",
                          static_cast<double>(r.az_min), static_cast<double>(r.az_max), degrees(r.az_min),
                          degrees(r.az_max), static_cast<double>(r.el_min), static_cast<double>(r.el_max),
                          degrees(r.el_min), degrees(r.el_max));
        t.append(buf, n > 0 ? static_cast<size_t>(n) : 0);
    }
    if (r.non_finite) t += L"Not drawn (non-finite direction): " + std::to_wstring(r.non_finite) + L"\r\n";
    t += L"e0 = 0 is east and grows toward south; e1 is the elevation above the horizon "
         L"(docs/research/gw2-sky.md §8.3).\r\n";
    return t;
}

} // namespace castlemist::ui::stars
