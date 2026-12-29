/// @file
/// @brief The world export's decals (world_decals.h).

#include "castlemist/exportgltf/world_decals.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/world/world_scene.h"

#include "internal.h"

#include "castlemist/exportgltf/world_lods.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <tuple>
#include <utility>

namespace castlemist::exportgltf {
namespace cw = castlemist::world;

namespace {

constexpr size_t kOrderWindow = 1024;   // the earlier decals a decal is checked against
constexpr int kOverMost = 255;          // the most lifts (0.1 unit each) one gets

bool usable(const CappedTexture* t) {
    return t && t->width > 0 && t->height > 0 && !t->mips.empty() &&
           t->mips[0].size() >= static_cast<size_t>(t->width) * static_cast<size_t>(t->height) * 4;
}

/// Bilinear and wrapped, as the map window samples. 0..1 per channel.
void sample(const CappedTexture& t, float u, float v, float out[4]) {
    const float x = (u - std::floor(u)) * static_cast<float>(t.width) - 0.5f;
    const float y = (v - std::floor(v)) * static_cast<float>(t.height) - 0.5f;
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    for (int k = 0; k < 4; ++k) out[k] = 0;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const int px = (x0 + i + t.width) % t.width, py = (y0 + j + t.height) % t.height;
            const uint8_t* p = &t.mips[0][(static_cast<size_t>(py) * static_cast<size_t>(t.width) + static_cast<size_t>(px)) * 4];
            const float w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy) / 255.0f;
            for (int k = 0; k < 4; ++k) out[k] += w * p[k];
        }
}

float opacity(const cw::DecalLook& l, float colourAlpha, float mask) {
    float a = 1;
    switch (l.alpha) {
    case cw::DecalAlpha::None: break;
    case cw::DecalAlpha::Raw: a = colourAlpha; break;
    case cw::DecalAlpha::Twice: a = std::min(1.0f, 2 * colourAlpha); break;
    case cw::DecalAlpha::Step:
        a = std::clamp(3 * (l.step - 1 + std::min(1.0f, 2 * colourAlpha)), 0.0f, 1.0f);
        a = a * a * (3 - 2 * a);
        break;
    }
    return a * mask * l.fade;
}

uint8_t byte(float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); }

/// Texels the texture lays along one side of the box.
int across(int size, const cw::MapDecal& d, int set, int axis) {
    const float scale = set == 0 ? d.uvScale0[axis] : set == 1 ? d.uvScale1[axis] : 1.0f;
    return static_cast<int>(std::min(65536.0f, std::ceil(static_cast<float>(size) * std::fabs(scale))));
}

} // namespace

bool decal_picture_across(const cw::DecalLook& l) { return l.mask != 0 && l.maskUv != l.colourUv; }

std::string decal_picture_key(const cw::MapDecal& d, const cw::DecalLook& l) {
    char b[400];
    int n = std::snprintf(b, sizeof b, "%u %u %d %d %d %d %.9g %.9g %.9g %.9g %.9g", l.colour, l.mask, l.colourUv, l.maskUv,
                          static_cast<int>(l.alpha), static_cast<int>(l.blend), l.tint[0], l.tint[1], l.tint[2], l.fade, l.step);
    if (decal_picture_across(l))
        std::snprintf(b + n, sizeof b - static_cast<size_t>(n), " %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g", d.uvScale0[0],
                      d.uvScale0[1], d.uvOffset0[0], d.uvOffset0[1], d.uvScale1[0], d.uvScale1[1], d.uvOffset1[0], d.uvOffset1[1]);
    return b;
}

