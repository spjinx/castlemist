// export_terrain_splats (2026-11-18): the terrain painting as tiling layers + per-tile weights.
// See include/castlemist/exportgltf/world_splats.h for the output format.
#include "castlemist/exportgltf/world_splats.h"

#include "castlemist/exportgltf/world_manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/world/terrain_bake.h"
#include "castlemist/world/terrain_blend.h"

#include "internal.h"
#include "long_path.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <unordered_map>

namespace castlemist::exportgltf {

namespace {

namespace fs = std::filesystem;
namespace cw = castlemist::world;
using nlohmann::json;

fs::path splat_u8path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

bool splat_write(const fs::path& p, const std::vector<uint8_t>& b) {
    if (b.empty()) return false;
    std::ofstream f(long_path(p), std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    f.close();
    return !f.fail();
}

struct Layer {
    uint32_t color = 0, normal = 0;
    double coverage = 0;   // summed weight, in texels
    int chunks = 0;
    int width = 0, height = 0;
    bool colorWritten = false, normalWritten = false;
};

} // namespace

TerrainSplatReport export_terrain_splats(const cw::WorldScene& scene, ModelSource& src, const std::string& dirUtf8,
                                         const TerrainSplatOptions& opts) {
    TerrainSplatReport rep;
    const cw::Terrain& t = scene.terrain;
    if (!t.present || t.chunks.empty()) { rep.error = "the map has no terrain"; return rep; }
    const int T = std::max(1, opts.texelsPerChunk), bc = std::max(1, opts.tileChunks), A = bc * T;
    const fs::path dir = splat_u8path(dirUtf8);
    std::error_code ec;
    make_dirs(dir, ec);
    if (ec) { rep.error = "cannot create " + dirUtf8 + ": " + ec.message(); return rep; }

    // 1. The distinct layers, by colour file id, in first-seen chunk order (row-major from the north-west).
    std::vector<const cw::TerrainChunk*> chunks;
    for (const cw::TerrainChunk& c : t.chunks) chunks.push_back(&c);
    std::sort(chunks.begin(), chunks.end(), [](const cw::TerrainChunk* a, const cw::TerrainChunk* b) {
        return a->cy != b->cy ? a->cy < b->cy : a->cx < b->cx;
    });
    std::vector<Layer> layers;
    std::unordered_map<uint32_t, int> layerOf;
    size_t normalConflicts = 0;
    for (const cw::TerrainChunk* c : chunks) {
        const cw::TerrainMaterial& m = c->material;
        if (!m.resolved) continue;
        for (size_t k = 0; k < 4 && k < m.textureFileIds.size(); ++k) {
            const uint32_t id = m.textureFileIds[k];
            if (id == 0) continue;
            const uint32_t nid = k < m.normalFileIds.size() ? m.normalFileIds[k] : 0;
            auto it = layerOf.find(id);
            if (it == layerOf.end()) {
                layerOf.emplace(id, static_cast<int>(layers.size()));
                Layer l; l.color = id; l.normal = nid;
                layers.push_back(l);
            } else {
                Layer& l = layers[static_cast<size_t>(it->second)];
                if (l.normal == 0) l.normal = nid;
                else if (nid != 0 && nid != l.normal) ++normalConflicts;
            }
        }
    }
    if (layers.empty()) { rep.error = "no terrain chunk has a resolved material"; return rep; }
    if (normalConflicts)
        rep.warnings.push_back("layers: " + std::to_string(normalConflicts) +
                               " chunk slots pair a colour with a different normal than its first use; the first is kept");

    // 2. The picker pages (decoded at full size: they are the painting).
    std::unordered_map<uint32_t, std::shared_ptr<const CappedTexture>> pages;
    auto page = [&](uint32_t id) -> const CappedTexture* {
        if (id == 0) return nullptr;
        auto it = pages.find(id);
        if (it == pages.end()) it = pages.emplace(id, src.texture(id, 4096)).first;
        return (it->second && !it->second->mips.empty()) ? it->second.get() : nullptr;
    };

    // 3. The tiles: tileChunks x tileChunks chunk blocks from the map's north-west corner, as unityTerrain's.
    std::map<std::pair<int, int>, std::vector<const cw::TerrainChunk*>> blocks;   // (cy0, cx0)
    for (const cw::TerrainChunk* c : chunks) blocks[{(c->cy / bc) * bc, (c->cx / bc) * bc}].push_back(c);

    json jtiles = json::array();
    size_t unresolved = 0, pickerMissing = 0;
    std::vector<float> w(static_cast<size_t>(A) * A);
    size_t modxMissing = 0;
    for (const auto& [key, list] : blocks) {
        const int cy0 = key.first, cx0 = key.second;
        const std::string id = "t" + std::to_string(cx0) + "_" + std::to_string(cy0);
        // weights per global layer on this tile, row 0 NORTH while accumulating (the chunks' own order)
        std::map<int, std::vector<float>> acc;
        // 2026-11-25: the chunks' modx page (R brightness x2, G saturation x2 / wet above 0.5, B rim), row 0 NORTH while
        // accumulating; mid grey (no change) where a chunk has none. GW2 applies it after the blend (terrain_blend).
        std::vector<uint8_t> modxPx(static_cast<size_t>(A) * A * 3, 128);
        for (const cw::TerrainChunk* c : list) {
            const cw::TerrainMaterial& m = c->material;
            if (!m.resolved) { ++unresolved; continue; }
            int slotLayer[4] = {-1, -1, -1, -1};
            bool present[4] = {false, false, false, false};
            for (size_t k = 0; k < 4 && k < m.textureFileIds.size(); ++k) {
                const auto it = layerOf.find(m.textureFileIds[k]);
                if (m.textureFileIds[k] != 0 && it != layerOf.end()) { slotLayer[k] = it->second; present[k] = true; }
            }
            if (!present[0] && !present[1] && !present[2] && !present[3]) { ++unresolved; continue; }
            const CappedTexture* picker = page(m.pickerFileId);
            if (m.pickerFileId != 0 && !picker) ++pickerMissing;
            const CappedTexture* modx = page(m.picker2FileId);
            if (m.picker2FileId != 0 && !modx) ++modxMissing;
            for (int k = 0; k < 4; ++k)
                if (present[k]) {
                    ++layers[static_cast<size_t>(slotLayer[k])].chunks;
                    auto& v = acc[slotLayer[k]];
                    if (v.empty()) v.assign(static_cast<size_t>(A) * A, 0.0f);
                }
            const int ox = (c->cx - cx0) * T, oy = (c->cy - cy0) * T;
            // Of a piece of a map, only the texels that touch it (and one more around them, for smooth sampling).
            const float tw = (c->rect[2] - c->rect[0]) / T, th = (c->rect[3] - c->rect[1]) / T;
            const auto outside = [&](int i, int j) {
                const float x = c->rect[0] + i * tw, y = c->rect[3] - j * th;   // the texel's north-west corner
                return x - tw > scene.bounds[2] || x + 2 * tw < scene.bounds[0] || y + th < scene.bounds[1] || y - 2 * th > scene.bounds[3];
            };
            for (int j = 0; j < T; ++j)
                for (int i = 0; i < T; ++i) {
                    if (scene.piece && outside(i, j)) continue;
                    const float sx = (i + 0.5f) / T, ty = (j + 0.5f) / T;
                    float puv[2];
                    cw::page_uv(m, sx, ty, puv);
                    cw::BlendTexel p{};
                    if (picker) p = cw::sample_bilinear(*picker, 0, puv[0], puv[1], false, false);
                    else for (int ch = 0; ch < 4; ++ch) p.rgba[ch] = m.pickerSolid[ch] / 255.0f;
                    // terrain_blend's first step: picker R colord(3), G colorc(2), B colorb(1), A color(0)
                    float k4[4] = {p.rgba[3], p.rgba[2], p.rgba[1], p.rgba[0]};
                    float sum = 0;
                    for (int k = 0; k < 4; ++k) { if (!present[k]) k4[k] = 0; sum += k4[k]; }
                    if (!(sum > 0)) {
                        int s = 0;
                        if (!present[0]) for (int k = 1; k < 4; ++k) if (present[k]) { s = k; break; }
                        k4[s] = 1; sum = 1;
                    }
                    const size_t at = static_cast<size_t>(oy + j) * A + static_cast<size_t>(ox + i);
                    {
                        cw::BlendTexel q{};
                        if (modx) q = cw::sample_bilinear(*modx, 0, puv[0], puv[1], false, false);
                        else for (int ch = 0; ch < 4; ++ch) q.rgba[ch] = m.picker2Solid[ch] / 255.0f;
                        for (int ch = 0; ch < 3; ++ch)
                            modxPx[at * 3 + static_cast<size_t>(ch)] = static_cast<uint8_t>(std::lround(std::clamp(q.rgba[ch], 0.0f, 1.0f) * 255.0f));
                    }
                    for (int k = 0; k < 4; ++k)
                        if (present[k] && k4[k] > 0) {
                            const float v = k4[k] / sum;
                            acc[slotLayer[k]][at] += v;   // += : two slots of one chunk may bind the same texture
                            layers[static_cast<size_t>(slotLayer[k])].coverage += v;
                        }
                }
        }
        json jl = json::array();
        for (auto& [li, v] : acc) {
            bool any = false;
            std::vector<uint8_t> px(static_cast<size_t>(A) * A);
            for (int j = 0; j < A; ++j)       // flip: image row 0 = south
                for (int i = 0; i < A; ++i) {
                    const float f = v[static_cast<size_t>(A - 1 - j) * A + i];
                    const uint8_t b = static_cast<uint8_t>(std::lround(std::clamp(f, 0.0f, 1.0f) * 255.0f));
                    px[static_cast<size_t>(j) * A + i] = b;
                    any = any || b != 0;
                }
            if (!any) continue;
            const std::string name = "splat_" + id + "_L" + std::to_string(li) + ".png";
            if (!splat_write(dir / name, encode_png_pixels(A, A, 1, px))) { rep.error = "cannot write " + name; return rep; }
            jl.push_back({{"layer", li}, {"file", name}});
            ++rep.weightImages;
        }
        std::string modxName;
        {
            std::vector<uint8_t> flip(modxPx.size());
            for (int j = 0; j < A; ++j)       // image row 0 = south
                std::copy_n(modxPx.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(A - 1 - j) * A * 3), A * 3,
                            flip.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(j) * A * 3));
            modxName = "modx_" + id + ".png";
            if (!splat_write(dir / modxName, encode_png_pixels(A, A, 3, flip))) { rep.error = "cannot write " + modxName; return rep; }
        }
        jtiles.push_back({{"id", id}, {"chunks", {cx0, cy0, cx0 + bc - 1, cy0 + bc - 1}}, {"size", {A, A}}, {"weights", jl}, {"modx", modxName}});
        // The chunks of this tile that do not repeat their ground textures the common number of times.
        {
            json odd = json::array();
            for (const cw::TerrainChunk* c : list) {
                if (!c->material.resolved) continue;
                const float r1 = cw::ground_repeats_of_set(c->material, 1, opts.groundRepeats);
                const float r0 = cw::ground_repeats(c->material, 0, opts.groundRepeats);
                if (r1 == opts.groundRepeats && r0 == opts.groundRepeats) continue;
                json e = {{"chunk", {c->cx, c->cy}}, {"repeats", r1}};
                if (r0 != r1) e["firstLayerRepeats"] = r0;
                odd.push_back(std::move(e));
            }
            if (!odd.empty()) jtiles.back()["groundRepeats"] = std::move(odd);
        }
        ++rep.tiles;
    }
    if (unresolved) rep.warnings.push_back("chunks without a resolved material or ground texture: " + std::to_string(unresolved));
    if (modxMissing) rep.warnings.push_back("chunks whose modx page did not decode (their solid colour was used): " + std::to_string(modxMissing));
    if (pickerMissing) rep.warnings.push_back("chunks whose picker page did not decode (their solid colour was used): " + std::to_string(pickerMissing));

