/// @file
/// @brief The star-field preview's 3D view, its pure parts (detail/star_view_3d.h).

#include "detail/star_view_3d.h"

#include "castlemist/ui/shell_image.h"   // the zoom ladder, shared with the image view

#include <algorithm>
#include <cmath>
#include <utility>

namespace castlemist::ui::stars {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kHalfPi = kPi / 2;
constexpr float kRad = kPi / 180;
constexpr uint32_t kSkyPixel = 0xFF000000u, kGroundPixel = 0xFF0B0E13u;
/// Outside: the camera's distance from its target at zoom 1, in dome radii. The
/// target is a little above the middle of the ground, so the half sphere is centred.
constexpr float kOutsideDistance = 2.9f, kTargetUp = 0.35f;
constexpr float kOutsideHalfFov = 22.5f * kRad;

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/// The camera worked out: position and axes in map axes, and the lens in pixels.
struct Eye {
    float pos[3] = {0, 0, 0}, fwd[3], right[3], up[3];
    float focal = 0, cx = 0, cy = 0, near_z = 0.02f;
    bool outside = false;
};

Eye make_eye(const DomeView& v) {
    Eye e;
    const Camera& c = v.camera;
    e.outside = c.look == Look::Outside;
    const float p = e.outside ? -c.pitch : c.pitch;
    const float sb = std::sin(c.bearing), cb = std::cos(c.bearing), sp = std::sin(p), cp = std::cos(p);
    e.fwd[0] = cp * sb;   e.fwd[1] = cp * cb;   e.fwd[2] = -sp;
    e.right[0] = cb;      e.right[1] = -sb;     e.right[2] = 0;
    e.up[0] = -sp * sb;   e.up[1] = -sp * cb;   e.up[2] = -cp;
    e.cx = v.width / 2.0f;
    e.cy = v.height / 2.0f;
    if (e.outside) {
        const float d = kOutsideDistance / c.zoom;
        for (int i = 0; i < 3; ++i) e.pos[i] = -e.fwd[i] * d;
        e.pos[2] -= kTargetUp;
        e.focal = std::min(v.width, v.height) / 2.0f / std::tan(kOutsideHalfFov);
        e.near_z = 0.05f;
    } else {
        e.focal = std::max(v.width, v.height) / 2.0f * c.zoom;
    }
    return e;
}

/// @p p (map axes, dome radii) seen from the eye: right, up and forward distances.
void to_eye(const Eye& e, const float p[3], float out[3]) {
    const float r[3] = {p[0] - e.pos[0], p[1] - e.pos[1], p[2] - e.pos[2]};
    out[0] = dot(r, e.right);
    out[1] = dot(r, e.up);
    out[2] = dot(r, e.fwd);
}

bool project_point(const Eye& e, const float p[3], float& x, float& y) {
    float q[3];
    to_eye(e, p, q);
    if (!(q[2] > e.near_z)) return false;
    x = e.cx + e.focal * q[0] / q[2];
    y = e.cy - e.focal * q[1] / q[2];
    return true;
}

void direction(float e0, float e1, float d[3]) {
    d[0] = std::cos(e1) * std::cos(e0);
    d[1] = -std::cos(e1) * std::sin(e0);
    d[2] = -std::sin(e1);
}

bool shown(float e0, float e1) { return std::isfinite(e0) && std::isfinite(e1) && e1 >= 0 && e1 <= kHalfPi + 1e-4f; }

/// Seen from outside through the dome: its surface there faces away.
bool on_far_side(const Eye& e, const float p[3]) {
    if (!e.outside) return false;
    const float r[3] = {p[0] - e.pos[0], p[1] - e.pos[1], p[2] - e.pos[2]};
    return dot(r, p) > 0;
}

/// A star's quad on the screen: its centre, and the vectors from there to the
/// middle of its u0 side (a) and its v1 side (d).
struct Sprite {
    float x = 0, y = 0, ax = 0, ay = 0, dx = 0, dy = 0;
    float energy = 1;   ///< the light left after widening it
};

bool place_star(const Eye& e, float size, float scale, const Star& s, Sprite& out) {
    if (!shown(s.e0, s.e1)) return false;
    const castlemist::format::StarQuad q = castlemist::format::star_quad(s, scale);
    if (!(q.au > 0) || !(q.av > 0) || !(size > 0)) return false;
    float c[3];
    to_eye(e, q.c, c);
    if (!(c[2] > e.near_z)) return false;
    out.x = e.cx + e.focal * c[0] / c[2];
    out.y = e.cy - e.focal * c[1] / c[2];
    // A star is a fraction of a degree wide, so the perspective is straight across it.
    auto side = [&](const float dir[3], float half, float& sx, float& sy) {
        const float r = dot(dir, e.right) * half, u = dot(dir, e.up) * half, f = dot(dir, e.fwd) * half;
        sx = e.focal * (r * c[2] - c[0] * f) / (c[2] * c[2]);
        sy = -e.focal * (u * c[2] - c[1] * f) / (c[2] * c[2]);
    };
    side(q.eL, q.au * size, out.ax, out.ay);
    side(q.eD, q.av * size, out.dx, out.dy);

    // At least a pixel wide and high. Seen edge-on (from outside, at the dome's
    // edge) the quad is a line: it is opened across its longer side.
    const float area = std::fabs(out.ax * out.dy - out.ay * out.dx);
    float la = std::hypot(out.ax, out.ay), ld = std::hypot(out.dx, out.dy);
    if (!std::isfinite(area) || !(la + ld > 0)) return false;
    float *lx = &out.ax, *ly = &out.ay, *ox = &out.dx, *oy = &out.dy;   // the longer side, the other one
    if (ld > la) {
        std::swap(lx, ox);
        std::swap(ly, oy);
        std::swap(la, ld);
    }
    if (la < 0.5f) {
        *lx *= 0.5f / la;
        *ly *= 0.5f / la;
        la = 0.5f;
    }
    const float nx = -*ly / la, ny = *lx / la;
    const float across = *ox * nx + *oy * ny;
    if (std::fabs(across) < 0.5f) {
        const float open = std::copysign(0.5f, across) - across;
        *ox += nx * open;
        *oy += ny * open;
    }
    const float wide = std::fabs(out.ax * out.dy - out.ay * out.dx);
    if (!(wide > 0)) return false;
    out.energy = std::min(1.0f, area / wide);
    return true;
}

float reach_of(const Sprite& p) {
    return std::max(std::hypot(p.ax + p.dx, p.ay + p.dy), std::hypot(p.ax - p.dx, p.ay - p.dy));
}

/// Pixels per degree at the middle of the view.
float pixels_per_degree(const DomeView& v) {
    const Eye e = make_eye(v);
    return e.focal * kRad / (e.outside ? kOutsideDistance / v.camera.zoom : 1.0f);
}

/// The curve through the directions @p at(0..n), cut into the parts that show.
template <class At>
void add_curve(const Eye& e, const DomeView& v, int n, float segment, At at, std::vector<Stroke>& out) {
    const float margin = e.focal * segment * 1.5f + 8;   // for a segment that only crosses a corner
    auto near_view = [&](float x, float y) {
        return x > -margin && y > -margin && x < v.width + margin && y < v.height + margin;
    };
    Stroke stroke;
    auto end = [&] {
        if (stroke.points.size() > 1) out.push_back(std::move(stroke));
        stroke = {};
    };
    for (int i = 0; i <= n; ++i) {
        float e0, e1, d[3], x, y;
        at(i, e0, e1);
        direction(e0, e1, d);
        if (!project_point(e, d, x, y) || !near_view(x, y)) {
            end();
            continue;
        }
        const bool far_side = on_far_side(e, d);
        if (!stroke.points.empty() && far_side != stroke.far_side) {
            stroke.points.push_back({x, y});
            end();
        }
        stroke.far_side = far_side;
        stroke.points.push_back({x, y});
    }
    end();
}

void add_ring(const Eye& e, const DomeView& v, float e1, float segment, std::vector<Stroke>& out) {
    const int n = static_cast<int>(std::lround(2 * kPi / segment));
    add_curve(e, v, n, segment, [&](int i, float& a, float& b) { a = 2 * kPi * i / n; b = e1; }, out);
}

Camera kept(Camera c) {
    if (!std::isfinite(c.bearing) || !std::isfinite(c.pitch) || !std::isfinite(c.zoom)) return default_camera(c.look);
    c.bearing = std::remainder(c.bearing, 2 * kPi);
    c.pitch = std::clamp(c.pitch, (c.look == Look::Inside ? -20 : -10) * kRad, kHalfPi);
    c.zoom = std::clamp(c.zoom, camera_zoom_min(c.look), camera_zoom_max(c.look));
    return c;
}

uint32_t add_light(uint32_t pixel, const float light[3]) {
    uint32_t out = 0xFF000000u;
    for (int c = 0; c < 3; ++c) {
        const int shift = 16 - 8 * c;
        const uint32_t v = ((pixel >> shift) & 0xFF) + static_cast<uint32_t>(std::min(light[c], 1.0f) * 255 + 0.5f);
        out |= std::min(v, 255u) << shift;
    }
    return out;
}

} // namespace