DecalPicture bake_decal_picture(const cw::MapDecal& d, const cw::DecalLook& l, const CappedTexture* colour,
                                const CappedTexture* mask, int maxSize) {
    DecalPicture out;
    if (l.blend == cw::DecalBlend::Relief || !usable(colour) || (l.mask && !usable(mask))) return out;
    const bool box = decal_picture_across(l);
    out.width = colour->width;
    out.height = colour->height;
    if (box) {
        const int cap = maxSize > 0 ? std::min(maxSize, kDecalPictureMax) : kDecalPictureMax;
        out.width = std::clamp(std::max(across(colour->width, d, l.colourUv, 0), across(mask->width, d, l.maskUv, 0)), 4, cap);
        out.height = std::clamp(std::max(across(colour->height, d, l.colourUv, 1), across(mask->height, d, l.maskUv, 1)), 4, cap);
    }
    out.rgba.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4);
    uint8_t* p = out.rgba.data();
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x, p += 4) {
            const float at[2] = {(static_cast<float>(x) + 0.5f) / static_cast<float>(out.width),
                                 (static_cast<float>(y) + 0.5f) / static_cast<float>(out.height)};
            float cu[2] = {at[0], at[1]}, mu[2] = {at[0], at[1]}, c[4], m[4] = {1, 1, 1, 1};
            if (box) {
                cw::decal_uv(d, l.colourUv, at, cu);
                cw::decal_uv(d, l.maskUv, at, mu);
            }
            sample(*colour, cu[0], cu[1], c);
            if (l.mask) sample(*mask, mu[0], mu[1], m);
            float rgb[3], a = opacity(l, c[3], m[0]);
            for (int k = 0; k < 3; ++k) rgb[k] = std::clamp(c[k] * l.tint[k], 0.0f, 1.0f);
            if (l.blend == cw::DecalBlend::Additive) {
                // glTF has no additive blend. The light goes in the opacity: black adds nothing and shows nothing,
                // and colour x opacity is still what the game adds.
                const float light = std::max({rgb[0], rgb[1], rgb[2]});
                if (light > 0)
                    for (float& v : rgb) v /= light;
                a *= light;
            }
            for (int k = 0; k < 3; ++k) p[k] = byte(rgb[k]);
            p[3] = byte(a);
        }
    return out;
}

CellMesh decal_cell_mesh(const cw::MapDecal& d, const cw::DecalLook& l, const cw::DecalMesh& m, const cw::Cell& c, float lift) {
    CellMesh out;
    const cw::DecalAxes ax = cw::decal_axes(d);
    const int set = decal_picture_across(l) ? 2 : l.colourUv;
    out.pos.reserve(m.pos.size());
    out.uv.resize(m.raw.size());
    for (size_t v = 0; v < m.vertices(); ++v) {
        for (int r = 0; r < 3; ++r) out.pos.push_back(m.pos[v * 3 + r] + ax.n[r] * lift - c.origin[r]);
        cw::decal_uv(d, set, &m.raw[v * 2], &out.uv[v * 2]);
    }
    out.nrm = m.nrm;
    out.idx = m.idx;
    return out;
}

std::vector<DecalOrder> decal_draw_order(const cw::WorldScene& s) {
    const auto& ds = s.extras.decals.decals;
    const auto& looks = s.extras.decalLooks;
    std::vector<DecalOrder> out;
    for (uint32_t k = 0; k < ds.size() && k < looks.size(); ++k)
        if (looks[k].ok && cw::decal_skip(ds[k]) == cw::DecalSkip::None) out.push_back({k, 0});
    const auto key = [&](const DecalOrder& o) {
        const cw::DecalLook& l = looks[o.decal];
        return std::tuple(l.sortOrder, ds[o.decal].material, l.colour, l.mask, o.decal);
    };
    std::sort(out.begin(), out.end(), [&](const DecalOrder& a, const DecalOrder& b) { return key(a) < key(b); });
    const auto radius = [](const cw::MapDecal& d) {
        return std::sqrt(d.extents[0] * d.extents[0] + d.extents[1] * d.extents[1] + d.extents[2] * d.extents[2]);
    };
    for (size_t i = 0; i < out.size(); ++i) {
        const cw::MapDecal& a = ds[out[i].decal];
        // Newest first, and not all of them: a broken file can hold 200,000. No map has kOrderWindow drawn decals.
        for (size_t j = i; j-- > 0 && i - j <= kOrderWindow && out[i].over < kOverMost;) {
            const cw::MapDecal& b = ds[out[j].decal];
            const float reach = radius(a) + radius(b);
            float d2 = 0;
            for (int r = 0; r < 3; ++r) d2 += (a.position[r] - b.position[r]) * (a.position[r] - b.position[r]);
            if (d2 < reach * reach) out[i].over = std::min(kOverMost, std::max(out[i].over, out[j].over + 1));
        }
    }
    return out;
}

