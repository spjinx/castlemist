/// @file
/// @brief The triangles of a model that a printer can make (print_soup): the parts on show, in
///        the pose on show, with what their textures cut away as masks, and the shapes that the
///        pictures of see-through and glowing parts show.

#include "castlemist/exportgltf/print_export.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

#include "castlemist/exportgltf/vrchat_maps.h"
#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/model_looks.h"
#include "castlemist/extract/see_through.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model_types.hpp"
#include "internal.h"
#include "print_internal.h"

namespace castlemist::exportgltf {
namespace {

namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

/// What becomes of a material's triangles.
struct Role {
    enum { Print, Darkens, Off, Shine } what = Print;
    PrintKind kind = PrintKind::Body;
    int mask = -1;
    uint8_t uv = 0;
    bool both_sides = false;
};

const ModelTextureCPU* pixels(const ModelTextureCPU* t) {
    const size_t want = t && t->width > 0 && t->height > 0 ? static_cast<size_t>(t->width) * static_cast<size_t>(t->height) * 4 : 0;
    return want && t->rgba.size() >= want ? t : nullptr;
}
const ModelTextureCPU* texture(const ModelPreview& m, int i) {
    return i < 0 || i >= static_cast<int>(m.textures.size()) ? nullptr : pixels(&m.textures[static_cast<size_t>(i)]);
}

std::array<float, 2> uv_of(const GVertex& p, uint8_t set) {
    return set == 0 || set > 7 ? std::array<float, 2>{p.u, p.v} : std::array<float, 2>{p.uv1[set - 1][0], p.uv1[set - 1][1]};
}

/// One value a texel: @p of(red, green, blue, alpha).
template <class F>
PrintSoup::Mask picture_of(const ModelTextureCPU& t, F&& of) {
    PrintSoup::Mask m;
    m.width = t.width, m.height = t.height;
    m.cover.resize(static_cast<size_t>(t.width) * static_cast<size_t>(t.height));
    for (size_t i = 0; i < m.cover.size(); ++i) {
        const uint8_t* p = &t.rgba[i * 4];
        m.cover[i] = static_cast<uint8_t>(std::clamp(static_cast<int>(of(p[0], p[1], p[2], p[3])), 0, 255));
    }
    return m;
}

constexpr uint8_t kCut = 64;          // the game's cutout test (kAlphaCutoff)
constexpr uint8_t kHalfThere = 128;   // ... and the level for a mask of its own

/// Where a material is drawn: its triangles' places and texture coordinates.
struct Drawn {
    const ModelPreview& model;
    const std::vector<std::vector<GVertex>>& vertices;
    std::vector<size_t> meshes;