    // 4. The layer textures.
    double total = 0;
    for (const Layer& l : layers) total += l.coverage;
    json jlayers = json::array();
    for (size_t i = 0; i < layers.size(); ++i) {
        Layer& l = layers[i];
        json e{{"index", i}, {"colorFileId", l.color}, {"normalFileId", l.normal}, {"chunks", l.chunks},
               {"coverage", total > 0 ? l.coverage / total : 0.0}};
        if (scene.piece && !(l.coverage > 0)) { jlayers.push_back(std::move(e)); continue; }   // seen only outside the piece: no pictures
        if (auto tex = src.texture(l.color, opts.maxTextureSize); tex && !tex->mips.empty()) {
            const int tw = tex->width, th = tex->height;
            const std::vector<uint8_t>& px = tex->mips[0];
            if (px.size() >= static_cast<size_t>(tw) * th * 4) {
                std::vector<uint8_t> rgb(static_cast<size_t>(tw) * th * 3), a(static_cast<size_t>(tw) * th);
                double mean[3] = {0, 0, 0};
                for (size_t k = 0, n = static_cast<size_t>(tw) * th; k < n; ++k) {
                    for (int ch = 0; ch < 3; ++ch) { rgb[k * 3 + ch] = px[k * 4 + ch]; mean[ch] += px[k * 4 + ch]; }
                    a[k] = px[k * 4 + 3];
                }
                const std::string cn = "layer_" + std::to_string(l.color) + "_color.png";
                const std::string hn = "layer_" + std::to_string(l.color) + "_height.png";
                if (splat_write(dir / cn, encode_png_pixels(tw, th, 3, rgb)) && splat_write(dir / hn, encode_png_pixels(tw, th, 1, a))) {
                    l.colorWritten = true; l.width = tw; l.height = th;
                    const double n = static_cast<double>(tw) * th;
                    e["color"] = cn; e["height"] = hn; e["size"] = {tw, th};
                    e["meanColor"] = {mean[0] / n / 255.0, mean[1] / n / 255.0, mean[2] / n / 255.0};
                }
            }
        }
        if (!l.colorWritten) rep.warnings.push_back("layer " + std::to_string(i) + ": colour texture " + std::to_string(l.color) + " did not decode");
        if (l.normal != 0) {
            if (auto tex = src.texture(l.normal, opts.maxTextureSize); tex && !tex->mips.empty()) {
                const std::string nn = "layer_" + std::to_string(l.color) + "_normal.png";
                if (splat_write(dir / nn, encode_png_pixels(tex->width, tex->height, 4, tex->mips[0]))) { l.normalWritten = true; e["normal"] = nn; }
            }
            if (!l.normalWritten) rep.warnings.push_back("layer " + std::to_string(i) + ": normal texture " + std::to_string(l.normal) + " did not decode");
        }
        jlayers.push_back(std::move(e));
    }
    src.release_textures();

