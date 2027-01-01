#include "internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>

#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/dye.h"

namespace castlemist::ripper::detail {
namespace {

// A real alpha cut-out: a minority of texels below the game's 0.25 threshold.
bool alpha_cuts(const ImageRgba& im) {
    size_t n = im.px.size() / 4, low = 0;
    for (size_t i = 0; i < n; ++i) low += im.px[i * 4 + 3] < 64;
    return n && low > n / 100 && low < n * 95 / 100;
}

} // namespace

void add_cloth_meshes(ModelPreview& m) {
    // In-game the cloth pieces ARE drawn: hair fronds, cape tails, skirt flaps
    // hang from the static mesh as simulated cloth (the frond style: a 402-vert
    // static mesh plus a 357-vert cloth piece reaching further down). Export
    // them as ordinary meshes in their authored rest shape, on the file's own
    // bone weights (ClothPieceCPU::hasWeights; docs/research/gw2-cloth-weights.md).
    // A piece without them, or naming a bone the skeleton lacks, falls back to the
    // old guess: each vertex follows the nearest vertex of the model's skinned
    // meshes. Such a mesh is labelled kGuessedCloth so the caller can say so.
    if (m.clothPieces.empty()) return;
    std::vector<const GVertex*> skinned;
    for (const ModelMeshCPU& mesh : m.meshes)
        if (mesh.hasSkin)
            for (const GVertex& v : mesh.vertices) skinned.push_back(&v);
    const size_t first = m.meshes.size();
    castlemist::extract::append_rest_cloth(m);
    for (size_t i = first; i < m.meshes.size(); ++i) {
        ModelMeshCPU& mesh = m.meshes[i];
        if (mesh.hasSkin) continue;  // its own bones: nothing to guess
        mesh.meshLabel = kGuessedCloth;
        mesh.hasSkin = !skinned.empty();
        for (GVertex& v : mesh.vertices) {
            const GVertex* best = nullptr;
            float best_d = 0;
            for (const GVertex* s : skinned) {
                const float dx = s->px - v.px, dy = s->py - v.py, dz = s->pz - v.pz;
                const float d = dx * dx + dy * dy + dz * dz;
                if (!best || d < best_d) best = s, best_d = d;
            }
            if (!best) continue;
            for (int k = 0; k < 4; ++k) {
                v.bidx[k] = best->bidx[k];
                v.bwt[k] = best->bwt[k];
            }
        }
    }
}

size_t guessed_cloth(const ModelPreview& m) {
    return static_cast<size_t>(std::count_if(m.meshes.begin(), m.meshes.end(),
                                             [](const ModelMeshCPU& mesh) { return mesh.meshLabel == kGuessedCloth; }));
}

std::string guessed_cloth_warning(const std::string& part, size_t pieces) {
    return part + ": " + std::to_string(pieces) +
           (pieces == 1 ? " cloth piece has no bone weights of its own" : " cloth pieces have no bone weights of their own") +
           " in the file; each point follows the nearest body point instead";
}

std::optional<ModelPreview> load_model(Gw2Dat& dat, uint32_t file_id, bool surfaces, const std::function<bool()>& stop, bool shapes) {
    try {
        // Against the open dat: extract_entry() would reopen it for every model.
        ModelLoadOptions lo;
        lo.parallel = true;   // one at a time here
        lo.bakeSurfaces = surfaces;
        lo.stop = stop;
        lo.blendShapes = shapes;
        if (auto m = load_model_by_fileid(dat, file_id, lo)) {
            ModelPreview out = *m;
            add_cloth_meshes(out);
            return out;
        }
    } catch (const std::exception&) {
    }
    return std::nullopt;
}

ImageRgba to_image(const ModelTextureCPU& t) { return ImageRgba{t.width, t.height, t.rgba}; }

int add_texture(ModelPreview& m, const ImageRgba& im, uint32_t file_id, bool is_normal) {
    ModelTextureCPU t;
    t.fileId = file_id;
    t.width = im.w;
    t.height = im.h;
    t.rgba = im.px;
    t.fmt = is_normal ? "baked normal" : "baked diffuse";
    t.channels = is_normal ? "RGB" : "RGBA";
    t.isNormal = is_normal;
    t.hasCutout = !is_normal && alpha_cuts(im);
    m.textures.push_back(std::move(t));
    return static_cast<int>(m.textures.size() - 1);
}

std::optional<BakedTextures> bake_part(Gw2Dat& dat, const composite::CompositeFileData& fd,
                                       const std::vector<character::ManifestDye>& manifest_dyes,
                                       const std::optional<ColorMatrix>& rest, bool preview) {
    BakedTextures out;
    // The highest resolution GW2 ships: a texture's full-size copy when there is
    // one. The Composite names the reduced entry, which the atlas draws at 2x;
    // a copy twice that size draws at 1x.
    auto scale_of = [](int exact_w, int used_w) { return used_w > 0 && exact_w > 0 ? 2.0f * exact_w / used_w : 2.0f; };
    int exact_w = 0;
    auto decode = [&](uint32_t id, ModelTextureCPU& t, int* w) {
        if (!preview) return decode_texture_full(dat, id, t, w);
        if (!decode_texture_rgba(dat, id, t)) return false;
        if (w) *w = t.width;
        return true;
    };
    if (!decode(fd.texture_base, out.base, &exact_w)) return std::nullopt;
    out.scale = scale_of(exact_w, out.base.width);
    std::array<ModelTextureCPU, 4> decoded;
    std::array<bool, 4> have{};
    int target_w = out.base.width, target_h = out.base.height;
    for (size_t i = 0; i < 4; ++i) {
        if (!fd.mask_dye[i] || !decode(fd.mask_dye[i], decoded[i], nullptr)) continue;
        have[i] = true;
        if (decoded[i].width > target_w) {  // a sharper mask: bake at its resolution
            target_w = decoded[i].width;
            target_h = decoded[i].height;
        }
    }
    if (target_w != out.base.width) {
        out.scale *= static_cast<float>(out.base.width) / static_cast<float>(target_w);
        ImageRgba up = resize_bilinear(to_image(out.base), target_w, target_h);
        out.base.width = up.w;
        out.base.height = up.h;
        out.base.rgba = std::move(up.px);
    }
    std::array<std::vector<uint8_t>, 4> masks;
    std::array<const std::vector<uint8_t>*, 4> mask_px{};
    std::array<std::optional<ColorMatrix>, 4> dyes{};
    for (size_t i = 0; i < 4; ++i) {
        if (!have[i]) continue;
        ModelTextureCPU& m = decoded[i];
        if (m.width != out.base.width || m.height != out.base.height)  // resize rather than drop the channel
            m.rgba = resize_bilinear(to_image(m), out.base.width, out.base.height).px;
        masks[i] = std::move(m.rgba);
        mask_px[i] = &masks[i];
    }
    for (const character::ManifestDye& d : manifest_dyes) {
        if (!d.shift || d.slot < 0 || d.slot >= 4) continue;
        dyes[static_cast<size_t>(d.slot)] = dye_matrix(*d.shift);
        (mask_px[static_cast<size_t>(d.slot)] ? out.dyed : out.undyed)++;
    }
    // Black dye leaves black texels, which place_texture() would take for the empty sheet around the piece.
    out.painted = {out.base.width, out.base.height, std::vector<uint8_t>(out.base.rgba.size(), 0)};
    for (size_t i = 0; i + 3 < out.base.rgba.size(); i += 4) {
        const uint8_t* p = &out.base.rgba[i];
        if (p[3] > 8 && (p[0] > 4 || p[1] > 4 || p[2] > 4)) std::fill_n(&out.painted.px[i], 4, uint8_t{255});
    }
    // The cut mask: on the character's own skin what keeps its own colour, on armor what it paints on skin in view.
    // A mask used as a dye's (a Sylvari's iris) is that already.
    const bool on_skin = !rest && fd.skin_flags != 0;
    std::vector<uint8_t> cut;
    if (ModelTextureCPU c; (rest || on_skin) && fd.mask_cut && std::find(fd.mask_dye.begin(), fd.mask_dye.end(), fd.mask_cut) == fd.mask_dye.end() &&
                           decode(fd.mask_cut, c, nullptr) && c.width > 0)
        cut = c.width == out.base.width && c.height == out.base.height ? std::move(c.rgba)
                                                                       : resize_bilinear(to_image(c), out.base.width, out.base.height).px;
    const std::vector<uint8_t>* cut_px = cut.empty() ? nullptr : &cut;
    bool dyes_paint = false;
    for (size_t i = 0; i < 4; ++i) dyes_paint = dyes_paint || (mask_px[i] && dyes[i]);
    if (on_skin && (cut_px || dyes_paint))
        out.on_skin = ImageRgba{out.base.width, out.base.height, paint_on_skin(out.base.rgba, mask_px, dyes, cut_px)};
    bake_dyes(out.base.rgba, out.base.width, out.base.height, mask_px, dyes, rest, rest ? cut_px : nullptr);
    if (fd.texture_normal && !preview) {
        ModelTextureCPU n;
        int normal_exact_w = 0;
        if (decode_texture_full(dat, fd.texture_normal, n, &normal_exact_w)) {
            out.normal_scale = scale_of(normal_exact_w, n.width);
            out.normal = std::move(n);
        }
    }
    return out;
}

// Marks (value 1) every atlas pixel the meshes' UV triangles cover, wrapped
// UVs; skin meshes (sampling the body's region) are skipped unless asked for.
bool is_dyedot(const ModelMaterialCPU& mat) {
    for (const auto& c : mat.namedConstantVectors)
        if (c.first == "dyedot" || c.first == "dyedotb" || c.first == "dyedotc") return true;
    return false;
}

void mark_dyedots(const ModelMaterialCPU& mat, int side, std::vector<uint8_t>& texels) {
    for (const auto& [name, v] : mat.namedConstantVectors) {
        if (name != "dyedot" && name != "dyedotb" && name != "dyedotc") continue;
        const int cx = static_cast<int>(v[0] * static_cast<float>(side)), cy = static_cast<int>(v[1] * static_cast<float>(side));
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = ((cx + dx) % side + side) % side, y = ((cy + dy) % side + side) % side;
                texels[static_cast<size_t>(y) * static_cast<size_t>(side) + static_cast<size_t>(x)] = 1;
            }
    }
}

