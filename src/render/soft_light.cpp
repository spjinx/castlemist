/// @file
/// @brief Following light through a posed model (castlemist/render/soft_light.h).
///
/// After an idea of upstream castlemist's src/render/path_trace.cpp (Ridwan Hidayatullah, MIT,
/// 334a7d7); the header says what is the same and what is not.

#include "castlemist/render/soft_light.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <thread>

#include "detail/ray_tree.h"

namespace castlemist::render::soft {
namespace {

constexpr float kPi = 3.14159265f;

float length(V3 a) { return std::sqrt(dot(a, a)); }
V3 unit(V3 a, V3 otherwise = {0, 0, 1}) {
    const float l = length(a);
    return l > 1e-20f && std::isfinite(l) ? a * (1.0f / l) : otherwise;
}
bool finite(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
float lum(const float* c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }
float smooth(float a, float b, float v) {
    v = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
    return v * v * (3 - 2 * v);
}

/// Our own shading's tone curve (kModel), there and back. The rest of the renderer has none.
float toned(float light) { return std::pow(1.0f - std::exp(-1.05f * std::max(light, 0.0f)), 1.0f / 2.2f); }
float untoned(float shown) { return -std::log(1.0f - std::min(std::pow(std::max(shown, 0.0f), 2.2f), 0.9995f)) / 1.05f; }

/// Calls @p row(y) for 0..count-1 on @p threads threads, behind the PC's other work. True when all were done.
template <class F>
bool in_rows(int count, int threads, const std::stop_token& stop, F&& row) {
    std::atomic<int> next{0}, done{0};
    {
        std::vector<std::jthread> crew;
        const int n = std::clamp(threads, 1, std::max(1, count));
        crew.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
            crew.emplace_back([&] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                for (int y; !stop.stop_requested() && (y = next.fetch_add(1)) < count;)
                    if (row(y)) done.fetch_add(1);
            });
    }
    return done.load() == count;
}

uint32_t mixed(uint32_t v) {
    v ^= v >> 16;
    v *= 0x7feb352dU;
    v ^= v >> 15;
    v *= 0x846ca68bU;
    return v ^ (v >> 16);
}

/// Random numbers (PCG), the same for the same seed.
class Chance {
public:
    explicit Chance(uint64_t seed) : state_(seed * 6364136223846793005ULL + 1442695040888963407ULL) { next(); }
    float next() {   // 0 <= x < 1
        const uint64_t s = state_;
        state_ = s * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint32_t x = static_cast<uint32_t>(((s >> 18) ^ s) >> 27), r = static_cast<uint32_t>(s >> 59);
        return static_cast<float>(((x >> r) | (x << ((32 - r) & 31))) >> 8) * (1.0f / 16777216.0f);
    }

private:
    uint64_t state_;
};

/// Steps that spread a pixel's samples evenly over eight dimensions (the R sequence), of 2^32.
const std::array<uint32_t, 8>& even_steps() {
    static const std::array<uint32_t, 8> steps = [] {
        double g = 1.5;
        for (int i = 0; i < 64; ++i) g = std::pow(1.0 + g, 1.0 / 9.0);
        std::array<uint32_t, 8> s{};
        double a = 1;
        for (uint32_t& v : s) v = static_cast<uint32_t>(4294967296.0 * (a /= g));
        return s;
    }();
    return steps;
}

void frame_of(V3 n, V3& a, V3& b) {
    const float s = std::copysign(1.0f, n.z), k = -1.0f / (s + n.z), m = n.x * n.y * k;
    a = {1 + s * n.x * n.x * k, s * m, -s * n.x};
    b = {m, s + n.y * n.y * k, -n.y};
}
V3 around(V3 n, float cosine, float turn) {
    V3 a, b;
    frame_of(n, a, b);
    const float s = std::sqrt(std::max(0.0f, 1 - cosine * cosine)), t = 2 * kPi * turn;
    return a * (s * std::cos(t)) + b * (s * std::sin(t)) + n * cosine;
}
/// A direction over a surface, as often as light from there counts.
V3 over(V3 n, float u, float v) { return around(n, std::sqrt(1 - u), v); }
V3 into(const Lamp& l, float u, float v) { return around(l.toward, 1 - u * (1 - std::cos(l.radius)), v); }
/// Smooth normals let directions point into the flat triangle: turned out again.
V3 out_of(V3 d, V3 side) {
    const float k = dot(d, side);
    return k < 0 ? d - side * (2 * k) : d;
}

float falling(const float (&light)[3][4], int c, V3 n) { return n.x * light[c][0] + n.y * light[c][1] + n.z * light[c][2] + light[c][3]; }
float shining(const float (&light)[3][4], int c, V3 d) {
    return 1.5f * (d.x * light[c][0] + d.y * light[c][1] + d.z * light[c][2]) + light[c][3];
}
float wrapped(float n_l) {
    const float w = std::max(0.0f, 0.5f * n_l + 0.5f);
    return w * w;
}

/// A material's look for light that is thrown back: its texture, small.
struct Skin {
    int w = 1, h = 1;
    std::vector<float> colour, glow;   // RGB

    static int wrap(float u, int n) {
        const float f = (u - std::floor(u)) * static_cast<float>(n);
        return f >= 0 && f < static_cast<float>(n) ? static_cast<int>(f) : 0;
    }
    size_t at(float u, float v) const { return (static_cast<size_t>(wrap(v, h)) * static_cast<size_t>(w) + static_cast<size_t>(wrap(u, w))) * 3; }

