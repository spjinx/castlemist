/// @file
/// @brief Soft light (castlemist/render/soft_light.h) by its numbers: the tree against trying every
///        triangle, light that is neither made nor lost, the same result with any number of threads
///        and after a stop, and a picture that stays as it was where nothing is in the way.

#include "test_framework.h"

#include "castlemist/render/soft_light.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <thread>

namespace r = castlemist::render;
namespace soft = castlemist::render::soft;
using soft::V3;

namespace {

/// A ball of @p rings x 2 @p rings squares, with smooth normals or flat ones.
soft::Mesh ball(V3 middle, float size, int rings, uint32_t material = 0, bool inside_out = false) {
    soft::Mesh m;
    m.material = material;
    const int turns = rings * 2;
    for (int i = 0; i <= rings; ++i)
        for (int j = 0; j <= turns; ++j) {
            const float a = 3.14159265f * static_cast<float>(i) / static_cast<float>(rings), b = 6.2831853f * static_cast<float>(j) / static_cast<float>(turns);
            const V3 n{std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b)};
            m.at.push_back({middle.x + size * n.x, middle.y + size * n.y, middle.z + size * n.z});
            m.normal.push_back(inside_out ? V3{-n.x, -n.y, -n.z} : n);
            m.uv.insert(m.uv.end(), {static_cast<float>(j) / static_cast<float>(turns), static_cast<float>(i) / static_cast<float>(rings)});
        }
    const auto at = [&](int i, int j) { return static_cast<uint32_t>(i * (turns + 1) + j); };
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < turns; ++j) m.indices.insert(m.indices.end(), {at(i, j), at(i + 1, j), at(i, j + 1), at(i, j + 1), at(i + 1, j), at(i + 1, j + 1)});
    return m;
}

/// A flat square across the view at @p z, facing the camera at the origin.
soft::Mesh sheet(float z, float half, uint32_t material = 0, float x = 0) {
    soft::Mesh m;
    m.material = material;
    m.at = {{x - half, -half, z}, {x + half, -half, z}, {x + half, half, z}, {x - half, half, z}};
    m.normal.assign(4, {0, 0, -1});
    m.uv = {0, 1, 1, 1, 1, 0, 0, 0};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

std::shared_ptr<soft::Scene> scene_of(std::vector<soft::Mesh> meshes, std::vector<soft::Material> materials, float sky = 1) {
    auto s = std::make_shared<soft::Scene>();
    s->meshes = std::move(meshes);
    s->materials = std::move(materials);
    for (int c = 0; c < 3; ++c) s->sky[c][3] = s->even[c][3] = sky;
    return s;
}
soft::Material plain(float grey) {
    soft::Material m;
    static const uint8_t white[4] = {255, 255, 255, 255};
    m.texture = {1, 1, white};
    m.tint[0] = m.tint[1] = m.tint[2] = grey;
    return m;
}
soft::SoftLight::Setup setup_of(int w, int h, int threads = 4, int bounces = 4) {
    soft::SoftLight::Setup s;
    s.width = w;
    s.height = h;
    s.threads = threads;
    s.bounces = bounces;
    return s;
}
/// The mean of a channel over a box of the maps.
float mean(const soft::Maps& m, int channel, int x0, int y0, int x1, int y1) {
    float sum = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) sum += m.light[static_cast<size_t>((y * m.width + x) * soft::Maps::kChannels + channel)];
    return sum / static_cast<float>((x1 - x0) * (y1 - y0));
}
r::PhotoLayers layers_of(int w, int h, bool clear, std::array<uint8_t, 6> v) {
    r::PhotoLayers l;
    l.width = w;
    l.height = h;
    l.frames = 4;
    l.clear = clear;
    std::vector<uint16_t>* const all[6] = {&l.dark, &l.behind, &l.sky, &l.even, &l.back, &l.full};
    for (size_t i = 0; i < 6; ++i) all[i]->assign(static_cast<size_t>(w * h * 3), static_cast<uint16_t>(v[i] * 4));
    return l;
}

