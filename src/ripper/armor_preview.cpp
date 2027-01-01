#include "castlemist/ripper/armor_preview.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/see_through.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/dye.h"
#include "castlemist/ripper/look.h"
#include "internal.h"

namespace castlemist::ripper {

namespace {

constexpr int kAtlas = 1024;

/// The Composite file of one archive, indexed by armor mesh fileId. Parsed on
/// first use and kept: it is a few MB and the same for every armor model.
struct CompositeIndex {
    std::string dat_path;
    uint64_t mft_offset = 0;  // a patched archive keeps its path
    size_t entries = 0;
    std::optional<composite::Composite> comp;
    std::unordered_map<uint32_t, std::pair<const composite::CompositeFileData*, const composite::BlitRectSet*>> by_mesh;
    /// Every part, bare body, face, hair and ears included (build_part_preview).
    std::unordered_map<uint32_t, std::pair<const composite::CompositeFileData*, const composite::BlitRectSet*>> by_mesh_all;
};

/// Any thread. Hold it for as long as what it points at is used: another archive replaces it.
std::shared_ptr<const CompositeIndex> composite_index(Gw2Dat& dat) {
    static std::mutex m;
    static std::shared_ptr<const CompositeIndex> kept;
    std::lock_guard<std::mutex> lock(m);   // a second caller waits for the one parse
    if (kept && kept->dat_path == dat.file_info.file_path && kept->mft_offset == dat.dat_header.mft_offset &&
        kept->entries == dat.mft_data_list.size())
        return kept;
    auto idx = std::make_shared<CompositeIndex>();
    idx->dat_path = dat.file_info.file_path;
    idx->mft_offset = dat.dat_header.mft_offset;
    idx->entries = dat.mft_data_list.size();
    idx->comp = load_composite(dat);
    if (idx->comp)
        for (const composite::CompositeRace& race : idx->comp->races)
            for (const auto& [token, fd] : race.file_data) {
                const composite::BlitRectSet* set =
                    fd.blit_set < idx->comp->blit_sets.size() ? &idx->comp->blit_sets[fd.blit_set] : nullptr;
                for (uint32_t mesh : {fd.mesh_base, fd.mesh_overlap})
                    if (mesh) {
                        idx->by_mesh_all.try_emplace(mesh, &fd, set);
                        if (fd.type >= 8) idx->by_mesh.try_emplace(mesh, &fd, set);  // bare body, face, hair, ears: not armor
                    }
            }
    kept = std::move(idx);
    return kept;
}

// A real alpha cut-out: a minority of texels below the game's 0.25 threshold
// (the same test the piece export applies).
bool alpha_cuts(const ModelTextureCPU& t) {
    size_t n = t.rgba.size() / 4, low = 0;
    for (size_t i = 0; i < n; ++i) low += t.rgba[i * 4 + 3] < 64;
    return n && low > n / 100 && low < n * 95 / 100;
}

ModelTextureCPU to_texture(ImageRgba im, uint32_t file_id, bool is_normal, bool cutout) {
    ModelTextureCPU t;
    t.fileId = file_id;
    t.width = im.w;
    t.height = im.h;
    t.rgba = std::move(im.px);
    t.fmt = is_normal ? "baked normal" : "baked diffuse";
    t.channels = is_normal ? "RGB" : "RGBA";
    t.isNormal = is_normal;
    t.hasCutout = cutout;
    return t;
}

/// The atlas colour around a UV point (3x3 texels, wrapped), RGB in 0..1.
std::array<float, 3> swatch(const ModelTextureCPU& atlas, float u, float v) {
    std::array<float, 3> c{};
    const int cx = static_cast<int>(u * static_cast<float>(atlas.width));
    const int cy = static_cast<int>(v * static_cast<float>(atlas.height));
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const int x = ((cx + dx) % atlas.width + atlas.width) % atlas.width;
            const int y = ((cy + dy) % atlas.height + atlas.height) % atlas.height;
            const uint8_t* p = &atlas.rgba[(static_cast<size_t>(y) * atlas.width + x) * 4];
            for (int k = 0; k < 3; ++k) c[k] += p[k] / (255.0f * 9.0f);
        }
    return c;
}

/// A `dyedot` material (spikes, emblems, trims added over armor) maps its own
/// grey detail texture and reads the atlas only at up to three swatch points
/// -- its dyedot / dyedotb / dyedotc constants, small squares painted into the
/// piece's base texture -- to colour it where its dyedotmask's R / G / B say.
/// The game shader does that per pixel; the reconstruction shader cannot, so
/// the colours are baked into a copy of the detail texture, which becomes the
/// material's diffuse on the detail's own UV set. Holographic parts (kHolographicAmat:
/// one dot, no mask) are that colour all over; their shader works with the hue alone
/// -- the swatch at length 1 -- squared. Some 70 other materials have one dot and no
/// mask too, but use it their own way: they keep their texture as authored.
constexpr uint32_t kHolographicAmat = 1709900;
using detail::is_dyedot;

} // namespace