Camera default_camera(Look look) {
    return look == Look::Inside ? Camera{look, 0, 35 * kRad, 1} : Camera{look, 0, 25 * kRad, 1};
}

float camera_zoom_min(Look look) { return look == Look::Inside ? 0.5f : 0.4f; }
float camera_zoom_max(Look look) { return look == Look::Inside ? 16.0f : 2.0f; }

bool project_dome(const DomeView& view, float e0, float e1, float& x, float& y) {
    if (!shown(e0, e1)) return false;
    float d[3];
    direction(e0, e1, d);
    return project_point(make_eye(view), d, x, y);
}

bool unproject_dome(const DomeView& view, float x, float y, float& e0, float& e1) {
    const Eye e = make_eye(view);
    if (!(e.focal > 0)) return false;
    float d[3];
    for (int i = 0; i < 3; ++i)
        d[i] = e.fwd[i] + e.right[i] * (x - e.cx) / e.focal - e.up[i] * (y - e.cy) / e.focal;
    if (e.outside) {   // the first hit of the ray and the unit sphere
        const float a = dot(d, d), b = dot(d, e.pos), c = dot(e.pos, e.pos) - 1;
        const float root = b * b - a * c;
        if (!(root >= 0)) return false;
        const float t = (-b - std::sqrt(root)) / a;
        for (int i = 0; i < 3; ++i) d[i] = e.pos[i] + d[i] * t;
    }
    e0 = std::atan2(-d[1], d[0]);
    e1 = std::asin(std::clamp(-d[2] / std::sqrt(dot(d, d)), -1.0f, 1.0f));
    return true;
}