/// One triangle, both sides, in double.
bool cut(const V3& a, const V3& b, const V3& c, V3 from, V3 to, double& t) {
    const double e1[3] = {double(b.x) - a.x, double(b.y) - a.y, double(b.z) - a.z}, e2[3] = {double(c.x) - a.x, double(c.y) - a.y, double(c.z) - a.z};
    const double d[3] = {to.x, to.y, to.z}, s[3] = {double(from.x) - a.x, double(from.y) - a.y, double(from.z) - a.z};
    const auto cross = [](const double* p, const double* q, double* o) {
        o[0] = p[1] * q[2] - p[2] * q[1];
        o[1] = p[2] * q[0] - p[0] * q[2];
        o[2] = p[0] * q[1] - p[1] * q[0];
    };
    const auto dot = [](const double* p, const double* q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
    double p[3], q[3];
    cross(d, e2, p);
    const double det = dot(e1, p);
    if (std::fabs(det) < 1e-18) return false;
    cross(s, e1, q);
    const double u = dot(s, p) / det, v = dot(d, q) / det;
    t = dot(e2, q) / det;
    return u >= 0 && v >= 0 && u + v <= 1 && t > 0;
}

} // namespace

CM_TEST(soft_light, tree_finds_what_trying_every_triangle_finds) {
    std::mt19937 dice(7);
    std::uniform_real_distribution<float> at(-1, 1);
    // A cloud of odd triangles, long thin ones among them, and many in one place, which no split parts.
    soft::Mesh m;
    const auto add = [&](V3 a, V3 b, V3 c) {
        const uint32_t i = static_cast<uint32_t>(m.at.size());
        m.at.insert(m.at.end(), {a, b, c});
        m.indices.insert(m.indices.end(), {i, i + 1, i + 2});
    };
    for (int i = 0; i < 1500; ++i) {
        const V3 p{at(dice), at(dice), at(dice)};
        const float k = i % 50 == 0 ? 1.5f : 0.08f;
        add(p, {p.x + k * at(dice), p.y + k * at(dice), p.z + k * at(dice)}, {p.x + k * at(dice), p.y + 0.02f * at(dice), p.z + k * at(dice)});
    }
    for (int i = 0; i < 300; ++i) add({0.5f, 0.5f, 0.5f}, {0.6f, 0.5f, 0.5f}, {0.5f, 0.6f, 0.52f});
    auto scene = scene_of({m}, {plain(1)});
    auto light = soft::SoftLight::make(scene, nullptr, setup_of(4, 4));
    CHECK(light != nullptr);
    if (!light) return;
    CHECK_EQ(light->triangles(), size_t(1800));

    int wrong = 0, found = 0;
    for (int i = 0; i < 4000; ++i) {
        const V3 from{2 * at(dice), 2 * at(dice), 2 * at(dice)};
        V3 to{at(dice) - from.x, at(dice) - from.y, at(dice) - from.z};
        if (i % 10 == 0) to = {0, 0, from.z > 0 ? -1.0f : 1.0f};   // along an axis
        const float l = std::sqrt(to.x * to.x + to.y * to.y + to.z * to.z);
        to = {to.x / l, to.y / l, to.z / l};
        double best = -1;
        for (size_t t = 0; t + 2 < m.at.size(); t += 3) {
            double d;
            if (cut(m.at[t], m.at[t + 1], m.at[t + 2], from, to, d) && (best < 0 || d < best)) best = d;
        }
        const float got = light->nearest(from, to).distance;
        if (best >= 0) ++found;
        if ((best < 0) != (got < 0) || (best >= 0 && std::fabs(best - got) > 1e-4)) ++wrong;
    }
    std::printf("  %d of 4000 rays met something, %d not as expected\n", found, wrong);
    CHECK(found > 1000);
    CHECK(wrong <= 2);   // a ray along an edge may round to the other side
}