bool detail::bake_dyedot(ModelPreview& model, ModelMaterialCPU& mat, const ModelTextureCPU& atlas) {
    std::array<std::optional<std::array<float, 3>>, 3> dots;
    for (const auto& [name, v] : mat.namedConstantVectors) {
        const int ch = name == "dyedot" ? 0 : name == "dyedotb" ? 1 : name == "dyedotc" ? 2 : -1;
        if (ch >= 0) dots[static_cast<size_t>(ch)] = swatch(atlas, v[0], v[1]);
    }
    if (!dots[0] && !dots[1] && !dots[2]) return false;
    const int detail = mat.diffuseTex;  // the detail layer, what the area heuristic picked
    int mask = -1;
    for (const auto& ex : mat.extraTextures)
        if (ex.role == "dyedotmask" && ex.uvIndex == mat.diffuseUv) mask = ex.texIndex;
    const bool whole = mask < 0 && mat.materialFile == kHolographicAmat && dots[0] && !dots[1] && !dots[2];
    if (detail < 0 || (mask < 0 && !whole)) return false;

    ModelTextureCPU out = model.textures[static_cast<size_t>(detail)];
    if (whole) {
        std::array<float, 3> hue = *dots[0];
        for (float& h : hue) h = std::max(h, 0.001f);
        const float length = std::sqrt(hue[0] * hue[0] + hue[1] * hue[1] + hue[2] * hue[2]);
        for (size_t i = 0; i + 3 < out.rgba.size(); i += 4)
            for (size_t k = 0; k < 3; ++k) {
                const float h = hue[k] / length;
                out.rgba[i + k] = static_cast<uint8_t>(std::lround(static_cast<float>(out.rgba[i + k]) * h * h));
            }
    } else {
        ImageRgba m = detail::to_image(model.textures[static_cast<size_t>(mask)]);
        if (m.w != out.width || m.h != out.height) m = resize_bilinear(m, out.width, out.height);
        for (size_t i = 0; i + 3 < out.rgba.size(); i += 4) {
            for (size_t ch = 0; ch < 3; ++ch) {
                if (!dots[ch]) continue;
                const float w = m.px[i + ch] / 255.0f;
                if (w <= 0.0f) continue;
                // The detail is grey around 0.66: it shades the swatch colour.
                for (size_t k = 0; k < 3; ++k) {
                    const float d = out.rgba[i + k] / 255.0f;
                    const float dyed = std::min(1.0f, (*dots[ch])[k] * d * 1.5f);
                    out.rgba[i + k] = static_cast<uint8_t>(std::lround(255.0f * (d + (dyed - d) * w)));
                }
            }
        }
    }
    out.fileId = 0xC0000000u | mat.index;  // synthetic: the glTF writer dedups textures by fileId
    out.fmt = "baked dyedot";
    mat.diffuseTex = static_cast<int>(model.textures.size());
    model.textures.push_back(std::move(out));
    return true;
}

namespace {

bool samples_atlas(const ModelPreview& model) {
    for (const ModelMaterialCPU& mat : model.materials)
        if (mat.atlasDiffuseUv >= 0 || mat.atlasNormalUv >= 0) return true;
    for (const GameMaterial& gm : model.gameMaterials)
        for (const GameSamplerCPU& s : gm.samplers)
            if (s.atlas) return true;
    return false;
}

} // namespace

std::set<uint32_t> skin_material_files(const ModelPreview& body) {
    std::set<uint32_t> out;
    for (const ModelMeshCPU& mesh : body.meshes)
        if (mesh.materialIndex < body.materials.size() && body.materials[mesh.materialIndex].materialFile)
            out.insert(body.materials[mesh.materialIndex].materialFile);
    return out;
}

