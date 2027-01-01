#include "castlemist/ripper/piece_export.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <vector>

#include "castlemist/exportgltf/far_copies.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/see_through.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/dye.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/shader_dye.h"
#include "internal.h"

namespace castlemist::ripper {
namespace {

using detail::add_texture;
using detail::bake_part;
using detail::BakedTextures;
using detail::is_skin_mesh;
using detail::load_model;
using detail::to_image;

PieceExportResult skipped(std::string reason) {
    PieceExportResult r;
    r.status = "skipped";
    r.reason = std::move(reason);
    return r;
}

// The rect's block of a texture that starts at atlas (ax, ay) (see
// detail::place_texture: not always the rect's corner).
ImageRgba crop_at(const ImageRgba& tex, const composite::BlitRect& rect, float scale, uint32_t ax, uint32_t ay) {
    const int ox = std::min(tex.w, static_cast<int>(static_cast<float>(rect.x0 - std::min(ax, rect.x0)) / scale));
    const int oy = std::min(tex.h, static_cast<int>(static_cast<float>(rect.y0 - std::min(ay, rect.y0)) / scale));
    if (ox == 0 && oy == 0) return crop_piece(tex, rect, scale);
    ImageRgba shifted{tex.w - ox, tex.h - oy, {}};
    shifted.px.resize(static_cast<size_t>(shifted.w) * shifted.h * 4);
    for (int y = 0; y < shifted.h; ++y)
        std::copy_n(tex.px.data() + (static_cast<size_t>(y + oy) * tex.w + ox) * 4, static_cast<size_t>(shifted.w) * 4,
                    shifted.px.data() + static_cast<size_t>(y) * shifted.w * 4);
    return crop_piece(shifted, rect, scale);
}

// The see-through materials that read the atlas (a veil), baked while the UVs still address it: the
// game's shaders cannot be asked after the remap.
void bake_see_through(ModelPreview& model, const ImageRgba& base, float scale, const ModelTextureCPU* normal, float normal_scale,
                      const AtlasRegion& placed) {
    if (castlemist::extract::surfaces_to_bake(model).empty()) return;
    const auto on_atlas = [&](const ImageRgba& im, float s) {
        ImageRgba atlas{static_cast<int>(kAtlasSize), static_cast<int>(kAtlasSize), {}};
        atlas.px.resize(static_cast<size_t>(kAtlasSize) * kAtlasSize * 4);
        blit(atlas, im, placed, s);
        ModelTextureCPU t;
        t.width = atlas.w;
        t.height = atlas.h;
        t.rgba = std::move(atlas.px);
        return t;
    };
    const ModelTextureCPU d = on_atlas(base, scale);
    std::optional<ModelTextureCPU> n;
    if (normal) n = on_atlas(to_image(*normal), normal_scale);
    castlemist::extract::bake_surfaces(model, &d, n ? &*n : nullptr);
}

} // namespace

void detail::cut_surfaces(ModelPreview& model, const std::vector<size_t>& remapped, const composite::BlitRect& rect) {
    const std::set<size_t> moves(remapped.begin(), remapped.end());
    std::set<uint32_t> cut, stays;
    for (size_t mi = 0; mi < model.meshes.size(); ++mi) (moves.count(mi) ? cut : stays).insert(model.meshes[mi].materialIndex);
    for (const uint32_t i : cut) {
        if (i >= model.materials.size() || model.materials[i].surfaceTex < 0) continue;
        uint32_t own = i;
        if (stays.count(i)) {   // the others keep the whole picture
            own = static_cast<uint32_t>(model.materials.size());
            model.materials.push_back(ModelMaterialCPU(model.materials[i]));
            model.materials[own].index = own;
            for (const size_t mi : remapped)
                if (model.meshes[mi].materialIndex == i) model.meshes[mi].materialIndex = own;
        }
        ModelMaterialCPU& m = model.materials[own];
        if (m.surfaceUv != 0) continue;   // on a UV set that does not move
        ModelTextureCPU t = model.textures[static_cast<size_t>(m.surfaceTex)];
        ImageRgba part = crop_at(to_image(t), rect, static_cast<float>(kAtlasSize) / static_cast<float>(t.width), 0, 0);
        t.width = part.w;
        t.height = part.h;
        t.rgba = std::move(part.px);
        if (own == i) {
            model.textures[static_cast<size_t>(m.surfaceTex)] = std::move(t);
        } else {
            m.surfaceTex = static_cast<int>(model.textures.size());
            model.textures.push_back(std::move(t));
        }
    }
}

namespace {

PieceExportResult write(ModelPreview model, const std::string& glb_path, PieceExportResult r) {
    detail::mirror_x(model);  // GW2 is left-handed: un-mirror for glTF
    exportgltf::GltfExportResult g = exportgltf::export_model_gltf(model, glb_path);
    if (!g.ok) return skipped("glTF export failed: " + g.error);
    r.ok = true;
    r.glb_path = glb_path;  // UTF-8, as the caller gave it
    return r;
}

PieceExportResult export_armor(const PieceContext& ctx, const character::ManifestPiece& piece,
                               const composite::CompositeFileData& fd, const std::string& glb_path) {
    Gw2Dat& dat = *ctx.dat;
    std::optional<ModelPreview> model = load_model(dat, fd.mesh_base);
    if (!model) return skipped("model failed to load");

    std::optional<BakedTextures> baked = bake_part(dat, fd, detail::piece_dyes(fd, piece.dyes, first_skin_colour(ctx.race_key)));
    if (!baked) return skipped("texture failed to decode");
    const ModelTextureCPU& base = baked->base;
    const std::optional<ModelTextureCPU>& normal = baked->normal;
    const int dyed = baked->dyed, undyed = baked->undyed;

    if (fd.blit_set >= ctx.comp->blit_sets.size()) return skipped("no mesh inside an atlas rect");
    const composite::BlitRectSet& set = ctx.comp->blit_sets[fd.blit_set];

    // The armor meshes are the non-Skin ones whose UVs sit inside the chosen
    // atlas rect; the rest (the Skin material) sample the body texture and stay
    // untextured.
    std::vector<MeshUvInfo> infos;
    for (const auto& mesh : model->meshes) {
        MeshUvInfo info;
        info.verts = mesh.vertices.size();
        info.umin = info.vmin = 1e9f;
        info.umax = info.vmax = -1e9f;
        for (const auto& v : mesh.vertices) {
            const float u = wrap_uv(v.u), vv = wrap_uv(v.v);  // mirrored halves sit at u-1
            info.umin = std::min(info.umin, u); info.umax = std::max(info.umax, u);
            info.vmin = std::min(info.vmin, vv); info.vmax = std::max(info.vmax, vv);
        }
        info.skin = is_skin_mesh(*model, mesh);
        infos.push_back(info);
    }
    std::optional<composite::BlitRect> rect = choose_armor_rect(set, infos);
    std::vector<size_t> armor_meshes;
    if (rect) {
        for (size_t mi = 0; mi < infos.size(); ++mi) {
            if (infos[mi].skin || infos[mi].verts == 0) continue;
            auto r = piece_rect(set, infos[mi].umin, infos[mi].vmin, infos[mi].umax, infos[mi].vmax);
            if (r && r->x0 == rect->x0 && r->y0 == rect->y0 && r->x1 == rect->x1 && r->y1 == rect->y1)
                armor_meshes.push_back(mi);
        }
    }
    if (!rect) {
        // A piece spread over several rects (Baggy Cargo Pants, Carapace
        // Vestments): the block covering every rect its meshes touch, its
        // texture anchored at their top-left as when it is composited.
        std::vector<std::pair<float, float>> uvs;
        for (size_t mi = 0; mi < infos.size(); ++mi) {
            if (infos[mi].skin || infos[mi].verts == 0) continue;
            for (const auto& v : model->meshes[mi].vertices) uvs.emplace_back(wrap_uv(v.u), wrap_uv(v.v));
        }
        const AtlasRegion region = region_for(set, uvs);
        if (!region.rects.empty()) {
            composite::BlitRect box = region.rects.front();
            box.x0 = region.ax;
            box.y0 = region.ay;
            for (const composite::BlitRect& r : region.rects) {
                box.x1 = std::max(box.x1, r.x1);
                box.y1 = std::max(box.y1, r.y1);
            }
            rect = box;
            for (size_t mi = 0; mi < infos.size(); ++mi)
                if (!infos[mi].skin && infos[mi].verts != 0) armor_meshes.push_back(mi);
        }
    }
    if (!rect) return skipped("no mesh inside an atlas rect");

    // Where the texture starts, the way the atlas places it; the normal map,
    // the same block at its own resolution.
    AtlasRegion placed{{*rect}, rect->x0, rect->y0};
    detail::place_texture(placed, baked->painted, baked->scale,
                          detail::uv_coverage(*model, static_cast<int>(kAtlasSize), static_cast<int>(kAtlasSize), false));
    int diffuse_idx =
        add_texture(*model, crop_at(to_image(base), *rect, baked->scale, placed.ax, placed.ay), fd.texture_base, false);
    int normal_idx = normal ? add_texture(*model, crop_at(to_image(*normal), *rect, baked->normal_scale, placed.ax, placed.ay),
                                          fd.texture_normal, true)
                            : -1;
    bake_see_through(*model, to_image(base), baked->scale, normal ? &*normal : nullptr, baked->normal_scale, placed);
    detail::cut_surfaces(*model, armor_meshes, *rect);
    for (size_t mi : armor_meshes) {
        ModelMeshCPU& mesh = model->meshes[mi];
        for (auto& v : mesh.vertices) {
            v.u = wrap_uv(v.u);
            v.v = wrap_uv(v.v);
            remap_uv(v.u, v.v, *rect);
        }
        if (mesh.materialIndex < model->materials.size()) {
            ModelMaterialCPU& mat = model->materials[mesh.materialIndex];
            mat.diffuseTex = diffuse_idx;
            mat.normalTex = normal_idx;
            mat.diffuseUv = mat.normalUv = 0;
            mat.extraTextures.clear();  // their UVs addressed the atlas, which no longer exists
        }
    }

    PieceExportResult r;
    r.status = "armor";
    r.dyed_channels = dyed;
    r.undyed_channels = undyed;
    r.mesh = fd.mesh_base;
    r.texture_base = fd.texture_base;
    return write(*model, glb_path, r);
}

} // namespace

PieceExportResult export_undergarment(const PieceContext& ctx, uint64_t token, const std::string& glb_path) {
    const composite::CompositeRace* race = ctx.comp ? ctx.comp->race(ctx.race_key) : nullptr;
    if (!race) return skipped("no appearance for " + ctx.race_key);
    auto it = race->file_data.find(token);
    if (it == race->file_data.end()) return skipped("none for " + ctx.race_key);
    character::ManifestPiece undergarment;
    undergarment.dyes = underwear_dyes(ctx.race_key, first_skin_colour(ctx.race_key));
    PieceExportResult r = export_armor(ctx, undergarment, it->second, glb_path);
    if (r.ok) r.status = "undergarment";
    return r;
}

PieceExportResult export_piece(const PieceContext& ctx, const character::ManifestPiece& piece,
                               const std::string& glb_path) {
    if (piece.status == character::PieceStatus::NoSkin || piece.skin_id == 0) return skipped("no skin");

    // Armor goes through the Composite. The skin type decides, not the token:
    // weapons carry unrelated data in the same field (skin 11871 has 1 there).
    // With no API skin type, a token the Composite knows still counts as armor.
    // Manifests saved before skin_type existed still mark armor by its weight class.
    const bool armor = piece.skin_type == "Armor" || (piece.skin_type.empty() && !piece.weight_class.empty());
    if (piece.skin_token != 0 && (armor || piece.skin_type.empty())) {
        const composite::CompositeRace* race = ctx.comp ? ctx.comp->race(ctx.race_key) : nullptr;
        if (race) {
            auto it = race->file_data.find(piece.skin_token);
            if (it != race->file_data.end()) return export_armor(ctx, piece, it->second, glb_path);
        }
        if (armor) return skipped("no appearance for " + ctx.race_key);
    }
    if (armor) return skipped("no appearance token (rebuild the content map)");

    if (piece.file_ids.empty()) return skipped("no skin");
    uint32_t file = 0;
    std::optional<ModelPreview> model =
        detail::load_piece_model(piece, ctx.race_key, file, [&](uint32_t id) { return load_model(*ctx.dat, id); });
    if (!model) return skipped("model failed to load");
    if (piece.slot == "Backpack") apply_manifest_dyes(*model, piece.dyes);
    PieceExportResult r;
    r.status = "model";
    r.mesh = file;
    if (!ctx.keep_far_copies) r.far_copies = exportgltf::leave_out_far_copies(*model).meshes;
    return write(*model, glb_path, r);
}

uint32_t piece_model_file(const character::ManifestPiece& piece, const std::string& race_key) {
    if (piece.file_ids.empty()) return 0;
    if (piece.slot == "Backpack" && piece.skin_id)
        if (const uint32_t tagged = cmap::back_model(piece.skin_id, race_key)) return tagged;
    return piece.file_ids[0];
}

namespace detail {

std::optional<ModelPreview> load_piece_model(const character::ManifestPiece& piece, const std::string& race_key,
                                             uint32_t& file,
                                             const std::function<std::optional<ModelPreview>(uint32_t)>& load) {
    file = piece_model_file(piece, race_key);
    if (!file) return std::nullopt;
    std::vector<uint32_t> tried{file};
    std::optional<ModelPreview> m = load(file);
    // An item whose own file is damaged still shows: 32 more tries at most.
    for (size_t i = 0; (!m || m->meshes.empty()) && i < piece.file_ids.size() && tried.size() <= 32; ++i) {
        const uint32_t next = piece.file_ids[i];
        if (std::find(tried.begin(), tried.end(), next) != tried.end()) continue;
        tried.push_back(next);
        if (std::optional<ModelPreview> other = load(next); other && !other->meshes.empty()) {
            file = next;
            return other;
        }
    }
    return m;
}

} // namespace detail

} // namespace castlemist::ripper