bool own_texture(const ModelPreview& m, const ModelMeshCPU& mesh) {
    if (mesh.materialIndex >= m.materials.size()) return false;
    const ModelMaterialCPU& mat = m.materials[mesh.materialIndex];
    // 2026-12-21: a `diffuse` slot naming file 0 is the atlas, whatever else the material lists. Human female hair 75
    // and 86 (male 62, 69) list masks next to it, and one of those drew as the hair's colour: white with a black band.
    // Not a dyedot material: it reads the atlas at a few fixed points only, and draws its own detail texture.
    return mat.diffuseTex >= 0 && (mat.atlasDiffuseUv < 0 || is_dyedot(mat));
}

bool strand_map_material(uint32_t amat) {
    return amat == 16128 || amat == 1653397 || amat == 2564225 || amat == 3703349;
}

std::vector<uint8_t> uv_coverage(const ModelPreview& m, int w, int h, bool skin_meshes, bool skip_own_textured) {
    std::vector<uint8_t> cov(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    for (const ModelMeshCPU& mesh : m.meshes) {
        if (!skin_meshes && is_skin_mesh(m, mesh)) continue;
        if (skip_own_textured && own_texture(m, mesh)) continue;
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            float px[3], py[3];
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                const uint32_t vi = mesh.indices[t + k];
                if (vi >= mesh.vertices.size()) { ok = false; break; }
                px[k] = wrap_uv(mesh.vertices[vi].u) * static_cast<float>(w);
                py[k] = wrap_uv(mesh.vertices[vi].v) * static_cast<float>(h);
            }
            if (!ok) continue;
            const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
            if (std::fabs(area) < 1e-6f) continue;
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({px[0], px[1], px[2]}))));
            const int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({px[0], px[1], px[2]}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({py[0], py[1], py[2]}))));
            const int y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max({py[0], py[1], py[2]}))));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float cx = static_cast<float>(x) + 0.5f, cy = static_cast<float>(y) + 0.5f;
                    const float a = ((px[1] - cx) * (py[2] - cy) - (px[2] - cx) * (py[1] - cy)) / area;
                    const float b = ((px[2] - cx) * (py[0] - cy) - (px[0] - cx) * (py[2] - cy)) / area;
                    const float c = 1.0f - a - b;
                    if (a >= -0.01f && b >= -0.01f && c >= -0.01f) cov[static_cast<size_t>(y) * w + x] = 1;
                }
        }
    }
    return cov;
}