bool is_scalp_mesh(const ModelPreview& hair, const ModelMeshCPU& mesh, const std::set<uint32_t>& skin_files,
                   const std::vector<composite::BlitRect>& face) {
    if (mesh.materialIndex >= hair.materials.size() || !skin_files.count(hair.materials[mesh.materialIndex].materialFile))
        return false;
    size_t on_face = 0;
    for (const auto& [u, v] : detail::wrapped_uvs(mesh)) {
        const float x = u * kAtlas, y = v * kAtlas;
        on_face += std::any_of(face.begin(), face.end(), [&](const composite::BlitRect& r) {
            return x >= static_cast<float>(r.x0) && x <= static_cast<float>(r.x1) && y >= static_cast<float>(r.y0) &&
                   y <= static_cast<float>(r.y1);
        });
    }
    return on_face * 2 > mesh.vertices.size();
}

std::vector<character::ManifestDye> default_preview_dyes() {
    std::vector<character::ManifestDye> dyes;
    for (int slot = 0; slot < 4; ++slot) {
        character::ManifestDye d;
        d.slot = slot;
        d.color_id = 1;
        d.color_name = "Dye Remover";
        d.material = "cloth";
        d.shift = character::DyeShift{15.0f, 1.25f, 38.0f, 0.28125f, 1.4453125f};  // the API's cloth shift
        d.rgb = apply_dye(dye_matrix(*d.shift), {128, 26, 26});               // cmap::Palette::base
        d.known = true;
        dyes.push_back(d);
    }
    return dyes;
}

const cmap::Palette* dye_palette() {
    constexpr uint32_t kEveryDyePalette = 82;  // docs/research/gw2-armor-skins-and-dyes.md section 6
    return cmap::built() ? cmap::palette(kEveryDyePalette) : nullptr;
}

std::array<uint8_t, 3> dye_swatch(const cmap::Palette& palette, const cmap::PaletteColor& color, int material) {
    if (color.materials.empty()) return palette.base;
    const size_t m = std::min(static_cast<size_t>(std::max(material, 0)), color.materials.size() - 1);
    return apply_dye(dye_matrix(to_dye_shift(color.materials[m])), palette.base);
}

std::vector<character::ManifestDye> preview_dyes(const std::array<DyeChoice, 4>& choices) {
    std::vector<character::ManifestDye> dyes = default_preview_dyes();
    const cmap::Palette* palette = dye_palette();
    for (size_t slot = 0; slot < 4; ++slot) {
        character::ManifestDye& d = dyes[slot];
        const DyeChoice& c = choices[slot];
        const int m = std::clamp(c.material, 0, 3);
        d.material = kDyeMaterials[m];
        if (!palette) continue;
        for (const cmap::PaletteColor& pc : palette->colors) {
            if (pc.id != c.color_id || pc.materials.empty()) continue;
            d.color_id = pc.id;
            d.color_name = color_name(pc.id);
            d.shift = to_dye_shift(pc.materials[std::min(static_cast<size_t>(m), pc.materials.size() - 1)]);
            d.rgb = dye_swatch(*palette, pc, m);
            break;
        }
    }
    return dyes;
}