    void build(const Material& m, bool linear) {
        const Texture& t = m.texture;
        const auto real = [&](float c) { return linear ? std::pow(std::max(0.0f, c), 2.2f) : std::max(0.0f, c); };
        const auto store = [&](size_t i, const float* c) {   // c: as shown
            const float k = m.unlit ? 1.0f : m.glow ? 1.5f * smooth(0.3f, 0.8f, lum(c)) : 0.0f;
            for (int j = 0; j < 3; ++j) {
                glow[i + static_cast<size_t>(j)] = k * real(c[j]);
                colour[i + static_cast<size_t>(j)] = m.unlit ? 0.0f : std::min(1.0f, real(c[j]));
            }
        };
        if (!t.rgba || t.width < 1 || t.height < 1 || m.green) {
            colour.resize(3);
            glow.resize(3);
            float c[3];
            for (int j = 0; j < 3; ++j) c[j] = (t.rgba ? 1.0f : 0.6f) * m.tint[j];
            store(0, c);
            return;
        }
        const int by = std::max(1, (std::max(t.width, t.height) + 255) / 256);
        w = std::max(1, t.width / by);
        h = std::max(1, t.height / by);
        const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h) * 3;
        colour.resize(n);
        glow.resize(n);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float sum[4] = {};
                for (int j = y * by; j < std::min(t.height, (y + 1) * by); ++j)
                    for (int i = x * by; i < std::min(t.width, (x + 1) * by); ++i) {
                        const uint8_t* p = t.rgba + (static_cast<size_t>(j) * static_cast<size_t>(t.width) + static_cast<size_t>(i)) * 4;
                        const float a = m.kind == Material::Kind::Solid ? 1.0f : p[3] + 0.01f;
                        for (int c = 0; c < 3; ++c) sum[c] += a * p[c];
                        sum[3] += m.kind == Material::Kind::Added ? 255.0f : a;   // adds as much as it is there
                    }
                float c[3];
                for (int k = 0; k < 3; ++k) c[k] = sum[k] / (255.0f * std::max(sum[3], 1e-6f)) * m.tint[k];
                store((static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 3, c);
            }
    }
};

/// How much of what is behind it a material hides at one place, from its full texture.
float hides(const Material& m, float u, float v) {
    const Texture& t = m.texture;
    if (!t.rgba || t.width < 1 || t.height < 1) return m.tint[3];
    const size_t p = static_cast<size_t>(Skin::wrap(v, t.height)) * static_cast<size_t>(t.width) + static_cast<size_t>(Skin::wrap(u, t.width));
    return static_cast<float>(t.rgba[p * 4 + (m.green ? 1 : 3)]) * (1.0f / 255.0f) * m.tint[3];
}

struct Vertex {
    V3 n;
    float u, v;
};

/// What a ray met.
struct Touch {
    float distance = -1, b = 0, c = 0;
    uint32_t triangle = 0;
    float added[3] = {0, 0, 0};   ///< glows it went through on the way
    bool through_glow = false;
};

/// A place on the model, seen from one side.
struct Place {
    V3 at, n, side;   ///< `at`: lifted off the triangle; `side`: its flat normal
    float u = 0, v = 0;
    uint32_t material = 0;
};

/// What the rays of one pixel found, added up.
struct Pixel {
    float hits = 0, n[3] = {}, away = 0;
    float lost[3] = {}, thrown[3] = {}, key = 0, back = 0;   ///< sky that is hidden, light thrown back, light that arrives
    float lost2 = 0, thrown2 = 0, key2 = 0, back2 = 0;       ///< squares, for the noise
    float on_floor = 0, shadow = 0, shadow2 = 0;
};

} // namespace

struct SoftLight::Impl {
    std::shared_ptr<const Scene> scene;
    Setup setup;
    RayTree tree;
    std::vector<Vertex> vertices;
    std::vector<Skin> skins;
    std::vector<Pixel> pixels;
    std::vector<int> row_passes;
    std::vector<Lamp> lamps;      // all of them
    float reach = 1, skip = 0;    // the model's half size; how far off a surface a ray starts
    float least[3] = {}, least_even[3] = {};
    float floor_light = 0;
    V3 middle;
    mutable std::atomic<uint64_t> rays{0};
    // What shines, as the camera sees it: its colour, and how far away it is (0: do not ask).
    int seen_w = 0, seen_h = 0;
    std::vector<float> seen;       // RGB and the distance
    std::vector<float> mean_glow;  // a material: RGB, and whether it is known

    const Material& material(uint32_t i) const { return scene->materials[i]; }

    // ---- the camera ----

    /// Through a place of the frame, in parts of its width and height. @p start: where it begins.
    Ray ray_at(float x, float y, float& start) const {
        const Camera& c = scene->camera;
        const V3 d = c.ahead + c.right * ((2 * x - 1 - c.shift[0]) * c.scale[0]) + c.up * ((1 - 2 * y - c.shift[1]) * c.scale[1]);
        const float l = length(d);
        start = c.near_plane * l;
        return Ray(c.eye, d * (1 / l));
    }
    bool in_frame(V3 p, float& x, float& y) const {
        const Camera& c = scene->camera;
        const V3 d = p - c.eye;
        const float z = dot(d, c.ahead);
        if (z <= c.near_plane || z <= 0) return false;
        x = 0.5f * (dot(d, c.right) / (z * c.scale[0]) + c.shift[0] + 1);
        y = 0.5f * (1 - dot(d, c.up) / (z * c.scale[1]) - c.shift[1]);
        return x >= 0 && x < 1 && y >= 0 && y < 1;
    }

    // ---- rays ----

    void texture_at(const RayTree::Corners& k, float b, float c, float& u, float& v) const {
        const Vertex &p = vertices[k.v[0]], &q = vertices[k.v[1]], &r = vertices[k.v[2]];
        u = p.u + (q.u - p.u) * b + (r.u - p.u) * c;
        v = p.v + (q.v - p.v) * b + (r.v - p.v) * c;
    }

    /// The next surface; what is half see-through is there as often as it hides.
    bool meet(const Ray& ray, float start, Chance& luck, Touch& t) const {
        struct Glow {
            float distance, colour[3];
        } glows[6];
        int count = 0;
        float end = kFar;
        t = Touch{};
        tree.walk(ray, start, end, [&](uint32_t i, float d, float b, float c) {
            const RayTree::Corners& k = tree.corners[i];
            const Material& m = material(k.material);
            if (m.kind != Material::Kind::Solid) {
                float u, v;
                texture_at(k, b, c, u, v);
                if (m.kind == Material::Kind::Added) {
                    if (count < 6) {
                        const float* g = skins[k.material].glow.data() + skins[k.material].at(u, v);
                        glows[count++] = {d, {g[0], g[1], g[2]}};
                    }
                    return false;
                }
                const float a = hides(m, u, v);
                if (m.kind == Material::Kind::Cutout ? a < m.cutoff : luck.next() >= a) return false;
            }
            end = d;
            t.distance = d;
            t.b = b;
            t.c = c;
            t.triangle = i;
            return false;
        });
        for (int i = 0; i < count; ++i)
            if (glows[i].distance < end) {
                t.through_glow = true;
                for (int c = 0; c < 3; ++c) t.added[c] += glows[i].colour[c];
            }
        return t.distance >= 0;
    }

    /// How much of the light from far away in that direction arrives.
    float open_to(V3 from, V3 toward) const {
        const Ray ray(from, toward);
        float left = 1, end = kFar;
        tree.walk(ray, 0, end, [&](uint32_t i, float, float b, float c) {
            const RayTree::Corners& k = tree.corners[i];
            const Material& m = material(k.material);
            if (m.kind == Material::Kind::Added) return false;
            if (m.kind != Material::Kind::Solid) {
                float u, v;
                texture_at(k, b, c, u, v);
                const float a = hides(m, u, v);
                if (m.kind == Material::Kind::Cutout) {
                    if (a < m.cutoff) return false;
                } else {
                    left *= 1 - std::clamp(a, 0.0f, 1.0f);
                    return left < 0.004f;
                }
            }
            left = 0;
            return true;
        });
        return left < 0.004f ? 0.0f : left;
    }