    // 5. layers.json
    float chunkW = 0, chunkH = 0;
    if (!t.chunks.empty()) { chunkW = t.chunks[0].rect[2] - t.chunks[0].rect[0]; chunkH = t.chunks[0].rect[3] - t.chunks[0].rect[1]; }
    json j;
    j["castlemist"] = "terrain-splats";
    j["version"] = 1;
    j["map"] = scene.mapFileId;
    if (scene.piece) j["piece"] = map_piece_json(*scene.piece);
    j["format"] = {
        {"weights", "splat_<tile>_L<layer index>.png: 8-bit grey, one per layer with any weight on the tile; "
                    "per texel the layers' weights sum to 1 (255) up to rounding"},
        {"weightKind", "painted: the chunk's picker (blend) page channels, absent slots zeroed, normalised; "
                       "taken BEFORE GW2's per-texel height bias (weight * (layer alpha + 0.01), renormalised) and "
                       "before the modx brightness/saturation page"},
        {"modx", "modx_<tile>.png RGB: the chunk's modx page at the same texels (R brightness: colour x 2R; G saturation: "
                 "lum + (colour - lum) x 2G, and the wet reflection mask saturate((G - 0.5) x 2); B a fresnel rim); 128 = no change"},
        {"rowOrder", "row 0 = south edge, column 0 = west edge (as the .r16 heights)"},
        {"layerTextures", "layer_<colorFileId>_color.png RGB; _height.png = the colour texture's alpha (blend height); "
                          "_normal.png = the normal map as stored, RGBA (alpha = specular)"},
        {"tileId", "t<cx0>_<cy0>: the tile's north-west chunk; cx counts east, cy counts SOUTH from the map's north edge"}};
    j["terrain"] = {{"chunksX", t.chunksX}, {"chunksY", t.chunksY}, {"chunkSize", {chunkW, chunkH}},
                    {"tileChunks", bc}, {"texelsPerChunk", T}, {"units", "GW2 map units (x 0.0254 = metres: one unit is one inch)"},
                    {"groundRepeatsPerChunk", opts.groundRepeats},
                    {"groundRepeatsNote", "how often a layer texture repeats across one chunk. A chunk listed in its tile's "
                                          "groundRepeats repeats its layers `repeats` times instead (0 = one texel over the whole "
                                          "chunk; `firstLayerRepeats` for the chunk's first layer when that differs); with an odd "
                                          "number the pattern starts half a texture in (docs/research/gw2-world-materials.md 1.6)"}};
    j["layers"] = jlayers;
    j["tiles"] = jtiles;
    j["warnings"] = rep.warnings;
    const std::string text = j.dump(1);
    if (!splat_write(dir / "layers.json", std::vector<uint8_t>(text.begin(), text.end()))) { rep.error = "cannot write layers.json"; return rep; }
    rep.layers = static_cast<int>(layers.size());
    rep.ok = true;
    return rep;
}

} // namespace castlemist::exportgltf