namespace {

// ArmorPreviewTextures::skin_layer, by assemble.cpp's rules: @p over where the texture is solid, @p skin through the cut
// mask, and on the face only the texels the piece's meshes read that do not draw with the race's skin material.
void paint_on_skin(Gw2Dat& dat, const ModelPreview& model, const composite::CompositeFileData& fd, const composite::BlitRectSet& set,
                   const detail::BakedTextures& baked, const AtlasRegion& skin, const AtlasRegion& over, uint32_t body,
                   ArmorPreviewTextures& out) {
    ModelTextureCPU cut;
    const bool masked = !skin.rects.empty() &&
                        (baked.on_skin || (fd.mask_cut && decode_texture_full(dat, fd.mask_cut, cut) && cut.width > 0));
    if (over.rects.empty() && !masked) return;
    ImageRgba layer{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 0)};
    std::vector<composite::BlitRect> painted = over.rects;
    if (!over.rects.empty()) blit(layer, detail::to_image(baked.base), over, baked.scale);
    if (masked) {
        blit(layer, baked.on_skin ? *baked.on_skin : with_mask_alpha(detail::to_image(baked.base), detail::to_image(cut)), skin, baked.scale);
        painted.insert(painted.end(), skin.rects.begin(), skin.rects.end());
    }
    std::optional<std::vector<uint8_t>> used;
    for (size_t i = 0; i < painted.size(); ++i) {
        const composite::BlitRect& r = painted[i];
        (i < over.rects.size() ? out.solid_rects : out.skin_rects).push_back({r.x0, r.y0, r.x1, r.y1});
        bool face = false;
        for (const size_t slot : {kFaceSlot, kBeardSlot})
            for (const composite::BlitRect& q : slot_rects(set, slot))
                face = face || (q.x0 == r.x0 && q.y0 == r.y0 && q.x1 == r.x1 && q.y1 == r.y1);
        if (!face) continue;
        if (!used) {
            ModelPreview own;
            const std::shared_ptr<ModelPreview> bare = body ? load_model_by_fileid(dat, body, false) : nullptr;
            if (bare) {
                const std::set<uint32_t> files = skin_material_files(*bare);
                own.materials = model.materials;
                for (const ModelMeshCPU& mesh : model.meshes)   // a flame reads no atlas, whatever its UVs say
                    if (mesh.materialIndex < own.materials.size() && own.materials[mesh.materialIndex].atlasDiffuseUv >= 0 &&
                        !files.count(own.materials[mesh.materialIndex].materialFile))
                        own.meshes.push_back(mesh);
            }
            used = detail::uv_coverage(own, kAtlas, kAtlas, false, true);
        }
        for (uint32_t y = r.y0; y < std::min<uint32_t>(r.y1, kAtlas); ++y)
            for (uint32_t x = r.x0; x < std::min<uint32_t>(r.x1, kAtlas); ++x)
                if (const size_t at = static_cast<size_t>(y) * kAtlas + x; !(*used)[at]) layer.px[at * 4 + 3] = 0;
    }
    out.skin_layer = to_texture(std::move(layer), fd.texture_base, false, false);
}