    Place place(const Touch& t, V3 direction) const {
        const RayTree::Triangle& tri = tree.triangles[t.triangle];
        const RayTree::Corners& k = tree.corners[t.triangle];
        Place p;
        p.material = k.material;
        texture_at(k, t.b, t.c, p.u, p.v);
        const float a = 1 - t.b - t.c;
        p.side = unit(cross(tri.ab, tri.ac));
        if (dot(p.side, direction) > 0) p.side = -p.side;
        const V3 &n0 = vertices[k.v[0]].n, &n1 = vertices[k.v[1]].n, &n2 = vertices[k.v[2]].n;
        p.n = unit(n0 * a + n1 * t.b + n2 * t.c, p.side);
        const float turn = dot(p.n, p.side) < 0 ? -1.0f : 1.0f;
        p.n = p.n * turn;
        // On a coarse mesh light must not end at the edge of a triangle: start from the round shape
        // the normals mean (Hanika, "Hacking the shadow terminator").
        const V3 at = tri.a + tri.ab * t.b + tri.ac * t.c;
        const auto lift = [&](V3 corner, V3 n) {
            const V3 d = at - corner;
            return n * (-std::min(0.0f, dot(d, n * turn)) * turn);
        };
        const V3 up = lift(tri.a, n0) * a + lift(tri.a + tri.ab, n1) * t.b + lift(tri.a + tri.ac, n2) * t.c;
        const V3 foot = at + p.side * skip;
        p.at = foot;
        // Not through what lies close over it: a plate, or the next layer of cloth.
        if (const float far_up = dot(up, up); finite(up) && far_up > 0.01f * skip * skip) {
            float end = 1;
            bool free = true;
            tree.walk(Ray(foot, up), 0, end, [&](uint32_t, float, float, float) { return !(free = false); });
            if (free) p.at = foot + up;
        }
        return p;
    }

    void glow_of(const Place& p, float* g) const {
        if (seen_w > 0) {
            float x, y;
            if (in_frame(p.at, x, y)) {
                const float* s = seen.data() + (static_cast<size_t>(y * static_cast<float>(seen_h)) * static_cast<size_t>(seen_w) +
                                                static_cast<size_t>(x * static_cast<float>(seen_w))) * 4;
                if (s[3] > 0 && std::fabs(s[3] - length(p.at - scene->camera.eye)) < 0.01f * reach) {
                    std::copy_n(s, 3, g);
                    return;
                }
            }
            const float* m = mean_glow.data() + static_cast<size_t>(p.material) * 4;
            if (m[3] > 0) {
                std::copy_n(m, 3, g);
                return;
            }
        }
        const Skin& skin = skins[p.material];
        std::copy_n(skin.glow.data() + skin.at(p.u, p.v), 3, g);
    }

    /// The light that comes back from what a ray met.
    void follow(Touch t, V3 direction, Chance& luck, float* out, uint64_t& count) const {
        float weight[3] = {1, 1, 1};
        out[0] = out[1] = out[2] = 0;
        for (int bounce = 1;; ++bounce) {
            const Place p = place(t, direction);
            float g[3];
            glow_of(p, g);
            const float* c = skins[p.material].colour.data() + skins[p.material].at(p.u, p.v);
            for (int i = 0; i < 3; ++i) {
                out[i] += weight[i] * (g[i] + t.added[i]);
                weight[i] *= c[i];
            }
            if (std::max({weight[0], weight[1], weight[2]}) < 0.004f) break;

            if (!lamps.empty()) {   // one of the lamps, the strong ones more often
                float all = 0;
                for (const Lamp& l : lamps) all += lum(l.colour) * l.hard;
                float pick = luck.next() * all;
                size_t i = 0;
                while (i + 1 < lamps.size() && (pick -= lum(lamps[i].colour) * lamps[i].hard) >= 0) ++i;
                const Lamp& l = lamps[i];
                const float often = lum(l.colour) * l.hard / std::max(all, 1e-9f);
                const float u = luck.next(), v = luck.next();
                const V3 d = into(l, u, v);
                const float n_l = dot(p.n, d);
                if (often > 0 && n_l > 0 && dot(p.side, d) > 0) {
                    ++count;
                    const float k = l.hard * n_l * open_to(p.at, d) / often;
                    for (int j = 0; j < 3; ++j) out[j] += weight[j] * l.colour[j] * k;
                }
            }

            const float u = luck.next(), v = luck.next();
            const V3 d = out_of(over(p.n, u, v), p.side);
            ++count;
            if (!meet(Ray(p.at, d), 0, luck, t)) {
                for (int i = 0; i < 3; ++i) {
                    float sky = std::max(0.0f, shining(scene->sky, i, d)) + t.added[i];
                    for (const Lamp& l : lamps) sky += l.colour[i] * l.wrap * wrapped(dot(p.n, l.toward));
                    out[i] += weight[i] * sky;
                }
                break;
            }
            if (bounce >= setup.bounces) break;
            direction = d;
        }
        for (int i = 0; i < 3; ++i) out[i] = std::clamp(out[i], 0.0f, 8.0f);
    }

    /// How much of a group of lamps' light arrives, in parts of what the photo gives the place.
    float reaches(const std::vector<Lamp>& group, const Place& p, float u, float v, bool open, uint64_t& count) const {
        float all = 0, sum = 0;
        for (const Lamp& l : group) {
            const float n_l = dot(p.n, l.toward), k = lum(l.colour);
            const float hard = k * l.hard * std::max(n_l, 0.02f), wrap = k * l.wrap * wrapped(n_l);
            all += hard + wrap;
            if (open) sum += wrap;
            // Bumps of the texture can still be lit a little behind the edge.
            if (hard > 0 && n_l > -0.3f) {
                ++count;
                sum += hard * open_to(p.at, out_of(out_of(into(l, u, v), p.n), p.side));
            }
        }
        return all > 0 ? sum / all : 1.0f;
    }

