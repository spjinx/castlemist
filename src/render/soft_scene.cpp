/// @file
/// @brief What the current view shows, handed over to soft light (castlemist/render/soft_light.h).

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <utility>

#include "castlemist/render/soft_light.h"

#include "detail/effect_alpha.h"
#include "detail/state.h"

namespace castlemist::render::soft {
namespace {

/// The textures of a scene. Copies: the model's owner may dye it again while light is followed.
class Pictures {
public:
    /// @p sharp: its alpha is asked at a place, so all of it; else only its colours count.
    Texture take(const ModelPreview& model, int index, bool sharp) {
        const ModelTextureCPU& t = model.textures[static_cast<size_t>(index)];
        if (t.width < 1 || t.height < 1 || t.rgba.size() < static_cast<size_t>(t.width) * static_cast<size_t>(t.height) * 4) return {};
        for (const auto& m : made_)
            if (m.index == index && m.sharp == sharp && m.from == &model) return m.texture;
        auto& own = kept_.emplace_back();
        Texture out{t.width, t.height, nullptr};
        const int by = sharp ? 1 : std::max(1, (std::max(t.width, t.height) + 255) / 256);
        if (by == 1) {
            own.assign(t.rgba.begin(), t.rgba.begin() + static_cast<std::ptrdiff_t>(t.width) * t.height * 4);
        } else {   // the mean of up to 4 x 4 places of every block
            out.width = std::max(1, t.width / by);
            out.height = std::max(1, t.height / by);
            own.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4);
            const int step = std::max(1, by / 4);
            for (int y = 0; y < out.height; ++y)
                for (int x = 0; x < out.width; ++x) {
                    uint32_t sum[4] = {}, n = 0;
                    for (int j = y * by; j < std::min(t.height, (y + 1) * by); j += step)
                        for (int i = x * by; i < std::min(t.width, (x + 1) * by); i += step, ++n)
                            for (int c = 0; c < 4; ++c)
                                sum[c] += t.rgba[(static_cast<size_t>(j) * static_cast<size_t>(t.width) + static_cast<size_t>(i)) * 4 + static_cast<size_t>(c)];
                    for (int c = 0; c < 4 && n; ++c)
                        own[(static_cast<size_t>(y) * static_cast<size_t>(out.width) + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)] =
                            static_cast<uint8_t>(sum[c] / n);
                }
        }
        out.rgba = own.data();
        made_.push_back({&model, index, sharp, out});
        return out;
    }

private:
    struct Made {
        const ModelPreview* from;
        int index;
        bool sharp;
        Texture texture;
    };
    std::deque<std::vector<uint8_t>> kept_;
    std::vector<Made> made_;
};

bool game_shaders() { return g_mode == RenderMode::GameShader && g_game_any_ok; }

/// How the view draws material @p i, for light that meets it.
Material material_of(const ModelPreview& model, size_t i, Pictures& pictures) {
    Material out;
    if (i >= model.materials.size()) {   // a mesh with no material: the renderer's own grey
        std::fill_n(out.tint, 3, 1.25f);
        return out;
    }
    const ModelMaterialCPU& m = model.materials[i];
    const MaterialGPU* now = i < g_mats.size() ? &g_mats[i] : nullptr;
    if (now) std::copy_n(now->tint, 4, out.tint);
    const bool plain = g_mode == RenderMode::Plain;
    if (m.flat != ModelMaterialCPU::Flat::None) {
        if (m.flat == ModelMaterialCPU::Flat::SeeThrough && !plain) {
            out.kind = Material::Kind::SeeThrough;
            out.tint[3] = 0.4f;
        }
        return out;
    }
    if (plain) {   // no textures, all of it solid
        std::fill_n(out.tint, 3, 1.25f);
        out.tint[3] = 1;
        return out;
    }

    const bool game = game_shaders() && i < g_game_mats.size() && g_game_mats[i].ok;
    const bool surface = has_surface(m, model.textures);
    const int tex = surface ? m.surfaceTex : material_base_texture(m, model.textures);
    out.glow = m.emissiveTex >= 0;
    out.cutoff = g_alpha_cutoff >= 0 ? g_alpha_cutoff : game ? g_game_mats[i].cutOwn : 0.25f;

    const bool blends = game ? g_game_mats[i].blend || g_game_mats[i].sceneSlots : now && (now->isEffect || now->glass.see_through());
    if (!blends) {
        const bool cut = game ? g_game_mats[i].cutout || g_game_mats[i].hasCutout : now && now->cutout;
        if (tex >= 0) out.texture = pictures.take(model, tex, cut);
        if (cut && out.texture.rgba) out.kind = Material::Kind::Cutout;
        out.tint[3] = 1;
        return out;
    }
    const float mode = now ? now->effectMode : 1.0f;
    out.green = mode == 6 && !surface;
    out.unlit = mode == 4 || mode == 5 || mode == 6;
    const bool adds = m.hasRenderState && ((m.renderState >> 16) & 0xf) == 2;   // onto what is there, all of which stays
    if (tex >= 0) out.texture = pictures.take(model, tex, !adds);
    if (adds) {
        out.kind = Material::Kind::Added;
        out.unlit = true;
        return out;
    }
    out.kind = Material::Kind::SeeThrough;
    // Glass with no picture of how much it covers lets most of the light through.
    if (!surface && ((game && g_game_mats[i].sceneSlots) || (now && now->glass.see_through()))) out.tint[3] = std::min(out.tint[3], 0.25f);
    return out;
}

bool drawn(const SubMesh& s) {
    if (!s.drawn() || (g_cloth_file_active && s.underCloth)) return false;
    if (s.matIndex >= g_mats.size()) return g_mats.empty();
    const MaterialGPU& m = g_mats[s.matIndex];
    if (game_shaders() && s.matIndex < g_game_mats.size() && g_game_mats[s.matIndex].ok) return true;
    return g_mode == RenderMode::Plain || !(m.gateBlack || (m.hidden && !m.glass.on));
}

/// Adds the model whose state is current, where the view shows it.
void add_model(const ModelPreview& model, Scene& scene, Pictures& pictures) {
    const uint32_t first = static_cast<uint32_t>(scene.materials.size());
    const size_t none = model.materials.size();
    for (size_t i = 0; i <= none; ++i) scene.materials.push_back(material_of(model, i, pictures));
    const std::vector<GVertex> posed = posed_vertices();
    const Mat4 place = model_matrix();
    for (const SubMesh& s : g_subs) {
        if (!drawn(s) || s.ordinal < 0 || static_cast<size_t>(s.ordinal) >= model.meshes.size()) continue;
        const ModelMeshCPU& from = model.meshes[static_cast<size_t>(s.ordinal)];
        if (s.firstVertex + from.vertices.size() > posed.size()) continue;
        // The levels as set_model() packed them: the empty ones are left out.
        const std::vector<uint32_t>* indices = &from.indices;
        for (int left = s.lod, k = 0; left > 0 && k < static_cast<int>(from.lodIndices.size()); ++k)
            if (!from.lodIndices[static_cast<size_t>(k)].empty()) {
                indices = &from.lodIndices[static_cast<size_t>(k)];
                --left;
            }
        Mesh m;
        m.indices = *indices;
        m.material = first + static_cast<uint32_t>(std::min<size_t>(s.matIndex, none));
        std::copy_n(place.m, 16, m.place.begin());
        const size_t n = from.vertices.size();
        m.at.resize(n);
        m.normal.resize(n);
        m.uv.resize(n * 2);
        size_t set = 0;
        if (s.matIndex < none) {
            const ModelMaterialCPU& mat = model.materials[s.matIndex];
            set = has_surface(mat, model.textures) ? mat.surfaceUv : game_shaders() ? mat.diffuseUv : 0;
        }
        for (size_t i = 0; i < n; ++i) {
            const GVertex& v = posed[s.firstVertex + i];
            m.at[i] = {v.px, v.py, v.pz};
            m.normal[i] = {v.nx, v.ny, v.nz};
            const bool other = set > 0 && set - 1 < std::size(v.uv1);
            m.uv[i * 2] = other ? v.uv1[set - 1][0] : v.u;
            m.uv[i * 2 + 1] = other ? v.uv1[set - 1][1] : v.v;
        }
        scene.meshes.push_back(std::move(m));
    }
}

/// The lights of the game's own materials (upload_sh_light_cb, apply_env_uniforms).
void game_lights(Scene& scene) {
    const auto value = [](const char* name) {
        std::array<float, 4> v{};
        if (const auto it = g_game_vals.find(name); it != g_game_vals.end())
            std::copy_n(it->second.begin(), std::min<size_t>(4, it->second.size()), v.begin());
        return v;
    };
    const char* const names[3] = {"shRed", "shGreen", "shBlue"};
    for (int c = 0; c < 3; ++c) {
        const std::array<float, 4> v = value(names[c]);
        std::copy_n(v.begin(), 4, scene.sky[c]);
    }
    const auto lamp = [&](const char* where, const char* colour, float radius, std::vector<Lamp>& to) {
        const std::array<float, 4> d = value(where), c = value(colour);
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l < 1e-6f || c[0] + c[1] + c[2] < 1e-4f) return;
        to.push_back({{d[0] / l, d[1] / l, d[2] / l}, {c[0], c[1], c[2]}, radius, 1, 0});
    };
    lamp("shSun", "shSunColor", 0.2f, scene.key);
    lamp("BacklightDirection", "BacklightColor", 0.25f, scene.back);
}