CM_TEST(soft_light, leaves_an_open_surface_as_it_was) {
    auto scene = scene_of({sheet(3, 1)}, {plain(0.5f)});
    scene->key = {{{0, 0, -1}, {1, 1, 1}, 0.2f, 1, 0}};
    scene->back = {{{0.3f, 0.3f, -0.9f}, {1, 1, 1}, 0.2f, 1, 0}};
    scene->camera.scale[0] = scene->camera.scale[1] = 0.3f;
    auto light = soft::SoftLight::make(scene, nullptr, setup_of(32, 32));
    CHECK(light && light->add(3));
    if (!light) return;
    const soft::Maps m = light->maps();
    CHECK_EQ(m.passes, 3);
    int off = 0;
    for (int i = 0; i < 32 * 32; ++i) {
        const float* l = m.light.data() + i * soft::Maps::kChannels;
        for (const int c : {0, 1, 2, 6, 7})
            if (std::fabs(l[c] - 1) > 1e-5f) ++off;
        for (const int c : {3, 4, 5, 8})
            if (l[c] != 0) ++off;
    }
    CHECK_EQ(off, 0);   // no noise at all, from the first ray on

    // And so the picture is the photo's own, to the last bit, whatever its size.
    for (const bool clear : {false, true}) {
        r::PhotoLayers l = layers_of(50, 40, clear, {10, 30, 60, 90, 80, 200});
        const r::PhotoSums s = light->compose(m, std::move(l));
        CHECK_EQ(s.width, 50);
        CHECK_EQ(s.frames, 4);
        CHECK(!s.black.empty() && std::all_of(s.black.begin(), s.black.end(), [&](uint16_t v) { return v == (clear ? 800 : 880); }));
        CHECK(!clear || std::all_of(s.white.begin(), s.white.end(), [](uint16_t v) { return v == 880; }));
    }
    // What the corners took is given back to all of the picture, so it stays as bright: up to a third.
    r::PhotoLayers same = layers_of(50, 40, false, {10, 30, 60, 90, 80, 200});
    CHECK(std::fabs(light->balance(m, same) - 1) < 1e-4f);
    for (const auto& [part, gain] : {std::pair{0.9f, 1 / 0.9f}, std::pair{0.2f, 1.35f}}) {
        soft::Maps dim = m;
        for (float& v : dim.light) v *= part;
        dim.gain = light->balance(dim, same);
        CHECK(std::fabs(dim.gain - gain) < 1e-3f);
        const r::PhotoSums s = light->compose(dim, r::PhotoLayers(same));
        CHECK(part < 0.5f || std::all_of(s.black.begin(), s.black.end(), [](uint16_t v) { return v >= 879 && v <= 881; }));
    }
    scene->tonemapped = true;   // through the tone curve and back
    const r::PhotoSums s = light->compose(m, layers_of(50, 40, true, {10, 30, 60, 90, 80, 200}));
    CHECK(!s.black.empty() && std::all_of(s.black.begin(), s.black.end(), [](uint16_t v) { return v >= 799 && v <= 801; }));
    CHECK(light->compose(m, r::PhotoLayers{}).black.empty());
}

CM_TEST(soft_light, makes_and_loses_no_light) {
    // White things under an even white sky cannot be told from the sky: what a corner loses of the
    // sky it gets back from the walls. With enough bounces, and any shape.
    auto scene = scene_of({ball({0, 0, 4}, 1, 24), ball({0.9f, 0.3f, 3.2f}, 0.5f, 16), sheet(5.2f, 3)}, {plain(1)});
    scene->camera.scale[0] = scene->camera.scale[1] = 0.45f;
    auto light = soft::SoftLight::make(scene, nullptr, setup_of(48, 48, 6, 400));
    CHECK(light && light->add(64));
    if (!light) return;
    const soft::Maps m = light->maps(false);
    const float sky = mean(m, 0, 0, 0, 48, 48), thrown = mean(m, 3, 0, 0, 48, 48);
    std::printf("  sky %.4f + thrown back %.4f = %.4f\n", sky, thrown, sky + thrown);
    CHECK(sky < 0.95f);
    CHECK(std::fabs(sky + thrown - 1) < 0.01f);
    // The filter does not make or lose any either.
    const soft::Maps f = light->maps(true);
    CHECK(std::fabs(mean(f, 0, 0, 0, 48, 48) - sky) < 0.01f);
    CHECK(std::fabs(mean(f, 3, 0, 0, 48, 48) - thrown) < 0.01f);

    // A grey one gives back less, never more.
    scene->materials[0] = plain(0.5f);
    auto grey = soft::SoftLight::make(scene, nullptr, setup_of(48, 48, 6, 400));
    CHECK(grey && grey->add(16));
    if (!grey) return;
    const float less = mean(grey->maps(false), 3, 0, 0, 48, 48);
    CHECK(less > 0.2f * thrown && less < 0.6f * thrown);
}