    /// One more ray for a pixel.
    void one(int x, int y, int pass, Pixel& px, uint64_t& count) const {
        const uint32_t own = mixed(static_cast<uint32_t>(y) * static_cast<uint32_t>(setup.width) + static_cast<uint32_t>(x) + mixed(setup.seed));
        const auto even = [&](uint32_t dim) {
            const uint32_t f = mixed(own + dim * 0x9e3779b9U) + even_steps()[dim] * static_cast<uint32_t>(pass);
            return static_cast<float>(f >> 8) * (1.0f / 16777216.0f);
        };
        Chance luck((static_cast<uint64_t>(own) << 32) | mixed(static_cast<uint32_t>(pass) + 77));

        float start;
        const Ray ray = ray_at((static_cast<float>(x) + even(0)) / static_cast<float>(setup.width),
                               (static_cast<float>(y) + even(1)) / static_cast<float>(setup.height), start);
        Touch t;
        ++count;
        if (!meet(ray, start, luck, t)) {
            on_the_floor(ray, start, even(2), even(3), even(4), even(5), px, count);
            return;
        }
        const Place p = place(t, ray.to);
        px.hits += 1;
        px.n[0] += p.n.x;
        px.n[1] += p.n.y;
        px.n[2] += p.n.z;
        px.away += t.distance;

        const V3 d = out_of(over(p.n, even(2), even(3)), p.side);
        ++count;
        const bool open = !meet(Ray(p.at, d), 0, luck, t);
        float thrown[3] = {t.added[0], t.added[1], t.added[2]};
        if (!open) {
            float hidden[3];
            follow(t, d, luck, thrown, count);
            for (int i = 0; i < 3; ++i) {
                hidden[i] = shining(scene->sky, i, d);
                px.lost[i] += hidden[i];
            }
            px.lost2 += lum(hidden) * lum(hidden);
        }
        for (int i = 0; i < 3; ++i) px.thrown[i] += thrown[i];
        px.thrown2 += lum(thrown) * lum(thrown);

        const float key = reaches(scene->key, p, even(4), even(5), open, count);
        px.key += key;
        px.key2 += key * key;
        const float back = reaches(scene->back, p, even(6), even(7), open, count);
        px.back += back;
        px.back2 += back * back;
    }

    /// The model's shadow on a floor that is not there.
    void on_the_floor(const Ray& ray, float start, float u, float v, float u2, float v2, Pixel& px, uint64_t& count) const {
        const Scene& s = *scene;
        const float fall = dot(ray.to, s.floor_up);
        if (!s.floor || fall >= -1e-4f) return;
        const float d = dot(s.floor_at - ray.from, s.floor_up) / fall;
        if (d <= start) return;
        const V3 p = ray.from + ray.to * d + s.floor_up * skip;
        px.on_floor += 1;
        const V3 off = p - middle;
        if (dot(off, off) > 64 * reach * reach) return;
        float lost[3] = {};
        const V3 up = over(s.floor_up, u, v);
        ++count;
        const float open = open_to(p, up);
        for (int i = 0; i < 3; ++i) lost[i] = (1 - open) * std::max(0.0f, shining(s.sky, i, up));
        float sum = lum(lost);
        for (const Lamp& l : lamps) {
            const float n_l = dot(l.toward, s.floor_up);
            if (n_l <= 0.01f) continue;
            ++count;
            sum += lum(l.colour) * n_l * (l.hard + l.wrap) * (1 - open_to(p, out_of(into(l, u2, v2), s.floor_up)));
        }
        sum = std::min(1.0f, sum / floor_light);
        px.shadow += sum;
        px.shadow2 += sum * sum;
    }

    // ---- what glows ----

    void read_seen(const PhotoLayers& l, const std::stop_token& stop) {
        const size_t n = static_cast<size_t>(std::max(0, l.width)) * static_cast<size_t>(std::max(0, l.height)) * 3;
        if (n == 0 || l.frames < 1 || l.dark.size() != n) return;
        light_size(l.width, l.height, 512 * 512, seen_w, seen_h);
        seen.assign(static_cast<size_t>(seen_w) * static_cast<size_t>(seen_h) * 4, 0.0f);
        std::vector<uint32_t> what(static_cast<size_t>(seen_w) * static_cast<size_t>(seen_h), ~0u);
        const float k = 1.0f / (255.0f * static_cast<float>(l.frames));
        const bool all = in_rows(seen_h, setup.threads, stop, [&](int y) {
            const int y0 = y * l.height / seen_h, y1 = std::max(y0 + 1, (y + 1) * l.height / seen_h);
            for (int x = 0; x < seen_w; ++x) {
                const int x0 = x * l.width / seen_w, x1 = std::max(x0 + 1, (x + 1) * l.width / seen_w);
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(seen_w) + static_cast<size_t>(x);
                float c[3] = {};
                for (int j = y0; j < y1; ++j)
                    for (int m = x0; m < x1; ++m)
                        for (size_t q = 0; q < 3; ++q)
                            c[q] += static_cast<float>(l.dark[(static_cast<size_t>(j) * static_cast<size_t>(l.width) + static_cast<size_t>(m)) * 3 + q]);
                for (float& v : c) {
                    v = std::max(0.0f, v * k / static_cast<float>((y1 - y0) * (x1 - x0)) - 0.012f);   // not what rounding leaves
                    if (scene->tonemapped) v = untoned(v);
                }
                float start;
                const Ray ray = ray_at((static_cast<float>(x) + 0.5f) / static_cast<float>(seen_w),
                                       (static_cast<float>(y) + 0.5f) / static_cast<float>(seen_h), start);
                Chance luck(i);
                Touch t;
                if (!meet(ray, start, luck, t) || t.through_glow) continue;
                std::copy_n(c, 3, seen.data() + i * 4);
                seen[i * 4 + 3] = t.distance;
                what[i] = tree.corners[t.triangle].material;
            }
            return true;
        });
        if (!all) {
            seen_w = seen_h = 0;
            return;
        }
        mean_glow.assign(scene->materials.size() * 4, 0.0f);
        for (size_t i = 0; i < what.size(); ++i) {
            if (what[i] == ~0u) continue;
            float* m = mean_glow.data() + static_cast<size_t>(what[i]) * 4;
            for (size_t c = 0; c < 3; ++c) m[c] += seen[i * 4 + c];
            m[3] += 1;
        }
        for (size_t i = 0; i < mean_glow.size(); i += 4) {
            const float count = mean_glow[i + 3];
            for (size_t c = 0; c < 3; ++c) mean_glow[i + c] /= std::max(1.0f, count);
            mean_glow[i + 3] = count >= 64 ? 1.0f : 0.0f;   // else it was hardly seen
        }
    }

    // ---- the maps ----