    /// @p fn(u, v, part) at points all over the triangles: texture coordinates, and the part of the whole area
    /// they stand for, on the model and in the picture (texels).
    template <class F>
    void sample(const PrintSoup::Mask& m, uint8_t set, F&& fn) const {
        double all = 0;
        for (const bool measuring : {true, false})
            for (const size_t i : meshes) {
                const std::vector<GVertex>& v = vertices[i];
                const auto& id = model.meshes[i].indices;
                for (size_t t = 0; t + 2 < id.size(); t += 3) {
                    if (id[t] >= v.size() || id[t + 1] >= v.size() || id[t + 2] >= v.size()) continue;
                    const GVertex &a = v[id[t]], &b = v[id[t + 1]], &c = v[id[t + 2]];
                    const double area = print::length(print::cross({b.px - a.px, b.py - a.py, b.pz - a.pz}, {c.px - a.px, c.py - a.py, c.pz - a.pz}));
                    if (!(area > 0) || !std::isfinite(area)) continue;
                    if (measuring) {
                        all += area;
                        continue;
                    }
                    const auto A = uv_of(a, set), B = uv_of(b, set), C = uv_of(c, set);
                    if (!(std::abs(A[0]) + std::abs(A[1]) + std::abs(B[0]) + std::abs(B[1]) + std::abs(C[0]) + std::abs(C[1]) < 1e6f)) continue;
                    const int n = std::clamp(static_cast<int>(std::sqrt(area / all * 60000)), 1, 200);   // rows of points
                    const double points = n * (n + 1) / 2, texels = std::abs(double(B[0] - A[0]) * (C[1] - A[1]) - double(C[0] - A[0]) * (B[1] - A[1])) / 2 * m.width * m.height;
                    for (int j = 0; j < n; ++j)
                        for (int k = 0; k <= j; ++k) {
                            const float q = (static_cast<float>(k) + 1.0f / 3) / static_cast<float>(n), p = 1 - (static_cast<float>(j) + 2.0f / 3) / static_cast<float>(n), o = 1 - p - q;
                            fn(A[0] * p + B[0] * o + C[0] * q, A[1] * p + B[1] * o + C[1] * q, area / all / points, texels / points);
                        }
                }
            }
    }
    /// How much of the area shows each level of the picture.
    print::Levels levels(const PrintSoup::Mask& m, uint8_t set) const {
        print::Levels out{};
        sample(m, set, [&](float u, float v, double part, double) { out[static_cast<size_t>(level(m, u, v))] += part; });
        return out;
    }
    print::Outline outline(const PrintSoup::Mask& m, uint8_t set, int at) const {
        print::Outline out;
        const float su = std::max(1.0f, static_cast<float>(m.width) / 128) / static_cast<float>(m.width), sv = std::max(1.0f, static_cast<float>(m.height) / 128) / static_cast<float>(m.height);
        const double band = std::max(2.0, at * 0.15);
        double steep = 0;
        sample(m, set, [&](float u, float v, double, double texels) {
            const int here = level(m, u, v);
            out.all += texels;
            if (here >= at) out.inside += texels;
            if (std::abs(here - at) >= band) return;
            const double du = (level(m, u + su, v) - level(m, u - su, v)) / (2.0 * su * m.width), dv = (level(m, u, v + sv) - level(m, u, v - sv)) / (2.0 * sv * m.height);
            const double change = std::hypot(du, dv), piece = texels * change / (2 * band);   // of the outline's length
            out.length += piece;
            steep += piece * change;
        });
        // Pictures that repeat are one picture.
        if (const double times = out.all / (static_cast<double>(m.width) * m.height); times > 1) out.all /= times, out.inside /= times, out.length /= times, steep /= times;
        out.steepness = out.length > 0 ? steep / out.length : 0;
        return out;
    }

private:
    static int level(const PrintSoup::Mask& m, float u, float v) {
        const int x = std::min(static_cast<int>((u - std::floor(u)) * static_cast<float>(m.width)), m.width - 1);
        const int y = std::min(static_cast<int>((v - std::floor(v)) * static_cast<float>(m.height)), m.height - 1);
        return m.cover[static_cast<size_t>(y) * static_cast<size_t>(m.width) + static_cast<size_t>(x)];
    }
};

Role role_of(const ModelPreview& model, size_t at, const PrintPose& pose, const Drawn& drawn, std::vector<PrintSoup::Mask>& masks) {
    const ModelMaterialCPU& mat = model.materials[at];
    Role r;
    if (mat.overlay) {
        r.what = Role::Off;
        return r;
    }
    // Neither the colour pass nor the state word culls: the game draws both sides.
    r.both_sides = mat.hasRenderState && !(mat.passFlags & 3) && !((mat.renderState >> 36) & 3);
    // Cut out of something solid, at a fixed level.
    const auto masked = [&](PrintSoup::Mask m, uint8_t uv, uint8_t least) {
        if (std::all_of(m.cover.begin(), m.cover.end(), [&](uint8_t v) { return v >= least; })) return;   // nothing is cut
        m.cut = least;
        r.uv = uv;
        r.mask = static_cast<int>(masks.size());
        masks.push_back(std::move(m));
    };
    // A shape out of what the picture shows. False: it shows nothing.
    const auto shaped = [&](PrintSoup::Mask m, uint8_t uv, bool glow) {
        const print::PictureShape s = print::shape_of(drawn.levels(m, uv), glow);
        if (s.kind == print::PictureShape::Nothing) return false;
        if (s.kind == print::PictureShape::Shape && (glow || s.solid < 0.1) && print::soft_shine(drawn.outline(m, uv, s.cut), s.cut)) {
            r.what = Role::Shine;
            return true;
        }
        const bool whole = s.kind == print::PictureShape::Whole;
        r.kind = glow ? PrintKind::Glow : s.wall >= 0.5 ? PrintKind::Body : PrintKind::SeeThrough;   // only its edges are soft: hair, a torn cape
        r.both_sides = r.both_sides || r.kind != PrintKind::Body;
        m.cut = s.cut;
        if (r.kind != PrintKind::Body) m.low = s.low, m.full = s.full;
        if (whole && !m.soft()) return true;   // no picture needed
        r.uv = uv;
        r.mask = static_cast<int>(masks.size());
        masks.push_back(std::move(m));
        return true;
    };
    const auto alpha = [](int, int, int, int a) { return a; };

    const MaterialShading shading = material_shading(mat);
    const BlendPreset blend = shading.blend.preset == BlendPreset::Custom ? shading.blend.nearest : shading.blend.preset;
    const bool glow = blend == BlendPreset::Additive || blend == BlendPreset::SoftAdditive || (mat.isEffect && !mat.hasRenderState);
    const ModelTextureCPU* diffuse = texture(model, mat.diffuseTex);

    // The picture of the game's own shaders, at the moment on show.
    ex::Surface moment;
    const ModelTextureCPU* surface = texture(model, mat.surfaceTex);
    uint8_t surface_uv = mat.surfaceUv;
    const bool clipped = ex::material_has_clip_anims(model.animClipUvs, model.animClipConsts, mat.materialId, mat.uvAnimBindings);
    if (ex::surface_moves(model, mat) && (!surface || pose.clip >= 0)) {
        moment = ex::surface_at(model, at, pose.clip, pose.seconds);
        if (const ModelTextureCPU* made = moment.ok ? pixels(&moment.tex) : nullptr) surface = made, surface_uv = moment.uv;
    }
    if (surface) {
        if (shaped(picture_of(*surface, alpha), surface_uv, glow)) return r;
        if (!glow && mat.seeThrough && mat.seeThrough->recipe && ex::samples_scene(*mat.seeThrough->recipe) && !clipped) {
            r.kind = PrintKind::SeeThrough;   // clear glass: it only bends what is behind it
            r.both_sides = true;
            return r;
        }
        if (clipped || !glow || !diffuse) {
            r.what = Role::Off;
            return r;
        }
        // A light the game sets while it plays: the texture alone says what it looks like.
    }
    if (glow) {
        if (diffuse && !shaped(picture_of(*diffuse, [](int red, int green, int blue, int a) { return std::max({red, green, blue}) * a / 255; }), mat.diffuseUv, true))
            r.what = Role::Off;
        if (!diffuse) r.what = Role::Shine;
        return r;
    }
    if (multiplies(shading.blend) || mat.sceneDistortion) {
        r.what = Role::Darkens;
        return r;
    }
    if (!shading.profile->cutoutRole.empty()) {
        const MaterialMaps maps = build_material_maps(model, mat, shading.blend, *shading.profile);
        if (maps.alphaMask.present && maps.alphaMaskCutoff >= 0) {
            if (const ModelTextureCPU* t = pixels(&maps.alphaMask.tex)) masked(picture_of(*t, [](int v, int, int, int) { return v; }), maps.alphaMask.uv, kHalfThere);
            return r;
        }
    }
    if (!diffuse || mat.neverCut) return r;
    switch (gltf_alpha_mode(shading.blend)) {
    case GltfAlphaMode::Blend: {
        // The paint of AMAT 188773 has saturate(2a) as its opacity.
        const bool doubled = diffuse_alpha_blends(model, mat, shading.blend, *shading.profile);
        if (!shaped(picture_of(*diffuse, [&](int, int, int, int a) { return doubled ? 2 * a : a; }), mat.diffuseUv, false)) r.what = Role::Off;
        break;
    }
    case GltfAlphaMode::Mask: masked(picture_of(*diffuse, alpha), mat.diffuseUv, kCut); break;
    case GltfAlphaMode::Opaque:
        if (!mat.hasRenderState && diffuse->hasCutout) masked(picture_of(*diffuse, alpha), mat.diffuseUv, kCut);
        break;
    }
    return r;
}

/// The model's vertices, in model space, posed.
std::vector<std::vector<GVertex>> posed(const ModelPreview& model, const PrintPose& pose,
                                        const std::vector<std::pair<size_t, std::vector<GVertex>>>& moved) {
    std::vector<std::vector<GVertex>> out(model.meshes.size());
    for (size_t i = 0; i < model.meshes.size(); ++i) out[i] = shaped_vertices(model.meshes[i]);
    for (const auto& [i, v] : moved)
        if (i < out.size() && v.size() == out[i].size()) out[i] = v;
    const bool by_hand = !pose.by_hand.empty() && pose.by_hand.size() == model.joints.size();
    if (!by_hand && (pose.clip < 0 || pose.clip >= static_cast<int>(model.animClips.size()) || model.joints.empty())) return out;

    std::vector<gr::PoseBone> bones(model.joints.size());
    for (size_t i = 0; i < bones.size(); ++i) {
        const ModelJoint& j = model.joints[i];
        bones[i] = {j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld};
    }
    std::vector<gr::PoseXform> world = by_hand ? pose.by_hand : std::vector<gr::PoseXform>{};
    if (!by_hand) gr::composePose(bones, &model.animClips[static_cast<size_t>(pose.clip)], pose.seconds, world);
    std::vector<std::array<float, 16>> skin(bones.size());
    for (size_t b = 0; b < bones.size(); ++b) gr::skinMatrix(bones[b], world[b], skin[b].data());
    for (size_t i = 0; i < out.size(); ++i) {
        if (!model.meshes[i].hasSkin) continue;
        for (GVertex& v : out[i]) {
            float p[3] = {0, 0, 0}, n[3] = {0, 0, 0}, sum = 0;
            for (int c = 0; c < 4; ++c) {
                const float w = v.bwt[c];
                if (w <= 0 || v.bidx[c] >= skin.size()) continue;
                const float* M = skin[v.bidx[c]].data();
                for (int k = 0; k < 3; ++k) {
                    p[k] += w * (v.px * M[k] + v.py * M[4 + k] + v.pz * M[8 + k] + M[12 + k]);
                    n[k] += w * (v.nx * M[k] + v.ny * M[4 + k] + v.nz * M[8 + k]);
                }
                sum += w;
            }
            if (sum <= 1e-6f) continue;   // as the views do: it stays where it is
            v.px = p[0], v.py = p[1], v.pz = p[2];
            v.nx = n[0], v.ny = n[1], v.nz = n[2];
        }
    }
    return out;
}

/// The meshes a view shows for @p pose when nobody hid any.
std::vector<uint8_t> shown_in(const ModelPreview& model, const PrintPose& pose) {
    std::vector<uint8_t> out(model.meshes.size(), 0);
    const std::vector<ex::LodViewKind> roles = ex::lod_view_roles(ex::lod_view_meshes(model));
    const bool any_near = std::find(roles.begin(), roles.end(), ex::LodViewKind::Detail) != roles.end();
    ex::PartVisibility parts;
    std::vector<size_t> mesh;   // per part
    for (size_t i = 0, at = 0; i < model.meshes.size(); ++i) {
        const ModelMeshCPU& m = model.meshes[i];
        if (m.indices.empty()) continue;   // lod_view_meshes() skips it too
        const ex::LodViewKind role = at < roles.size() ? roles[at] : ex::LodViewKind::Detail;
        ++at;
        parts.add(static_cast<uint32_t>(i), m.visBone, role != ex::LodViewKind::Detail);
        mesh.push_back(i);
        out[i] = role == (any_near ? ex::LodViewKind::Detail : ex::LodViewKind::StandIn);
    }
    parts.set_clips(model.animClipVis, ex::rest_visibility_clip(model.animClips.size(), [&](size_t i) -> const std::string& {
                        return model.animClips[i].name;
                    }));
    parts.update(pose.clip, pose.seconds);
    for (size_t p = 0; p < mesh.size(); ++p)
        if (!parts.shown(p)) out[mesh[p]] = 0;
    return out;
}

std::string counted(const char* what, size_t n) { return std::string(what) + " (" + std::to_string(n) + ")"; }

} // namespace

namespace print {

Bounds box_of(const PrintSoup& soup, const std::function<int(const PrintSoup::Triangle&)>& cut_at) {
    Bounds box;
    const auto add = [&](V3 p) {
        for (int k = 0; k < 3; ++k) box.lo[k] = std::min(box.lo[k], double(p[k])), box.hi[k] = std::max(box.hi[k], double(p[k]));
    };
    const auto in = [&](V3 p) {   // nothing to learn from it then
        return p.x >= box.lo[0] && p.x <= box.hi[0] && p.y >= box.lo[1] && p.y <= box.hi[1] && p.z >= box.lo[2] && p.z <= box.hi[2];
    };
    for (const PrintSoup::Triangle& t : soup.triangles) {
        const int cut = cut_at(t);
        if (cut < 0) continue;
        V3 p[3];
        for (size_t k = 0; k < 3; ++k) p[k] = {soup.points[t.point[k]][0], soup.points[t.point[k]][1], soup.points[t.point[k]][2]};
        if (t.mask < 0 || cut == 0) {
            for (const V3 v : p) add(v);
            continue;
        }
        const PrintSoup::Mask& m = soup.masks[static_cast<size_t>(t.mask)];
        // Points about a texel apart.
        float texels = 0, longest = 0;
        for (size_t k = 0; k < 3; ++k) {
            const auto &a = t.uv[k], &b = t.uv[(k + 1) % 3];
            texels = std::max({texels, std::abs(a[0] - b[0]) * static_cast<float>(m.width), std::abs(a[1] - b[1]) * static_cast<float>(m.height)});
            longest = std::max(longest, length(p[k] - p[(k + 1) % 3]));
        }
        if (!(texels < 1e9f)) continue;
        const int rows = std::clamp(static_cast<int>(texels) + 1, 2, 400);
        const Tile tile = tile_of(t.uv);
        box.rough = std::max(box.rough, 1.5 * longest / rows);
        for (int j = 0; j <= rows; ++j)
            for (int k = 0; k <= j; ++k) {
                const float c = static_cast<float>(k) / static_cast<float>(rows), a = 1 - static_cast<float>(j) / static_cast<float>(rows), b = 1 - a - c;
                const V3 at = p[0] * a + p[1] * b + p[2] * c;
                if (in(at)) continue;
                const float u = t.uv[0][0] * a + t.uv[1][0] * b + t.uv[2][0] * c, v = t.uv[0][1] * a + t.uv[1][1] * b + t.uv[2][1] * c;
                if (picture_at(m, u, v, tile) >= static_cast<float>(cut)) add(at);
            }
    }
    return box;
}

int print_cut(const PrintSoup& soup, const PrintSoup::Triangle& t, const PrintOptions& o) {
    const PrintSoup::Mask* m = t.mask >= 0 ? &soup.masks[static_cast<size_t>(t.mask)] : nullptr;
    if (print_choice(t, o) == PrintExtra::LeaveOut) return -1;
    return m ? m->cut : 0;
}

} // namespace print

std::array<double, 3> PrintSoup::size() const {
    return print::box_of(*this, [&](const Triangle& t) { return t.mask < 0 ? 0 : int(masks[static_cast<size_t>(t.mask)].cut); }).size();
}
std::array<double, 3> PrintSoup::size(const PrintOptions& options) const {
    return print::box_of(*this, [&](const Triangle& t) { return print::print_cut(*this, t, options); }).size();
}
bool PrintSoup::has(PrintKind kind) const {
    return std::any_of(triangles.begin(), triangles.end(), [&](const Triangle& t) { return t.kind == kind; });
}

PrintExtra print_choice(const PrintSoup::Triangle& t, const PrintOptions& o) {
    if (t.kind == PrintKind::Body) return PrintExtra::Solid;
    const PrintExtra set = t.kind == PrintKind::Glow ? o.glow : o.see_through;
    if (set != PrintExtra::Auto) return set;
    return t.hint == PrintHint::OverFace ? PrintExtra::LeaveOut : t.hint == PrintHint::RoundSomething ? PrintExtra::Separate : PrintExtra::Solid;
}

bool print_separates(const PrintSoup& soup, const PrintOptions& options) {
    return std::any_of(soup.triangles.begin(), soup.triangles.end(), [&](const PrintSoup::Triangle& t) { return print_choice(t, options) == PrintExtra::Separate; });
}

std::vector<std::string> print_automatic(const PrintSoup& soup, const PrintOptions& options) {
    std::vector<std::string> out;
    if (options.see_through != PrintExtra::Auto) return out;
    const auto any = [&](PrintHint hint) { return std::any_of(soup.triangles.begin(), soup.triangles.end(), [&](const PrintSoup::Triangle& t) { return t.hint == hint; }); };
    if (any(PrintHint::OverFace)) out.push_back("The veil over the face is left out. A solid one would hide the face.");
    if (any(PrintHint::RoundSomething)) out.push_back("The glass gets a file of its own. A solid one would hide what is inside.");
    return out;
}

std::vector<std::string> print_left_out(const PrintSoup& soup, const PrintOptions& options) {
    std::vector<std::string> out;
    if (soup.glow && options.glow == PrintExtra::LeaveOut) out.push_back(counted("Glowing parts", static_cast<size_t>(soup.glow)));
    if (soup.see_through && options.see_through == PrintExtra::LeaveOut) out.push_back(counted("See-through parts", static_cast<size_t>(soup.see_through)));
    out.insert(out.end(), soup.left_out.begin(), soup.left_out.end());
    return out;
}

PrintSoup turned(PrintSoup soup, PrintTurn turn) {
    if (turn == PrintTurn::AsShown) return soup;
    const std::array<double, 3> size = soup.size();
    const int longest = size[2] >= size[0] && size[2] >= size[1] ? 2 : size[0] >= size[1] ? 0 : 1;
    for (std::array<float, 3>& p : soup.points) {   // turns only, no mirror: what faces out goes on doing so
        const auto [x, y, z] = p;
        if (longest == 0) p = {-z, y, x};
        if (longest == 1) p = {x, -z, y};
        if (turn == PrintTurn::OtherEnd) p[1] = -p[1], p[2] = -p[2];
    }
    return soup;
}

PrintSoup print_soup(const ModelPreview& given, const PrintPose& pose, const std::vector<int8_t>* picked,
                     const std::vector<std::pair<size_t, std::vector<GVertex>>>& moved) {
    PrintSoup soup;
    // Cloth that is not among the meshes yet (append_rest_cloth looks for that itself).
    std::optional<ModelPreview> with_cloth;
    if (!given.clothPieces.empty() && std::none_of(given.meshes.begin(), given.meshes.end(), ex::is_cloth_mesh)) {
        with_cloth = given;
        ex::append_rest_cloth(*with_cloth);
    }
    const ModelPreview& model = with_cloth ? *with_cloth : given;
    std::vector<uint8_t> show = shown_in(model, pose);
    if (picked)
        for (size_t i = 0; i < show.size() && i < picked->size(); ++i)
            if ((*picked)[i]) show[i] = (*picked)[i] > 0;

    const std::vector<std::vector<GVertex>> vertices = posed(model, pose, moved);
    std::map<uint32_t, Drawn> drawn;   // by material
    const auto printed = [&](size_t i) { return show[i] && !model.meshes[i].uvDiscarded && !ex::mesh_without_material(model, model.meshes[i]) && model.meshes[i].indices.size() >= 3; };
    for (size_t i = 0; i < model.meshes.size(); ++i)
        if (printed(i) && model.meshes[i].materialIndex < model.materials.size())
            drawn.try_emplace(model.meshes[i].materialIndex, Drawn{model, vertices, {}}).first->second.meshes.push_back(i);
    std::map<uint32_t, Role> roles;
    for (const auto& [material, where] : drawn) roles.emplace(material, role_of(model, material, pose, where, soup.masks));

    std::vector<print::PartRange> parts;
    std::vector<size_t> from;   // which meshes they are
    size_t darkens = 0, off = 0, shine = 0, cut = 0;
    for (size_t i = 0; i < model.meshes.size(); ++i) {
        const ModelMeshCPU& mesh = model.meshes[i];
        if (!printed(i)) continue;
        Role role;
        if (const auto known = roles.find(mesh.materialIndex); known != roles.end()) role = known->second;
        if (role.what == Role::Darkens) { ++darkens; continue; }
        if (role.what == Role::Off) { ++off; continue; }
        if (role.what == Role::Shine) { ++shine; continue; }
        soup.see_through += role.kind == PrintKind::SeeThrough;
        soup.glow += role.kind == PrintKind::Glow;
        cut += role.mask >= 0 && role.kind == PrintKind::Body;

        const std::vector<GVertex>& v = vertices[i];
        const auto first = static_cast<uint32_t>(soup.points.size());
        // The game's space is left-handed with Z down: Z turned over is right-handed with Z up.
        for (const GVertex& p : v) soup.points.push_back({p.px, p.py, -p.pz});
        from.push_back(i);
        parts.push_back({soup.triangles.size(), 0, mesh.materialToken == castlemist::model::tokenizeBoneName("eye")});
        // Which way round the file winds its triangles: the normals say it.
        double facing = 0;
        const auto corner = [&](uint32_t k) -> const std::array<float, 3>& { return soup.points[first + k]; };
        const size_t count = mesh.indices.size() / 3;
        for (size_t t = 0; t < count; ++t) {
            const uint32_t* id = &mesh.indices[t * 3];
            if (id[0] >= v.size() || id[1] >= v.size() || id[2] >= v.size()) continue;
            const auto &a = corner(id[0]), &b = corner(id[1]), &c = corner(id[2]);
            const float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, f[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            const float n[3] = {e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
            for (int k = 0; k < 3; ++k) facing += double(n[0]) * v[id[k]].nx + double(n[1]) * v[id[k]].ny - double(n[2]) * v[id[k]].nz;
        }
        const bool turn = facing < 0;
        for (size_t t = 0; t < count; ++t) {
            uint32_t id[3] = {mesh.indices[t * 3], mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]};
            if (id[0] >= v.size() || id[1] >= v.size() || id[2] >= v.size()) continue;
            if (id[0] == id[1] || id[1] == id[2] || id[0] == id[2]) continue;
            bool finite = true;
            for (const uint32_t k : id)
                for (const float x : corner(k)) finite = finite && std::isfinite(x) && std::abs(x) < 1e7f;
            if (!finite) continue;
            if (turn) std::swap(id[1], id[2]);
            PrintSoup::Triangle tri;
            tri.mask = role.mask;
            tri.kind = role.kind;
            tri.both_sides = role.both_sides || ex::is_cloth_mesh(mesh);
            for (size_t k = 0; k < 3; ++k) {
                tri.point[k] = first + id[k];
                const GVertex& p = v[id[k]];
                if (role.mask >= 0) tri.uv[k] = uv_of(p, role.uv);
            }
            soup.triangles.push_back(tri);
        }
        parts.back().last = soup.triangles.size();
    }
    if (soup.see_through) {
        const std::vector<std::vector<GVertex>> at_rest = posed(model, {}, moved);
        std::vector<std::array<float, 3>> rest;
        rest.reserve(soup.points.size());
        for (const size_t i : from)
            for (const GVertex& p : at_rest[i]) rest.push_back({p.px, p.py, -p.pz});
        print::judge_parts(soup, rest, parts);
    }
    if (shine) soup.left_out.push_back(counted("Soft glow without a clear shape", shine));
    if (off) soup.left_out.push_back(counted("Parts that cannot be seen at this moment", off));
    if (darkens) soup.left_out.push_back(counted("Shadows and shimmer", darkens));
    if (model.hasEffects()) soup.left_out.push_back("Particles and light effects");
    if (cut) soup.left_out.push_back(counted("The empty areas of cut-out parts", cut));
    return soup;
}

} // namespace castlemist::exportgltf