std::vector<character::ManifestDye> piece_dyes(const composite::CompositeFileData& fd, std::vector<character::ManifestDye> dyes,
                                               const std::optional<character::DyeShift>& skin) {
    if (!(fd.flags & composite::kSkinColorChannel)) return dyes;
    std::erase_if(dyes, [](const character::ManifestDye& d) { return d.slot == 0; });
    if (skin) {
        character::ManifestDye d;
        d.slot = 0;
        d.shift = skin;
        dyes.push_back(std::move(d));
    }
    return dyes;
}

void place_texture(AtlasRegion& region, const ImageRgba& tex, float scale, const std::vector<uint8_t>& coverage) {
    const float w = scale * static_cast<float>(tex.w), h = scale * static_cast<float>(tex.h);
    const uint32_t cx = region.ax, cy = region.ay;
    uint32_t fx = cx, fy = cy;
    fit_anchor(fx, fy, w, h);
    std::vector<std::pair<uint32_t, uint32_t>> candidates = {{cx, cy}, {fx, fy}, {fx, cy}, {cx, fy}, {0, 0}};
    // The corner of the rects without one of them: a few stray UVs in a rect left of the piece's own
    // (the male charr's loincloth) move the corner, and the texture landed 256 px beside its mesh.
    for (size_t skip = 0; region.rects.size() > 1 && skip < region.rects.size(); ++skip) {
        uint32_t x = UINT32_MAX, y = UINT32_MAX;
        for (size_t i = 0; i < region.rects.size(); ++i)
            if (i != skip) x = std::min(x, region.rects[i].x0), y = std::min(y, region.rects[i].y0);
        candidates.emplace_back(x, y);
    }
    const int n = static_cast<int>(kAtlasSize);
    // Score: of the atlas pixels the piece samples, how many land on painted texels.
    auto score = [&](uint32_t ax, uint32_t ay) {
        size_t hit = 0;
        for (const composite::BlitRect& r : region.rects)
            for (uint32_t y = r.y0; y < r.y1 && y < static_cast<uint32_t>(n); y += 2)
                for (uint32_t x = r.x0; x < r.x1 && x < static_cast<uint32_t>(n); x += 2) {
                    if (!coverage[static_cast<size_t>(y) * n + x] || x < ax || y < ay) continue;
                    const int tx = static_cast<int>(static_cast<float>(x - ax) / scale);
                    const int ty = static_cast<int>(static_cast<float>(y - ay) / scale);
                    if (tx >= tex.w || ty >= tex.h) continue;
                    const uint8_t* p = tex.px.data() + (static_cast<size_t>(ty) * tex.w + tx) * 4;
                    if (p[3] > 8 && (p[0] > 4 || p[1] > 4 || p[2] > 4)) ++hit;
                }
        return hit;
    };
    size_t best = score(cx, cy);  // the rects' corner wins ties
    for (const auto& [ax, ay] : candidates) {
        const size_t s = score(ax, ay);
        if (s > best + best / 20) {  // clearly better
            best = s;
            region.ax = ax;
            region.ay = ay;
        }
    }
}