CM_TEST(soft_light, fits_the_angle_a_wall_takes_from_the_sky) {
    // A floor that is long and wide, and a high wall along it: at the wall's foot half of the sky is gone.
    soft::Mesh floor, wall;
    floor.at = {{-50, -1, 2}, {50, -1, 2}, {50, -1, 102}, {-50, -1, 102}};
    wall.at = {{-50, -1, 102}, {50, -1, 102}, {50, 99, 102}, {-50, 99, 102}};
    floor.indices = wall.indices = {0, 1, 2, 0, 2, 3};
    auto scene = scene_of({floor, wall}, {plain(0)});
    // Straight down onto the floor, a fifth of the wall's height away from its foot.
    scene->camera.eye = {0, 9, 82};
    scene->camera.ahead = {0, -1, 0};
    scene->camera.up = {0, 0, 1};
    scene->camera.scale[0] = scene->camera.scale[1] = 0.05f;
    auto light = soft::SoftLight::make(scene, nullptr, setup_of(24, 24, 6));
    CHECK(light && light->add(256));
    if (!light) return;
    // An endless wall 5 times as high as it is far: it hides (1 - cos(atan(5))) / 2 of the light. This
    // one ends 50 to each side, so it hides a little less.
    const float hidden = 1 - mean(light->maps(false), 0, 0, 0, 24, 24);
    std::printf("  the wall hides %.4f of the sky\n", hidden);
    CHECK(hidden > 0.35f && hidden < 0.4f);
}

CM_TEST(soft_light, is_the_same_with_any_threads_and_after_a_stop) {
    auto scene = scene_of({ball({0, 0, 4}, 1, 24), ball({0.9f, 0.3f, 3.2f}, 0.5f, 16), sheet(5.2f, 3)}, {plain(0.7f)});
    scene->key = {{{0.4f, 0.7f, -0.6f}, {1, 0.9f, 0.8f}, 0.2f, 0.9f, 0.1f}};
    scene->camera.scale[0] = scene->camera.scale[1] = 0.45f;
    std::vector<float> first;
    for (const int threads : {1, 3, 30}) {
        auto light = soft::SoftLight::make(scene, nullptr, setup_of(64, 48, threads));
        CHECK(light && light->add(6));
        if (!light) return;
        const soft::Maps m = light->maps();
        if (first.empty()) first = m.light;
        CHECK(m.light == first);
    }
    // Stopped again and again, in the middle of its rows.
    auto light = soft::SoftLight::make(scene, nullptr, setup_of(64, 48, 5));
    int stops = 0;
    for (int i = 0; light && light->passes() < 6 && i < 5000; ++i) {
        std::stop_source stop;
        std::jthread soon([&] {
            std::this_thread::sleep_for(std::chrono::microseconds(300 + 100 * (i % 40)));
            stop.request_stop();
        });
        if (!light->add(6 - light->passes(), stop.get_token())) ++stops;
    }
    std::printf("  stopped %d times\n", stops);
    CHECK(light && light->passes() == 6 && stops > 0);
    CHECK(light && light->maps().light == first);

    std::stop_source gone;
    gone.request_stop();
    CHECK(soft::SoftLight::make(scene, nullptr, setup_of(64, 48), gone.get_token()) == nullptr);
    CHECK(light && light->maps(true, gone.get_token()).light.empty());
    CHECK(soft::SoftLight::make(scene_of({}, {}), nullptr, setup_of(64, 48)) == nullptr);
}