DecalExport export_world_decals(const DecalStage& in) {
    DecalExport out;
    out.nodes.resize(in.cells.size());
    out.index.resize(in.cells.size());
    const cw::WorldScene& scene = in.scene;
    const auto& list = scene.extras.decals.decals;
    if (list.empty()) return out;
    const auto usable_look = [&](size_t k) { return k < scene.extras.decalLooks.size() && scene.extras.decalLooks[k].ok; };
    out.node.resize(list.size());
    out.picture.resize(list.size());
    std::map<uint64_t, size_t> idCount;
    for (const auto& d : list) ++idCount[d.id];
    for (size_t k = 0; k < list.size(); ++k) {
        const auto& d = list[k];
        out.node[k] = (d.id && idCount[d.id] == 1) ? "Decal_" + std::to_string(d.id) : "Decal_i" + std::to_string(k);
        const cw::DecalSkip skip = cw::decal_skip(d);
        if (skip == cw::DecalSkip::Hidden) ++out.hidden;
        else if (skip == cw::DecalSkip::NoSurface) ++out.noSurface;
        else if (skip != cw::DecalSkip::None || !usable_look(k)) ++out.unknown;
    }

    struct Item { DecalOrder at; size_t cell; std::string key; };
    std::vector<Item> items;
    std::map<std::string, std::pair<uint32_t, std::string>> pictures;   // key -> a decal with it, its file in textures/gen
    std::vector<char> wanted(list.size(), 0);
    for (const DecalOrder& o : decal_draw_order(scene)) {
        const auto& d = list[o.decal];
        size_t cell = 0;
        for (; cell < in.cells.size(); ++cell) {
            const cw::Cell& c = in.cells[cell];
            if (c.all || (d.position[0] >= c.rect[0] && d.position[0] < c.rect[2] && d.position[1] >= c.rect[1] &&
                          d.position[1] < c.rect[3]))
                break;
        }
        if (cell == in.cells.size()) { ++out.outside; continue; }
        const cw::DecalLook& look = scene.extras.decalLooks[o.decal];
        if (look.blend == cw::DecalBlend::Relief) { ++out.relief; continue; }
        items.push_back({o, cell, decal_picture_key(d, look)});
        pictures.try_emplace(items.back().key, o.decal, std::string());
        wanted[o.decal] = 1;
    }

    // The meshes: the terrain first, then every placement of the props they name, model by model.
    std::vector<cw::DecalMesh> meshes(list.size());
    std::vector<std::vector<float>> tris(list.size());
    in.parallel(items.size(), [&](size_t i) {
        const uint32_t k = items[i].at.decal;
        if (!(list[k].flags & cw::kDecalNoTerrain)) cw::decal_terrain_triangles(scene.terrain, list[k], tris[k]);
    });
    const std::vector<cw::DecalOnProp>& on = scene.extras.decalProps;   // sorted by model
    // Not on a prop outside the kept cells: its decal would hang in the air where the prop is missing.
    std::vector<char> kept(scene.props.size(), 0);
    for (const cw::Cell& c : in.cells)
        for (uint32_t p : c.props) kept[p] = 1;
    const auto prints = [&](const cw::DecalOnProp& o) { return wanted[o.decal] && kept[o.prop]; };
    std::vector<std::pair<size_t, size_t>> models;
    for (size_t a = 0, b = 0; a < on.size(); a = b) {
        bool any = false;
        for (b = a; b < on.size() && on[b].model == on[a].model; ++b) any = any || prints(on[b]);
        if (any) models.push_back({a, b});
    }
    // Per model, joined in order after: the same files every run.
    std::vector<std::vector<std::pair<uint32_t, std::vector<float>>>> parts(models.size());
    std::atomic<size_t> modelsFailed{0};
    in.parallel(models.size(), [&](size_t i) {
        const uint32_t mi = on[models[i].first].model;
        const auto m = in.source.load(mi, scene.models[mi].fileId);
        if (!m) { ++modelsFailed; return; }
        std::vector<uint64_t> clips;   // of the placements it prints on
        for (size_t p = models[i].first; p < models[i].second; ++p)
            if (const uint64_t c = scene.props[on[p].prop].animSequence; prints(on[p]) && std::find(clips.begin(), clips.end(), c) == clips.end())
                clips.push_back(c);
        keep_placed_parts(*m, clips);
        for (size_t p = models[i].first; p < models[i].second; ++p) {
            if (!prints(on[p])) continue;
            if (parts[i].empty() || parts[i].back().first != on[p].decal) parts[i].push_back({on[p].decal, {}});
            cw::decal_model_triangles(*m, scene.props[on[p].prop].world, list[on[p].decal], parts[i].back().second);
        }
    });
    for (auto& model : parts)
        for (auto& [k, t] : model) tris[k].insert(tris[k].end(), t.begin(), t.end());
    in.parallel(items.size(), [&](size_t i) {
        const uint32_t k = items[i].at.decal;
        cw::project_decal(list[k], tris[k], meshes[k]);
        std::vector<float>().swap(tris[k]);
    });

    // The textures as they are, then one picture per look.
    for (const Item& it : items)
        for (uint32_t f : list[it.at.decal].textures) {
            if (!f || out.textures.count(f)) continue;
            const auto tex = in.source.texture(f, in.maxTextureSize);
            const int w = tex ? tex->width : 0, h = tex ? tex->height : 0;
            bool ok = tex && !tex->mips.empty() && w > 0 && h > 0 && tex->mips[0].size() >= size_t(w) * h * 4;
            std::string err;
            if (!ok) in.missing(f, in.source.texture_failure(f));
            else if (!(ok = in.textures.ensure(f, [&] { return encode_png_pixels(w, h, 4, tex->mips[0]); }, &err)))
                in.missing(f, extract::MissingTextureReason::WriteFailed);
            out.textures[f] = ok;
        }
    std::vector<std::pair<const std::string, std::pair<uint32_t, std::string>>*> bakes;
    for (auto& p : pictures) bakes.push_back(&p);
    in.parallel(bakes.size(), [&](size_t i) {
        const uint32_t k = bakes[i]->second.first;
        const cw::DecalLook& look = scene.extras.decalLooks[k];
        const auto colour = in.source.texture(look.colour, in.maxTextureSize);
        const auto mask = look.mask ? in.source.texture(look.mask, in.maxTextureSize) : nullptr;
        const DecalPicture pic = bake_decal_picture(list[k], look, colour.get(), mask.get(), in.maxTextureSize);
        if (!pic.rgba.empty())
            bakes[i]->second.second = in.generated.ensure_content(encode_png_pixels(pic.width, pic.height, 4, pic.rgba), "_Decal");
    });

    size_t written = 0, noPicture = 0;
    for (const Item& it : items) {
        const uint32_t k = it.at.decal;
        const std::string& file = pictures[it.key].second;
        if (meshes[k].idx.empty()) { ++out.empty; continue; }
        if (file.empty()) { ++noPicture; ++out.unknown; continue; }
        const cw::DecalLook& look = scene.extras.decalLooks[k];
        CellDecal cd;
        // One that lies on others goes a little higher (0.1 unit each), so no viewer has to guess the order.
        cd.mesh = decal_cell_mesh(list[k], look, meshes[k], in.cells[it.cell], 0.1f * static_cast<float>(it.at.over));
        cd.node = out.node[k];
        cd.material = "Decal_" + std::to_string(list[k].material) + "_" + file.substr(0, 8);
        cd.textureUri = "../textures/gen/" + file;
        cd.clamp = decal_picture_across(look);
        cd.cutout = look.blend == cw::DecalBlend::Cut;
        cd.unlit = !look.lit;
        cd.additive = look.blend == cw::DecalBlend::Additive;
        out.picture[k] = "textures/gen/" + file;
        out.nodes[it.cell].push_back(std::move(cd));
        out.index[it.cell].push_back(k);
        ++written;
    }
    const auto n = [](size_t v) { return std::to_string(v); };
    out.summary = "decals: " + n(written) + " of " + n(list.size()) + " written; left out: " + n(out.outside) +
                       " outside the kept cells, " + n(out.hidden) + " that start hidden, " + n(out.noSurface) +
                       " set to print on nothing, " + n(out.relief) + " bump-only, " + n(out.unknown) +
                       " with a material or picture that cannot be read" + (noPicture ? " (" + n(noPicture) + " pictures)" : "") +
                       ", " + n(out.empty) + " with nothing in their box" +
                       (modelsFailed ? "; " + n(modelsFailed) + " models under them did not load" : "");
    return out;
}

} // namespace castlemist::exportgltf