    /// How well a place of the maps stands for one on the model: the same surface, facing the same way.
    static float alike(V3 n, V3 at, const float* guide, V3 other, float room) {
        const float facing = n.x * guide[0] + n.y * guide[1] + n.z * guide[2];
        if (facing <= 0) return 0;
        float w = facing * facing;
        w *= w;
        w *= w;
        w *= w;
        const float off = dot(n, other - at) / room;
        const float in = 1 - off * off;
        return in > 0 ? w * in * in : 0.0f;
    }
    /// The size of a light pixel at a distance.
    float footprint(float distance) const { return distance * 2 * scene->camera.scale[1] / static_cast<float>(setup.height); }
    std::vector<V3> points(const Maps& m, const std::stop_token& stop) const {
        std::vector<V3> at(static_cast<size_t>(m.width) * static_cast<size_t>(m.height));
        in_rows(m.height, setup.threads, stop, [&](int y) {
            for (int x = 0; x < m.width; ++x) {
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(m.width) + static_cast<size_t>(x);
                float start;
                const Ray r = ray_at((static_cast<float>(x) + 0.5f) / static_cast<float>(m.width),
                                     (static_cast<float>(y) + 0.5f) / static_cast<float>(m.height), start);
                at[i] = r.from + r.to * m.guide[i * Maps::kGuide + 3];
            }
            return true;
        });
        return at;
    }
    bool smooth_out(Maps& m, std::vector<float>& noise, const std::stop_token& stop) const;
};

namespace {
// The groups that are filtered each by its own noise: the first channel and how many.
constexpr int kGroups = 5;
constexpr int kFirst[kGroups] = {0, 3, 6, 7, 8}, kMany[kGroups] = {3, 3, 1, 1, 1};
float bright(const float* light, int g) { return kMany[g] == 3 ? lum(light + kFirst[g]) : light[kFirst[g]]; }
} // namespace

/// Takes the noise away and leaves the edges: five rounds of a 5x5 blur with wider and wider steps
/// ("à trous"), only over places on the same surface that differ by no more than their noise. The
/// more rays, the less noise, and the less it blurs.
bool SoftLight::Impl::smooth_out(Maps& m, std::vector<float>& noise, const std::stop_token& stop) const {
    const int w = m.width, h = m.height;
    const std::vector<V3> at = points(m, stop);
    std::vector<float> light(m.light.size()), next(noise.size()), calm(noise.size());
    static constexpr float kKernel[3] = {0.375f, 0.25f, 0.0625f};
    for (int round = 0; round < 5; ++round) {
        const int step = 1 << round;
        // Places are compared by the mean of the pixels around them: one that is far off by chance
        // would be like none of its neighbours, and stay.
        const bool ready = in_rows(h, setup.threads, stop, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                const float* guide = m.guide.data() + i * Maps::kGuide;
                float sum[kGroups] = {}, weight[kGroups] = {};
                for (int yy = std::max(0, y - 1); yy <= std::min(h - 1, y + 1); ++yy)
                    for (int xx = std::max(0, x - 1); xx <= std::min(w - 1, x + 1); ++xx) {
                        const size_t j = static_cast<size_t>(yy) * static_cast<size_t>(w) + static_cast<size_t>(xx);
                        const float* q = m.guide.data() + j * Maps::kGuide;
                        const bool same = guide[3] > 0 && q[3] > 0 && guide[0] * q[0] + guide[1] * q[1] + guide[2] * q[2] > 0.9f &&
                                          std::fabs(guide[3] - q[3]) < 4 * footprint(guide[3]);
                        for (int g = 0; g < kGroups; ++g) {
                            if (g == kGroups - 1 ? !(guide[4] > 0 && q[4] > 0) : !same) continue;
                            sum[g] += bright(m.light.data() + j * Maps::kChannels, g);
                            weight[g] += 1;
                        }
                    }
                for (int g = 0; g < kGroups; ++g) calm[i * kGroups + static_cast<size_t>(g)] = weight[g] > 0 ? sum[g] / weight[g] : 0.0f;
            }
            return true;
        });
        if (!ready) return false;
        const bool all = in_rows(h, setup.threads, stop, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                const float* own = m.light.data() + i * Maps::kChannels;
                const float* guide = m.guide.data() + i * Maps::kGuide;
                const bool model = guide[3] > 0, floor = guide[4] > 0;
                float *out = light.data() + i * Maps::kChannels, *out_noise = next.data() + i * kGroups;
                std::copy_n(own, Maps::kChannels, out);
                std::copy_n(noise.data() + i * kGroups, kGroups, out_noise);
                if (!model && !floor) continue;
                const V3 n{guide[0], guide[1], guide[2]};
                const float room = footprint(guide[3]) * (1.0f + static_cast<float>(step));
                float centre[kGroups], reach_of[kGroups], sum[Maps::kChannels] = {}, weight[kGroups] = {}, sum_noise[kGroups] = {};
                for (int g = 0; g < kGroups; ++g) {
                    centre[g] = calm[i * kGroups + static_cast<size_t>(g)];
                    reach_of[g] = 1.0f / (5.0f * noise[i * kGroups + static_cast<size_t>(g)] + 1e-7f);
                }
                for (int dy = -2; dy <= 2; ++dy) {
                    const int yy = y + dy * step;
                    if (yy < 0 || yy >= h) continue;
                    for (int dx = -2; dx <= 2; ++dx) {
                        const int xx = x + dx * step;
                        if (xx < 0 || xx >= w) continue;
                        const size_t j = static_cast<size_t>(yy) * static_cast<size_t>(w) + static_cast<size_t>(xx);
                        const float* q = m.guide.data() + j * Maps::kGuide;
                        const float k = kKernel[std::abs(dx)] * kKernel[std::abs(dy)];
                        const float same = i == j ? 1.0f : model && q[3] > 0 ? alike(n, at[i], q, at[j], room) : 0.0f;
                        const float* other = m.light.data() + j * Maps::kChannels;
                        for (int g = 0; g < kGroups; ++g) {
                            float a = k * (g == kGroups - 1 ? (floor ? q[4] : 0.0f) : model ? same : 0.0f);
                            if (a <= 0) continue;
                            const float off = calm[j * kGroups + static_cast<size_t>(g)] - centre[g];
                            const float in = 1 - off * off * reach_of[g];
                            if (in <= 0) continue;
                            a *= in * in;
                            weight[g] += a;
                            for (int c = kFirst[g]; c < kFirst[g] + kMany[g]; ++c) sum[c] += a * other[c];
                            sum_noise[g] += a * a * noise[j * kGroups + static_cast<size_t>(g)];
                        }
                    }
                }
                for (int g = 0; g < kGroups; ++g) {
                    if (weight[g] <= 0) continue;
                    for (int c = kFirst[g]; c < kFirst[g] + kMany[g]; ++c) out[c] = sum[c] / weight[g];
                    out_noise[g] = sum_noise[g] / (weight[g] * weight[g]);
                }
            }
            return true;
        });
        if (!all) return false;
        m.light.swap(light);
        noise.swap(next);
    }
    return true;
}