std::optional<ArmorPreviewTextures> build_preview(Gw2Dat& dat, uint32_t mft_index, const ModelPreview& model,
                                                  const std::vector<character::ManifestDye>& dyes, bool any_part,
                                                  const std::optional<ColorMatrix>& skin = std::nullopt, uint32_t body = 0,
                                                  const PieceOf& of = {}) {
    if (!samples_atlas(model)) return std::nullopt;
    const std::shared_ptr<const CompositeIndex> idx = composite_index(dat);
    const auto& by_mesh = any_part ? idx->by_mesh_all : idx->by_mesh;
    const composite::CompositeFileData* fd = nullptr;
    const composite::BlitRectSet* set = nullptr;
    const std::vector<uint32_t> file_ids = get_by_file_id(dat, mft_index + 1);
    if (of.token && idx->comp)
        if (const composite::CompositeRace* race = idx->comp->race(of.race))
            if (const composite::CompositeFileData* named = idx->comp->piece(*race, of.token);
                named && std::any_of(file_ids.begin(), file_ids.end(), [&](uint32_t f) {
                    return f && (f == named->mesh_base || f == named->mesh_overlap);
                })) {
                fd = named;
                set = fd->blit_set < idx->comp->blit_sets.size() ? &idx->comp->blit_sets[fd->blit_set] : nullptr;
            }
    for (uint32_t file_id : file_ids) {
        if (fd) break;
        auto it = by_mesh.find(file_id);
        if (it == by_mesh.end()) continue;
        fd = it->second.first;
        set = it->second.second;
        break;
    }
    if (!fd) return std::nullopt;

    std::optional<character::DyeShift> skin_colour = of.skin;
    if (!skin_colour && (fd->flags & composite::kSkinColorChannel) && idx->comp)
        for (const composite::CompositeRace& r : idx->comp->races)
            if (const auto it = r.file_data.find(fd->token); it != r.file_data.end() && it->second.mesh_base == fd->mesh_base && !skin_colour)
                skin_colour = first_skin_colour(r.name);
    std::optional<detail::BakedTextures> baked = detail::bake_part(dat, *fd, detail::piece_dyes(*fd, dyes, skin_colour), skin, of.colours_only);
    if (!baked) return std::nullopt;
    ArmorPreviewTextures out;
    out.dyed_channels = baked->dyed;
    for (size_t i = 0; i < 4; ++i) out.channels[i] = fd->offers_dye(i);
    const bool cutout = alpha_cuts(baked->base);

    // Where the atlas puts the piece: the rects the UVs of the meshes that
    // sample it fall in -- leaving out `dyedot` materials, which map their own
    // detail texture over the whole 0..1 UV0 range and read the atlas only at
    // swatch points; their UVs would drag the anchor to the atlas origin.
    std::vector<std::pair<float, float>> uvs;
    for (const ModelMeshCPU& mesh : model.meshes) {
        if (mesh.materialIndex >= model.materials.size()) continue;
        const ModelMaterialCPU& mat = model.materials[mesh.materialIndex];
        if (mat.atlasDiffuseUv < 0 || is_dyedot(mat)) continue;
        auto w = detail::wrapped_uvs(mesh);
        uvs.insert(uvs.end(), w.begin(), w.end());
    }
    AtlasRegion region = set ? region_for(*set, uvs) : AtlasRegion{};
    // Armor by the blit set's slots, as assemble.cpp lays it out. Its UVs alone are no guide: a gauntlet's
    // overlap mesh has a few on the coat, and boots' rects without one of them can fit another corner better.
    // 2026-12-29: a piece all of `dyedot` materials has no UVs to go by and still lies in the atlas (the Decade's
    // Path boots drew nothing: the feet were gone).
    bool by_slots = false;
    AtlasRegion on_skin, over_skin;   // PieceRegions::skin and ::over
    if (set && (uvs.empty() || !region.rects.empty()) && fd->token != composite::kUndergarmentTopToken &&
        fd->token != composite::kUndergarmentBottomToken) {
        PieceRegions slots = piece_regions(*set, fd->type, fd->hide_flags, fd->skin_flags, {}, baked->base.width,
                                           baked->base.height, baked->scale, fd->mesh_overlap != 0);
        by_slots = !slots.paint.rects.empty();
        if (by_slots) {
            region = std::move(slots.paint);
            on_skin = std::move(slots.skin);
            over_skin = std::move(slots.over);
        }
    }
    if (region.rects.empty()) {
        // Self-textured: the piece's own texture on its own UVs.
        out.diffuse = to_texture(detail::to_image(baked->base), fd->texture_base, false, cutout);
        if (baked->normal) out.normal = to_texture(detail::to_image(*baked->normal), fd->texture_normal, true, false);
        return out;
    }
    const bool underwear = fd->token == composite::kUndergarmentTopToken || fd->token == composite::kUndergarmentBottomToken;
    // On a character the skin around underwear is the body's own (assemble.cpp).
    for (const composite::BlitRect& r : any_part && underwear ? split_skin(region.rects, *set).first : region.rects)
        out.rects.push_back({r.x0, r.y0, r.x1, r.y1});
    out.by_slots = by_slots;
    if (!by_slots)
        detail::place_texture(region, baked->painted, baked->scale,
                              detail::uv_coverage(model, kAtlas, kAtlas, false));
    out.anchor = {region.ax, region.ay};
    if (std::getenv("GW2_TEXDBG"))
        std::fprintf(stderr, "[armor] mesh=%u texture=%u '%s' rects=%zu anchor=(%u,%u) scale=%.2f\n", fd->mesh_base,
                     fd->texture_base, set->name.c_str(), region.rects.size(), region.ax, region.ay, baked->scale);
    // The piece is alone in this atlas, so its whole texture is drawn, not just
    // what its rects keep: the swatches a `dyedot` material reads can sit
    // outside them, and so can texels a filtered edge samples.
    auto footprint = [&](const ModelTextureCPU& t, float scale) {
        const auto ext = [&](uint32_t from, int px) {
            return std::min<uint32_t>(kAtlas, from + static_cast<uint32_t>(std::lround(scale * static_cast<float>(px))));
        };
        return AtlasRegion{{composite::BlitRect{region.ax, region.ay, ext(region.ax, t.width), ext(region.ay, t.height)}},
                           region.ax, region.ay};
    };
    // Opaque mid-grey around the piece, so a stray texel reads as surface
    // rather than a hole.
    ImageRgba diffuse{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 128)};
    for (size_t i = 3; i < diffuse.px.size(); i += 4) diffuse.px[i] = 255;
    blit(diffuse, detail::to_image(baked->base), footprint(baked->base, baked->scale), baked->scale);
    out.diffuse = to_texture(std::move(diffuse), fd->texture_base, false, cutout);
    if (baked->normal) {
        // Flat tangent-space normal (0, 0, 1) around the piece.
        ImageRgba normal{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 255)};
        for (size_t i = 0; i < normal.px.size(); i += 4) normal.px[i] = normal.px[i + 1] = 128;
        blit(normal, detail::to_image(*baked->normal), footprint(*baked->normal, baked->normal_scale), baked->normal_scale);
        out.normal = to_texture(std::move(normal), fd->texture_normal, true, false);
    }
    if (any_part && !of.colours_only) paint_on_skin(dat, model, *fd, *set, *baked, on_skin, over_skin, body, out);
    return out;
}

} // namespace