CM_TEST(soft_light, shadows_go_through_cut_outs_and_thin_cloth) {
    // A lamp behind the camera, and a small sheet between it and the wall. Its shadow by what it is.
    static const uint8_t clear_texel[4] = {255, 255, 255, 0}, half_texel[4] = {255, 255, 255, 128};
    const auto lit = [&](soft::Material::Kind kind, const uint8_t* texel) {
        soft::Material sheet_of = plain(1);
        sheet_of.kind = kind;
        if (texel) sheet_of.texture = {1, 1, texel};
        auto scene = scene_of({sheet(5, 4), sheet(4, 0.5f, 1, 1.0f)}, {plain(0.5f), sheet_of});
        const float k = std::sqrt(0.5f);
        scene->key = {{{k, 0, -k}, {1, 1, 1}, 0.02f, 1, 0}};   // the sheet at x = 1 shades x = 0
        scene->camera.scale[0] = scene->camera.scale[1] = 0.02f;
        auto light = soft::SoftLight::make(scene, nullptr, setup_of(16, 16));
        if (!light || !light->add(16)) return -1.0f;
        return mean(light->maps(false), 6, 0, 0, 16, 16);
    };
    using Kind = soft::Material::Kind;
    CHECK_EQ(lit(Kind::Solid, nullptr), 0.0f);
    CHECK_EQ(lit(Kind::Cutout, nullptr), 0.0f);
    CHECK_EQ(lit(Kind::Cutout, clear_texel), 1.0f);
    CHECK(std::fabs(lit(Kind::SeeThrough, half_texel) - 0.498f) < 0.01f);
    CHECK_EQ(lit(Kind::Added, nullptr), 1.0f);
}

CM_TEST(soft_light, glowing_parts_light_what_is_beside_them) {
    // A red sheet that shines, square to a grey wall.
    soft::Mesh shining = sheet(0, 0.8f, 1);
    shining.place = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 0, -0.6f, 0, 4.1f, 1};   // turned to stand on the wall
    soft::Material glow = plain(1);
    glow.unlit = true;
    glow.tint[1] = glow.tint[2] = 0;
    auto scene = scene_of({sheet(5, 3), shining}, {plain(0.5f), glow}, 0.5f);
    scene->camera.scale[0] = scene->camera.scale[1] = 0.1f;
    auto light = soft::SoftLight::make(scene, nullptr, setup_of(32, 32));
    CHECK(light && light->add(32));
    if (!light) return;
    const soft::Maps m = light->maps();
    const float red = mean(m, 3, 0, 0, 32, 32), green = mean(m, 4, 0, 0, 32, 32);
    std::printf("  red %.3f, green %.3f\n", red, green);
    CHECK(red > 0.1f);
    CHECK(green < 0.05f * red);

    // Where the photo shows that it does not shine, it does not.
    r::PhotoLayers dark = layers_of(64, 64, false, {0, 0, 0, 0, 0, 0});
    scene->camera.eye = {3, 0, 1};   // sees the sheet's side
    scene->camera.ahead = {-0.7071068f, 0, 0.7071068f};
    scene->camera.right = {0.7071068f, 0, 0.7071068f};
    scene->camera.scale[0] = scene->camera.scale[1] = 0.6f;
    auto off = soft::SoftLight::make(scene, &dark, setup_of(32, 32));
    auto on = soft::SoftLight::make(scene, nullptr, setup_of(32, 32));
    CHECK(off && off->add(8) && on && on->add(8));
    if (!off || !on) return;
    const auto redder = [](const soft::Maps& a) { return mean(a, 3, 0, 0, 32, 32) - mean(a, 4, 0, 0, 32, 32); };
    CHECK(redder(on->maps(false)) > 0.03f);
    CHECK(std::fabs(redder(off->maps(false))) < 0.001f);
}

CM_TEST(soft_light, floor_takes_the_shadow_only) {
    auto scene = scene_of({ball({0, 0, 6}, 1, 24)}, {plain(0.5f)});
    scene->floor = true;
    scene->floor_at = {0, -1, 0};
    scene->key = {{{0, 0.8f, 0.6f}, {1, 1, 1}, 0.2f, 1, 0}};   // the shadow falls towards the camera
    scene->camera.eye = {0, 2.5f, 0};
    scene->camera.ahead = {0, -0.4472136f, 0.8944272f};
    scene->camera.up = {0, 0.8944272f, 0.4472136f};
    scene->camera.scale[0] = scene->camera.scale[1] = 0.5f;
    auto light = soft::SoftLight::make(scene, nullptr, setup_of(64, 64));
    CHECK(light && light->add(32));
    if (!light) return;
    const soft::Maps m = light->maps();
    const float under = mean(m, 8, 30, 42, 34, 44), away = mean(m, 8, 0, 0, 6, 6);
    std::printf("  shadow under it %.3f, far away %.3f\n", under, away);
    CHECK(under > 0.4f && under <= 1.0f);
    CHECK(away < 0.1f);
    // On a clear background the shadow is black that covers a part.
    r::PhotoLayers l = layers_of(64, 64, true, {0, 255, 0, 0, 0, 0});
    const r::PhotoPixels p = r::resolve_photo(light->compose(m, std::move(l)));
    CHECK_EQ(p.width, 64);
    if (p.rgba.empty()) return;
    const uint8_t* dark = p.rgba.data() + (43 * 64 + 32) * 4;
    CHECK(dark[3] > 90 && dark[0] == 0);
    CHECK(p.rgba[3] < 30);
}