SoftLight::SoftLight() : impl_(std::make_unique<Impl>()) {}
SoftLight::~SoftLight() = default;

std::shared_ptr<SoftLight> SoftLight::make(std::shared_ptr<const Scene> scene, const PhotoLayers* seen, const Setup& setup,
                                           std::stop_token stop) {
    if (!scene || setup.width < 1 || setup.height < 1) return nullptr;
    std::shared_ptr<SoftLight> made(new SoftLight);
    Impl& im = *made->impl_;
    im.scene = scene;
    im.setup = setup;
    if (im.setup.threads < 1) im.setup.threads = soft_light_threads();
    im.setup.bounces = std::max(1, setup.bounces);

    V3 lo{kFar, kFar, kFar}, hi{-kFar, -kFar, -kFar};
    for (const Mesh& m : scene->meshes) {
        if (stop.stop_requested()) return nullptr;
        if (m.material >= scene->materials.size() || m.at.empty()) continue;
        const std::array<float, 16>& p = m.place;
        const V3 r0{p[0], p[1], p[2]}, r1{p[4], p[5], p[6]}, r2{p[8], p[9], p[10]}, r3{p[12], p[13], p[14]};
        const V3 c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
        const uint32_t base = static_cast<uint32_t>(im.vertices.size());
        std::vector<V3> at(m.at.size());
        im.vertices.reserve(im.vertices.size() + at.size());
        for (size_t i = 0; i < at.size(); ++i) {
            at[i] = r0 * m.at[i].x + r1 * m.at[i].y + r2 * m.at[i].z + r3;
            Vertex v{};
            if (i < m.normal.size()) v.n = unit(c0 * m.normal[i].x + c1 * m.normal[i].y + c2 * m.normal[i].z, {});
            if (i * 2 + 1 < m.uv.size() && std::isfinite(m.uv[i * 2]) && std::isfinite(m.uv[i * 2 + 1])) {
                v.u = m.uv[i * 2];
                v.v = m.uv[i * 2 + 1];
            }
            im.vertices.push_back(v);
        }
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            const uint32_t a = m.indices[i], b = m.indices[i + 1], c = m.indices[i + 2];
            if (a >= at.size() || b >= at.size() || c >= at.size()) continue;
            const RayTree::Triangle t{at[a], at[b] - at[a], at[c] - at[a]};
            if (!finite(t.a) || !finite(t.ab) || !finite(t.ac)) continue;
            const V3 flat = cross(t.ab, t.ac);
            if (!(dot(flat, flat) > 0)) continue;
            im.tree.triangles.push_back(t);
            im.tree.corners.push_back({{base + a, base + b, base + c}, m.material});
            for (const V3 q : {at[a], at[b], at[c]}) {
                lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
                hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
            }
        }
    }
    if (im.tree.triangles.empty()) return nullptr;
    im.middle = (lo + hi) * 0.5f;
    im.reach = std::max(1e-12f, 0.5f * length(hi - lo));
    im.skip = 4e-4f * im.reach;
    if (!im.tree.build(stop)) return nullptr;

    im.skins.resize(scene->materials.size());
    if (!im.skins.empty() && !in_rows(static_cast<int>(im.skins.size()), im.setup.threads, stop, [&](int i) {
            im.skins[static_cast<size_t>(i)].build(scene->materials[static_cast<size_t>(i)], scene->tonemapped);
            return true;
        }))
        return nullptr;

    im.lamps = scene->key;
    im.lamps.insert(im.lamps.end(), scene->back.begin(), scene->back.end());
    for (int c = 0; c < 3; ++c) {
        im.least[c] = std::max(1e-6f, 0.15f * std::fabs(scene->sky[c][3]));
        im.least_even[c] = std::max(1e-6f, 0.15f * std::fabs(scene->even[c][3]));
    }
    float sky[3];
    for (int c = 0; c < 3; ++c) sky[c] = std::max(0.0f, falling(scene->sky, c, scene->floor_up));
    im.floor_light = lum(sky);
    for (const Lamp& l : im.lamps) im.floor_light += lum(l.colour) * std::max(0.0f, dot(l.toward, scene->floor_up)) * (l.hard + l.wrap);
    im.floor_light = std::max(im.floor_light, 1e-6f);

    im.pixels.assign(static_cast<size_t>(setup.width) * static_cast<size_t>(setup.height), Pixel{});
    im.row_passes.assign(static_cast<size_t>(setup.height), 0);
    if (seen) im.read_seen(*seen, stop);
    if (stop.stop_requested()) return nullptr;
    return made;
}

bool SoftLight::add(int count, std::stop_token stop) {
    Impl& im = *impl_;
    const int goal = passes() + std::max(0, count);
    return in_rows(im.setup.height, im.setup.threads, stop, [&](int y) {
        uint64_t rays = 0;
        int& done = im.row_passes[static_cast<size_t>(y)];
        for (; done < goal && !stop.stop_requested(); ++done)
            for (int x = 0; x < im.setup.width; ++x)
                im.one(x, y, done, im.pixels[static_cast<size_t>(y) * static_cast<size_t>(im.setup.width) + static_cast<size_t>(x)], rays);
        im.rays.fetch_add(rays, std::memory_order_relaxed);
        return done >= goal;
    });
}

int SoftLight::passes() const { return *std::min_element(impl_->row_passes.begin(), impl_->row_passes.end()); }