/// The lights of our own shading (kModel's envLight).
void own_lights(Scene& scene) {
    static constexpr float kLow[3] = {0.21f, 0.22f, 0.25f}, kHigh[3] = {0.34f, 0.35f, 0.34f};
    for (int c = 0; c < 3; ++c) {
        scene.sky[c][1] = 0.5f * (kHigh[c] - kLow[c]) * ambient_cb();
        scene.sky[c][3] = 0.5f * (kHigh[c] + kLow[c]) * ambient_cb();
    }
    const float strong = g_light_intensity > 0.001f ? g_light_intensity : 1.0f;
    const auto lamp = [&](Vec3 toward, const float (&colour)[3], float hard, float wrap) {
        const Vec3 d = norm(toward);
        scene.key.push_back({{d.x, d.y, d.z}, {colour[0] * strong, colour[1] * strong, colour[2] * strong}, 0.2f, hard, wrap});
    };
    static constexpr float kSun[3] = {1.0f, 0.91f, 0.75f}, kSky[3] = {0.62f, 0.74f, 1.0f};
    if (g_light_follow) {
        const Vec3 t = headlight_toward();
        lamp(t, kSun, 0.88f, 0.12f);
        lamp({-t.x, t.y, -t.z}, kSky, 0, 0.10f);
    } else {
        lamp({-0.372f, 0.651f, 0.661f}, kSun, 0.80f, 0.20f);
        lamp({0.78f, 0.30f, -0.548f}, kSky, 0, 0.22f);
        lamp({0.0f, -0.64f, -0.768f}, kSun, 0, 0.06f);
    }
}