std::optional<ArmorPreviewTextures> build_armor_preview(Gw2Dat& dat, uint32_t mft_index, const ModelPreview& model,
                                                        const std::vector<character::ManifestDye>& dyes) {
    return build_preview(dat, mft_index, model, dyes, false);
}

std::optional<ArmorPreviewTextures> build_part_preview(Gw2Dat& dat, uint32_t mft_index, const ModelPreview& model,
                                                       const std::vector<character::ManifestDye>& dyes,
                                                       const std::optional<ColorMatrix>& skin, uint32_t body, const PieceOf& of) {
    return build_preview(dat, mft_index, model, dyes, true, skin, body, of);
}

void apply_armor_preview(ModelPreview& model, const ArmorPreviewTextures& tex, std::vector<uint32_t>* later) {
    for (const ModelTextureCPU& t : model.textures)
        if (t.fileId == tex.diffuse.fileId && t.fmt == tex.diffuse.fmt) return;  // already applied
    const int diffuse = static_cast<int>(model.textures.size());
    model.textures.push_back(tex.diffuse);
    int normal = -1;
    if (tex.normal) {
        normal = static_cast<int>(model.textures.size());
        model.textures.push_back(*tex.normal);
    }
    // Particle clouds draw their sprites with their material's reconstruction
    // diffuse: those keep their own texture (a flame, a glow), not atlas patches.
    std::set<uint32_t> sprite_mats;
    for (const ParticleCloudCPU& c : model.clouds) sprite_mats.insert(c.materialIndex);
    for (size_t mi = 0; mi < model.materials.size(); ++mi) {
        ModelMaterialCPU& mat = model.materials[mi];
        if (sprite_mats.count(static_cast<uint32_t>(mi))) continue;
        if (mat.atlasDiffuseUv >= 0 && detail::bake_dyedot(model, mat, tex.diffuse)) continue;
        if (mat.atlasDiffuseUv >= 0) {
            // The atlas is the base colour; whatever the area heuristic picked
            // instead (a tiling detail layer on another UV set) stays a layer.
            if (mat.diffuseTex >= 0 && mat.diffuseTex != diffuse) {
                ModelMaterialCPU::ExtraTexture ex;
                ex.texIndex = mat.diffuseTex;
                ex.uvIndex = mat.diffuseUv;
                ex.fileId = model.textures[static_cast<size_t>(mat.diffuseTex)].fileId;
                bool listed = false;
                for (const auto& e : mat.extraTextures) listed |= e.texIndex == ex.texIndex;
                if (!listed) mat.extraTextures.push_back(ex);
            }
            mat.diffuseTex = diffuse;
            mat.diffuseUv = static_cast<uint8_t>(mat.atlasDiffuseUv);
        }
        if (mat.atlasNormalUv >= 0 && normal >= 0) {
            mat.normalTex = normal;
            mat.normalUv = static_cast<uint8_t>(mat.atlasNormalUv);
        }
    }
    for (GameMaterial& gm : model.gameMaterials)
        for (GameSamplerCPU& s : gm.samplers) {
            const int t = s.atlas == 1 ? diffuse : s.atlas == 2 ? normal : -1;
            if (t < 0) continue;
            s.gameTex = t;
            s.global = 0;
        }
    if (later) *later = castlemist::extract::surfaces_to_bake(model);
    else castlemist::extract::bake_surfaces(model, &tex.diffuse, tex.normal ? &*tex.normal : nullptr);
}

} // namespace castlemist::ripper