Camera drag_camera(const DomeView& view, float dx, float dy) {
    Camera c = view.camera;
    const float degree = pixels_per_degree(view);
    if (!(degree > 0)) return c;
    const float turn = dx / degree * kRad, tilt = dy / degree * kRad;
    if (c.look == Look::Inside) {
        // Nearer the zenith the same turn moves the sky less.
        c.bearing -= turn / std::max(std::cos(c.pitch), 0.35f);
        c.pitch += tilt;
    } else {
        // The near side follows the pointer: it is nearer than the middle, so it moves more.
        const float near_side = 1 - c.zoom / kOutsideDistance;
        c.bearing += turn * near_side;
        c.pitch += tilt * near_side;
    }
    return kept(c);
}

Camera zoom_camera(const DomeView& view, int direction, float mx, float my) {
    DomeView v = view;
    v.camera.zoom = std::clamp(castlemist::ui::shell::image_zoom_step(view.camera.zoom, direction),
                               camera_zoom_min(view.camera.look), camera_zoom_max(view.camera.look));
    float e0, e1;
    // Turned until the direction that was under the pointer is there again. Close to
    // the zenith a bearing says little, so there the middle of the view stays instead.
    if (view.camera.look == Look::Inside && view.camera.pitch < 75 * kRad && unproject_dome(view, mx, my, e0, e1) &&
        std::fabs(e1) < 75 * kRad) {
        for (int i = 0; i < 6; ++i) {
            float a0, a1;
            unproject_dome(v, mx, my, a0, a1);
            v.camera.bearing += std::remainder(e0 - a0, 2 * kPi);
            v.camera.pitch += e1 - a1;
            v.camera = kept(v.camera);
        }
    }
    return kept(v.camera);
}

bool dome_compass_point(const DomeView& view, Compass c, float& x, float& y) {
    const Eye e = make_eye(view);
    float d[3];
    direction(compass_azimuth(c), 0, d);
    if (e.outside)
        for (float& f : d) f *= 1.08f;
    if (!project_point(e, d, x, y)) return false;
    if (!e.outside) y += kMargin / 2.0f;
    return x >= 0 && y >= 0 && x <= view.width && y <= view.height;
}

int dome_grid_step(const DomeView& view) {
    if (view.camera.look == Look::Outside) return 30;
    const float degree = pixels_per_degree(view);
    for (int step : {1, 5, 10})
        if (step * degree >= 100) return step;
    return 30;
}

std::vector<Stroke> dome_horizon(const DomeView& view) {
    std::vector<Stroke> out;
    add_ring(make_eye(view), view, 0, 2 * kRad, out);
    return out;
}

std::vector<Stroke> dome_grid(const DomeView& view, int step) {
    std::vector<Stroke> out;
    if (step <= 0) return out;
    const Eye e = make_eye(view);
    const float segment = std::min(step, 2) * kRad;
    for (int el = step; el < 90; el += step) add_ring(e, view, el * kRad, segment, out);
    for (int az = 0; az < 360; az += step) {
        // The fine lines stop short of the zenith, where they would run together.
        const int top = az % 30 == 0 ? 90 : 90 - 2 * step;
        const int n = static_cast<int>(std::lround(top * kRad / segment));
        add_curve(e, view, n, segment, [&](int i, float& a, float& b) { a = az * kRad; b = top * kRad * i / n; }, out);
    }
    return out;
}