Maps SoftLight::maps(bool filter, std::stop_token stop) const {
    const Impl& im = *impl_;
    const Scene& scene = *im.scene;
    Maps m;
    m.width = im.setup.width;
    m.height = im.setup.height;
    m.passes = passes();
    const size_t n = im.pixels.size();
    m.light.resize(n * Maps::kChannels);
    m.guide.resize(n * Maps::kGuide);
    // A group's spread: its mean, the mean of its squares.
    std::vector<float> squares(n * kGroups), noise(n * kGroups);
    if (!in_rows(m.height, im.setup.threads, stop, [&](int y) {
            for (int x = 0; x < m.width; ++x) {
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(m.width) + static_cast<size_t>(x);
                const Pixel& p = im.pixels[i];
                float *l = m.light.data() + i * Maps::kChannels, *g = m.guide.data() + i * Maps::kGuide, *s = squares.data() + i * kGroups;
                l[0] = l[1] = l[2] = l[6] = l[7] = 1;
                const float all = static_cast<float>(std::max(1, im.row_passes[static_cast<size_t>(y)]));
                g[4] = p.on_floor / all;
                if (p.on_floor > 0) {
                    l[8] = p.shadow / p.on_floor;
                    s[4] = p.shadow2 / p.on_floor;
                }
                if (p.hits <= 0) continue;
                const float k = 1.0f / p.hits;
                const V3 nn = unit({p.n[0], p.n[1], p.n[2]});
                g[0] = nn.x;
                g[1] = nn.y;
                g[2] = nn.z;
                g[3] = p.away * k;
                float sky[3], even[3];   // what falls there with nothing in the way
                for (int c = 0; c < 3; ++c) {
                    sky[c] = std::max(im.least[c], falling(scene.sky, c, nn));
                    even[c] = std::max(im.least_even[c], falling(scene.even, c, nn));
                    l[c] = 1 - p.lost[c] * k / sky[c];
                    l[3 + c] = p.thrown[c] * k / even[c];
                }
                l[6] = p.key * k;
                l[7] = p.back * k;
                s[0] = p.lost2 * k / (lum(sky) * lum(sky));
                s[1] = p.thrown2 * k / (lum(even) * lum(even));
                s[2] = p.key2 * k;
                s[3] = p.back2 * k;
            }
            return true;
        }))
        return {};
    if (!filter) return m;

    // The noise of a pixel: how far its rays differ, looked at over a few pixels because one alone
    // says little; with hardly any rays how far those pixels differ, too.
    if (!in_rows(m.height, im.setup.threads, stop, [&](int y) {
            for (int x = 0; x < m.width; ++x) {
                const size_t i = static_cast<size_t>(y) * static_cast<size_t>(m.width) + static_cast<size_t>(x);
                const float* g = m.guide.data() + i * Maps::kGuide;
                if (g[3] <= 0 && g[4] <= 0) continue;
                float mean[kGroups] = {}, square[kGroups] = {}, own[kGroups] = {}, count[kGroups] = {};
                for (int yy = std::max(0, y - 2); yy <= std::min(m.height - 1, y + 2); ++yy)
                    for (int xx = std::max(0, x - 2); xx <= std::min(m.width - 1, x + 2); ++xx) {
                        const size_t j = static_cast<size_t>(yy) * static_cast<size_t>(m.width) + static_cast<size_t>(xx);
                        const float* q = m.guide.data() + j * Maps::kGuide;
                        const float* l = m.light.data() + j * Maps::kChannels;
                        const bool same = g[3] > 0 && q[3] > 0 && g[0] * q[0] + g[1] * q[1] + g[2] * q[2] > 0.8f;
                        for (int k = 0; k < kGroups; ++k) {
                            if (k == kGroups - 1 ? !(g[4] > 0 && q[4] > 0) : !same) continue;
                            // The first group counts what is lost, its light is what is left.
                            const float v = k == 0 ? 1 - bright(l, 0) : bright(l, k), s = squares[j * kGroups + static_cast<size_t>(k)];
                            mean[k] += v;
                            square[k] += s;
                            own[k] += std::max(0.0f, s - v * v);
                            count[k] += 1;
                        }
                    }
                const float passes = static_cast<float>(std::max(1, im.row_passes[static_cast<size_t>(y)]));
                for (int k = 0; k < kGroups; ++k) {
                    if (count[k] <= 0) continue;
                    const float c = 1 / count[k], spread = std::max(0.0f, square[k] * c - mean[k] * c * mean[k] * c);
                    noise[i * kGroups + static_cast<size_t>(k)] = (passes < 4 ? spread : own[k] * c * passes / (passes - 1)) / passes;
                }
            }
            return true;
        }))
        return {};
    if (!im.smooth_out(m, noise, stop)) return {};
    return m;
}

float SoftLight::balance(const Maps& maps, const PhotoLayers& l) const {
    const size_t n = static_cast<size_t>(std::max(0, l.width)) * static_cast<size_t>(std::max(0, l.height)) * 3;
    if (n == 0 || l.full.size() != n || l.dark.size() != n || l.sky.size() != n || l.frames < 1 || maps.light.empty()) return 1;
    const float part = 1.0f / (255.0f * static_cast<float>(l.frames));
    double before = 0, after = 0;
    for (int y = 0; y < maps.height; y += 2)
        for (int x = 0; x < maps.width; x += 2) {
            const size_t i = static_cast<size_t>(y) * static_cast<size_t>(maps.width) + static_cast<size_t>(x);
            if (maps.guide[i * Maps::kGuide + 3] <= 0) continue;
            const float* light = maps.light.data() + i * Maps::kChannels;
            const size_t o = (static_cast<size_t>(y * l.height / maps.height) * static_cast<size_t>(l.width) + static_cast<size_t>(x * l.width / maps.width)) * 3;
            float was[3], now[3];
            for (size_t c = 0; c < 3; ++c) {
                const auto of = [&](const std::vector<uint16_t>& v) {
                    const float shown = static_cast<float>(v[o + c]) * part;
                    return impl_->scene->tonemapped ? untoned(shown) : shown;
                };
                const float dark = of(l.dark), sky = of(l.sky), full = of(l.full), back = l.back.empty() ? sky : of(l.back);
                was[c] = full - dark;
                now[c] = (sky - dark) * light[c] + ((l.even.empty() ? sky : of(l.even)) - dark) * light[3 + c] + (back - sky) * light[7] + (full - back) * light[6];
            }
            before += lum(was);
            after += lum(now);
        }
    return after > 0 ? static_cast<float>(std::clamp(before / after, 1.0, 1.35)) : 1.0f;
}