bool is_skin_mesh(const ModelPreview& m, const ModelMeshCPU& mesh) {
    if (mesh.materialIndex >= m.materials.size()) return false;
    std::string name = m.materials[mesh.materialIndex].materialName;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
    return name.find("skin") != std::string::npos;
}

std::vector<std::pair<float, float>> wrapped_uvs(const ModelMeshCPU& mesh) {
    std::vector<std::pair<float, float>> out;
    out.reserve(mesh.vertices.size());
    for (const GVertex& v : mesh.vertices) out.push_back({wrap_uv(v.u), wrap_uv(v.v)});
    return out;
}

} // namespace castlemist::ripper::detail

namespace castlemist::ripper {

std::vector<ModelMeshCPU> cloth_meshes(const ModelPreview& model) {
    if (model.clothPieces.empty()) return {};
    ModelPreview m = model;
    detail::add_cloth_meshes(m);
    std::vector<ModelMeshCPU> out(m.meshes.begin() + static_cast<std::ptrdiff_t>(model.meshes.size()), m.meshes.end());
    const auto head = std::find_if(model.joints.begin(), model.joints.end(), [](const ModelJoint& j) { return j.name == "bone:Head"; });
    for (ModelMeshCPU& mesh : out) {
        if (mesh.hasSkin || head == model.joints.end()) continue;
        mesh.hasSkin = true;
        for (GVertex& v : mesh.vertices) {
            std::fill_n(v.bidx, 4, static_cast<uint32_t>(head - model.joints.begin()));
            std::fill_n(v.bwt, 4, 0.0f);
            v.bwt[0] = 1.0f;
        }
    }
    return out;
}

} // namespace castlemist::ripper