void render_dome(const DomeView& view, const StarField& field, const Image* atlas, std::vector<uint32_t>& bgra) {
    const int W = view.width, H = view.height;
    if (W <= 0 || H <= 0) {
        bgra.clear();
        return;
    }
    const Eye eye = make_eye(view);
    bgra.assign(static_cast<size_t>(W) * H, kSkyPixel);
    if (!eye.outside) {
        // The camera never rolls, so the horizon is a level line.
        const float horizon = eye.cy + eye.focal * std::tan(std::min(view.camera.pitch, 89.9f * kRad));
        const int row = static_cast<int>(std::clamp(horizon, 0.0f, static_cast<float>(H)));
        std::fill(bgra.begin() + static_cast<std::ptrdiff_t>(row) * W, bgra.end(), kGroundPixel);
    }
    const bool sprites = atlas && atlas->ok();
    for (const Star& s : field.stars) {
        Sprite p;
        if (!place_star(eye, view.size, field.scale, s, p)) continue;
        const float ex = std::fabs(p.ax) + std::fabs(p.dx), ey = std::fabs(p.ay) + std::fabs(p.dy);
        if (p.x + ex < 0 || p.y + ey < 0 || p.x - ex >= W || p.y - ey >= H) continue;
        const int x0 = std::max(0, static_cast<int>(std::floor(p.x - ex)));
        const int x1 = std::min(W - 1, static_cast<int>(std::floor(p.x + ex)));
        const int y0 = std::max(0, static_cast<int>(std::floor(p.y - ey)));
        const int y1 = std::min(H - 1, static_cast<int>(std::floor(p.y + ey)));
        const float det = p.ax * p.dy - p.ay * p.dx;
        const float ia = p.dy / det, ib = -p.dx / det, ic = -p.ay / det, id = p.ax / det;
        const float small = std::min(std::hypot(p.ax, p.ay), std::hypot(p.dx, p.dy));
        const int n = small < 2 ? 4 : (small < 6 ? 2 : 1);   // subsamples per axis, as render_stars
        const float weight = p.energy / static_cast<float>(n * n);
        for (int j = y0; j <= y1; ++j) {
            for (int i = x0; i <= x1; ++i) {
                float sum[3] = {0, 0, 0};
                for (int sj = 0; sj < n; ++sj) {
                    for (int si = 0; si < n; ++si) {
                        const float qx = i + (si + 0.5f) / n - p.x, qy = j + (sj + 0.5f) / n - p.y;
                        const float a = qx * ia + qy * ib, b = qx * ic + qy * id;
                        if (std::fabs(a) > 1 || std::fabs(b) > 1) continue;
                        if (sprites) {
                            float t[3];
                            sample(*atlas, s.u0 + (s.u1 - s.u0) * (1 - a) / 2, s.v0 + (s.v1 - s.v0) * (1 + b) / 2, t);
                            for (int c = 0; c < 3; ++c) sum[c] += 2 * t[c] * t[c];
                        } else {
                            const float f = std::max(0.0f, 1 - (a * a + b * b));
                            for (float& c : sum) c += f;
                        }
                    }
                }
                if (sum[0] + sum[1] + sum[2] <= 0) continue;
                for (float& c : sum) c *= weight;
                uint32_t& px = bgra[static_cast<size_t>(j) * W + i];
                px = add_light(px, sum);
            }
        }
    }
}

float dome_star_reach(const DomeView& view, float scale, const Star& star) {
    Sprite p;
    return place_star(make_eye(view), view.size, scale, star, p) ? reach_of(p) : 0;
}

int hit_test_dome(const DomeView& view, const StarField& field, float mx, float my, float pick_px) {
    const Eye eye = make_eye(view);
    int best = -1;
    float best_d2 = 0;
    for (size_t i = 0; i < field.stars.size(); ++i) {
        Sprite p;
        if (!place_star(eye, view.size, field.scale, field.stars[i], p)) continue;
        const float reach = std::max(pick_px, reach_of(p));
        const float d2 = (p.x - mx) * (p.x - mx) + (p.y - my) * (p.y - my);
        if (d2 > reach * reach || (best >= 0 && d2 >= best_d2)) continue;
        best = static_cast<int>(i);
        best_d2 = d2;
    }
    return best;
}

} // namespace castlemist::ui::stars