CM_TEST(soft_light, filter_takes_noise_and_leaves_edges) {
    auto scene = scene_of({ball({0, 0, 4}, 1, 32), ball({0.9f, 0.3f, 3.2f}, 0.5f, 24), sheet(5.2f, 3)}, {plain(0.6f)});
    scene->key = {{{0.5f, 0.3f, -0.81f}, {1, 1, 1}, 0.2f, 1, 0}};
    scene->camera.scale[0] = scene->camera.scale[1] = 0.45f;
    const auto off = [](const soft::Maps& a, const soft::Maps& b, int channel) {
        double sum = 0;
        size_t n = 0;
        for (size_t i = static_cast<size_t>(channel); i < a.light.size(); i += soft::Maps::kChannels, ++n) {
            const double d = double(a.light[i]) - b.light[i];
            sum += d * d;
        }
        return std::sqrt(sum / static_cast<double>(n));
    };
    auto truth = soft::SoftLight::make(scene, nullptr, setup_of(96, 96, 8));
    auto quick = soft::SoftLight::make(scene, nullptr, setup_of(96, 96, 8));
    CHECK(truth && quick && truth->add(1024));
    if (!truth || !quick) return;
    const soft::Maps right = truth->maps(false);
    double last[2] = {9, 9};
    for (const int passes : {2, 8, 32}) {
        CHECK(quick->add(passes - quick->passes()));
        const soft::Maps raw = quick->maps(false), filtered = quick->maps(true);
        const int channels[2] = {0, 6};
        for (int k = 0; k < 2; ++k) {
            const double before = off(raw, right, channels[k]), after = off(filtered, right, channels[k]);
            std::printf("  %2d passes, %s: %.4f, filtered %.4f\n", passes, k ? "key" : "sky", before, after);
            CHECK(after < (passes < 32 ? 0.75 : 0.95) * before);   // with many rays there is less to take away
            CHECK(after < last[k]);
            last[k] = after;
        }
    }
    CHECK(last[0] < 0.03 && last[1] < 0.05);
}

CM_TEST(soft_light, big_model_time_and_memory) {
    auto scene = scene_of({ball({0, 0, 4}, 1, 500), ball({0.9f, 0.3f, 3.2f}, 0.5f, 100)}, {plain(0.6f)});   // a million triangles
    scene->camera.scale[0] = scene->camera.scale[1] = 0.45f;
    const auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const double t0 = now();
    auto light = soft::SoftLight::make(scene, nullptr, setup_of(256, 256, 0));
    const double t1 = now();
    CHECK(light && light->add(2));
    if (!light) return;
    const double t2 = now();
    std::printf("  %zu triangles, %.0f MB, tree %.2f s, %.1f million rays a second\n", light->triangles(), static_cast<double>(light->bytes()) / 1048576.0,
                t1 - t0, static_cast<double>(light->rays()) / 1e6 / (t2 - t1));
    CHECK(light->triangles() > 1000000);
    CHECK(light->bytes() < 260ull * 1048576ull);
}

CM_TEST(soft_light, works_at_no_more_than_the_pictures_size) {
    int w = 0, h = 0;
    soft::light_size(3840, 2160, 1000000, w, h);
    CHECK(w * h <= 1000000 && w * h > 990000);
    CHECK(std::fabs(double(w) / h - 16.0 / 9.0) < 0.01);
    soft::light_size(200, 150, 1000000, w, h);
    CHECK(w == 200 && h == 150);
    CHECK(soft::soft_light_threads() >= 1);
}