PhotoSums SoftLight::compose(const Maps& maps, PhotoLayers&& l, std::stop_token stop) const {
    const Impl& im = *impl_;
    const Scene& scene = *im.scene;
    PhotoSums out;
    const size_t n = static_cast<size_t>(std::max(0, l.width)) * static_cast<size_t>(std::max(0, l.height));
    const size_t cells = static_cast<size_t>(std::max(0, maps.width)) * static_cast<size_t>(std::max(0, maps.height));
    const auto whole = [&](const std::vector<uint16_t>& v) { return v.size() == n * 3; };
    if (n == 0 || l.frames < 1 || !whole(l.dark) || !whole(l.behind) || !whole(l.sky) || !whole(l.full) ||
        (!l.back.empty() && !whole(l.back)) || (!l.even.empty() && !whole(l.even)) || cells == 0 ||
        maps.light.size() != cells * Maps::kChannels || maps.guide.size() != cells * Maps::kGuide)
        return out;
    const std::vector<V3> at = im.points(maps, stop);
    const float most = 255.0f * static_cast<float>(l.frames), part = 1.0f / most;

    // The light at a place of the frame. Channels are taken from places on the same surface only.
    const auto look_up = [&](float x, float y, const V3* point, V3 normal, float room, float* light) {
        const float fx = x * static_cast<float>(maps.width) - 0.5f, fy = y * static_cast<float>(maps.height) - 0.5f;
        const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
        for (int wide = 0; wide < 3; ++wide) {   // the four around it, then sixteen, then anything of the model there
            float sum[Maps::kChannels] = {}, weight = 0;
            const int more = std::min(wide, 1);
            for (int yy = y0 - more; yy <= y0 + 1 + more; ++yy)
                for (int xx = x0 - more; xx <= x0 + 1 + more; ++xx) {
                    if (xx < 0 || yy < 0 || xx >= maps.width || yy >= maps.height) continue;
                    const size_t j = static_cast<size_t>(yy) * static_cast<size_t>(maps.width) + static_cast<size_t>(xx);
                    const float* g = maps.guide.data() + j * Maps::kGuide;
                    const float span = 1.0f + static_cast<float>(more);
                    float a = std::max(0.0f, 1 - std::fabs(static_cast<float>(xx) - fx) / span) *
                              std::max(0.0f, 1 - std::fabs(static_cast<float>(yy) - fy) / span);
                    if (point) {
                        if (g[3] <= 0) continue;
                        if (wide < 2) a *= Impl::alike(normal, *point, g, at[j], room);
                    } else {
                        a *= g[4];
                    }
                    if (a <= 0) continue;
                    weight += a;
                    const float* v = maps.light.data() + j * Maps::kChannels;
                    for (int c = 0; c < Maps::kChannels; ++c) sum[c] += a * v[c];
                }
            if (weight > 1e-4f) {
                for (int c = 0; c < Maps::kChannels; ++c) light[c] += sum[c] / weight;
                return true;
            }
        }
        return false;
    };

    const bool all = in_rows(l.height, im.setup.threads, stop, [&](int y) {
        static constexpr float kPlaces[4][2] = {{0.375f, 0.125f}, {0.875f, 0.375f}, {0.125f, 0.625f}, {0.625f, 0.875f}};
        for (int x = 0; x < l.width; ++x) {
            const size_t i = static_cast<size_t>(y) * static_cast<size_t>(l.width) + static_cast<size_t>(x), o = i * 3;
            float light[Maps::kChannels] = {}, floor[Maps::kChannels] = {};
            int on_model = 0, missed = 0;
            Chance luck(i + 0x51ULL);
            for (const float* p : kPlaces) {
                const float fx = (static_cast<float>(x) + p[0]) / static_cast<float>(l.width);
                const float fy = (static_cast<float>(y) + p[1]) / static_cast<float>(l.height);
                float start;
                const Ray ray = im.ray_at(fx, fy, start);
                Touch t;
                if (im.meet(ray, start, luck, t)) {
                    const Place place = im.place(t, ray.to);
                    const V3 point = ray.from + ray.to * t.distance;
                    if (look_up(fx, fy, &point, place.n, 2.5f * im.footprint(t.distance), light)) ++on_model;
                } else {
                    ++missed;
                    if (scene.floor) look_up(fx, fy, nullptr, {}, 0, floor);
                }
            }
            if (on_model == 0) {   // drawn there, but no ray met it: the light beside it
                const V3 any{};
                const float fx = (static_cast<float>(x) + 0.5f) / static_cast<float>(l.width);
                const float fy = (static_cast<float>(y) + 0.5f) / static_cast<float>(l.height);
                if (look_up(fx, fy, &any, any, 1, light)) {
                    on_model = 1;
                } else {
                    light[0] = light[1] = light[2] = light[6] = light[7] = 1;
                    on_model = 1;
                }
            }
            const float k = 1.0f / static_cast<float>(on_model);
            const float shadow = missed ? std::clamp(floor[8] / static_cast<float>(missed), 0.0f, 1.0f) : 0.0f;
            for (size_t c = 0; c < 3; ++c) {
                const auto of = [&](const std::vector<uint16_t>& v) {
                    const float shown = static_cast<float>(v[o + c]) * part;
                    return scene.tonemapped ? untoned(shown) : shown;
                };
                const float dark = of(l.dark), sky = of(l.sky), full = of(l.full);
                const float back = l.back.empty() ? sky : of(l.back), even = l.even.empty() ? sky : of(l.even);
                float v = dark + maps.gain * ((sky - dark) * std::max(0.0f, light[c] * k) + (even - dark) * std::max(0.0f, light[3 + c] * k) +
                          (back - sky) * (light[7] * k) + (full - back) * (light[6] * k));
                if (scene.tonemapped) v = toned(v);
                v = std::clamp(v, 0.0f, 1.0f) * most;
                const float bare = std::max(0.0f, static_cast<float>(l.behind[o + c]) - static_cast<float>(l.dark[o + c])) * (1 - shadow);
                const auto whole_number = [&](float f) { return static_cast<uint16_t>(std::clamp(f, 0.0f, most) + 0.5f); };
                l.full[o + c] = whole_number(l.clear ? v : v + bare);
                if (l.clear) l.behind[o + c] = whole_number(v + bare);
            }
        }
        return true;
    });
    if (!all) return out;
    out.width = l.width;
    out.height = l.height;
    out.frames = l.frames;
    out.clear = l.clear;
    out.black = std::move(l.full);
    if (l.clear) out.white = std::move(l.behind);
    l = {};
    return out;
}

SoftLight::Hit SoftLight::nearest(V3 from, V3 direction) const {
    Hit h;
    float end = kFar;
    impl_->tree.walk(Ray(from, direction), 0, end, [&](uint32_t i, float d, float, float) {
        end = d;
        h = {d, i};
        return false;
    });
    return h;
}
size_t SoftLight::triangles() const { return impl_->tree.triangles.size(); }
uint64_t SoftLight::rays() const { return impl_->rays.load(); }
const Scene& SoftLight::scene() const { return *impl_->scene; }
size_t SoftLight::bytes() const {
    const Impl& im = *impl_;
    const auto size = [](const auto& v) { return v.capacity() * sizeof(v[0]); };
    size_t n = size(im.tree.nodes) + size(im.tree.triangles) + size(im.tree.corners) + size(im.vertices) + size(im.pixels) + size(im.seen);
    for (const Skin& s : im.skins) n += size(s.colour) + size(s.glow);
    for (const Mesh& m : im.scene->meshes) n += size(m.at) + size(m.normal) + size(m.uv) + size(m.indices);
    return n;
}

int soft_light_threads() { return std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 2); }

void light_size(int width, int height, size_t pixels, int& w, int& h) {
    w = std::max(1, width);
    h = std::max(1, height);
    const double k = std::sqrt(static_cast<double>(std::max<size_t>(1, pixels)) / (static_cast<double>(w) * h));
    if (k >= 1) return;
    w = std::max(1, static_cast<int>(w * k));
    h = std::max(1, static_cast<int>(h * k));
}

} // namespace castlemist::render::soft