/// A floor under the lowest point of the model, square to the way the model stands.
void add_floor(Scene& scene) {
    const Mat4 m = model_matrix();
    const Vec3 up = norm({-m.m[8], -m.m[9], -m.m[10]});   // the game's models stand with -Z up
    float low = 1e30f;
    for (const Mesh& mesh : scene.meshes) {
        const std::array<float, 16>& p = mesh.place;
        for (const uint32_t i : mesh.indices) {
            if (i >= mesh.at.size()) continue;
            const V3 v = mesh.at[i];
            const float h = (v.x * p[0] + v.y * p[4] + v.z * p[8] + p[12]) * up.x + (v.x * p[1] + v.y * p[5] + v.z * p[9] + p[13]) * up.y +
                            (v.x * p[2] + v.y * p[6] + v.z * p[10] + p[14]) * up.z;
            if (std::isfinite(h)) low = std::min(low, h);
        }
    }
    const V3 eye = scene.camera.eye;
    if (low > 1e29f || eye.x * up.x + eye.y * up.y + eye.z * up.z <= low) return;   // seen from below there is none
    scene.floor = true;
    scene.floor_up = {up.x, up.y, up.z};
    scene.floor_at = {up.x * low, up.y * low, up.z * low};
}

} // namespace

bool can_light() {
    return g_has_model && g_vb && g_ib && !(g_scene_mode && g_scene_shown) && g_mode != RenderMode::Wireframe &&
           g_color_by == ColorBy::Off && !g_lod_side_by_side;
}

std::shared_ptr<Scene> capture_scene(const std::shared_ptr<const ModelPreview>& model, int width, int height, bool floor) {
    if (!model || !can_light() || width < 1 || height < 1) return nullptr;
    auto scene = std::make_shared<Scene>();
    const auto pictures = std::make_shared<Pictures>();
    add_model(*model, *scene, *pictures);
    if (scene->meshes.empty()) return nullptr;
    scene->keep = pictures;
    scene->tonemapped = !game_shaders();
    if (scene->tonemapped) own_lights(*scene);
    else game_lights(*scene);

    const int w = std::exchange(g_w, width), h = std::exchange(g_h, height);
    const float jitter[2] = {std::exchange(g_jitter[0], 0.0f), std::exchange(g_jitter[1], 0.0f)};
    Vec3 eye;
    Mat4 view, proj;
    float planes[2];
    main_camera(eye, view, proj, planes);
    g_w = w;
    g_h = h;
    std::copy_n(jitter, 2, g_jitter);
    Camera& c = scene->camera;
    c.eye = {eye.x, eye.y, eye.z};
    c.right = {view.m[0], view.m[4], view.m[8]};
    c.up = {view.m[1], view.m[5], view.m[9]};
    c.ahead = {view.m[2], view.m[6], view.m[10]};
    c.scale[0] = 1 / proj.m[0];
    c.scale[1] = 1 / proj.m[5];
    c.shift[0] = proj.m[8];
    c.shift[1] = proj.m[9];
    c.near_plane = planes[0];
    if (floor) add_floor(*scene);
    return scene;
}

} // namespace castlemist::render::soft
