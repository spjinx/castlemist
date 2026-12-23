/// @file
/// @brief The single model's "colour by" debug view: each submesh, material or UV
///        island in its own flat colour (castlemist/render/model_renderer.h, set_color_by).
///
/// Off by default and free when off: render() only calls in here while a mode is set,
/// the shaders are compiled the first time a mode is, and the UV islands are built the
/// first time a model is drawn by island.

#include "detail/state.h"

#include "detail/shaders.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

namespace castlemist::render {

namespace dc = debug_colors;

namespace {

/// @p index's colour as the CB's tint (0..1 a channel).
void tint_of(uint32_t index, CB& cb) {
    const dc::Rgb c = dc::debug_color(index);
    cb.tintR = c.r / 255.0f;
    cb.tintG = c.g / 255.0f;
    cb.tintB = c.b / 255.0f;
    cb.tintA = 1.0f;
}

/// The colour-by VS and PS, compiled on the first call with a device. Its VSIn is
/// kModel's, so g_il serves it. A failure is not retried on this device.
bool ensure_shaders() {
    if (g_cbyVs && g_cbyPs) return true;
    if (g_cby_tried || !g_dev) return false;
    g_cby_tried = true;
    ++g_color_by_serial;   // the legend says whether the colouring is available
    ComPtr<ID3DBlob> vsb, psb, err;
    if (SUCCEEDED(D3DCompile(shaders::kColorBy, std::strlen(shaders::kColorBy), nullptr, nullptr, nullptr, "VSColorBy",
                             "vs_5_0", 0, 0, &vsb, &err)) &&
        SUCCEEDED(D3DCompile(shaders::kColorBy, std::strlen(shaders::kColorBy), nullptr, nullptr, nullptr, "PSColorBy",
                             "ps_5_0", 0, 0, &psb, &err)) &&
        SUCCEEDED(g_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_cbyVs)) &&
        SUCCEEDED(g_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_cbyPs)))
        return true;
    std::fprintf(stderr, "colour-by shader: %s\n", err ? static_cast<const char*>(err->GetBufferPointer()) : "not created");
    g_cbyVs.Reset();
    g_cbyPs.Reset();
    return false;
}

/// The whole index buffer, read back through a staging copy (set_model keeps no CPU copy).
bool read_indices(std::vector<uint32_t>& out) {
    if (!g_ib || !g_dev || !g_ctx) return false;
    D3D11_BUFFER_DESC d{};
    g_ib->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ComPtr<ID3D11Buffer> staging;
    if (FAILED(g_dev->CreateBuffer(&d, nullptr, &staging))) return false;
    g_ctx->CopyResource(staging.Get(), g_ib.Get());
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (FAILED(g_ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &ms))) return false;
    out.resize(d.ByteWidth / sizeof(uint32_t));
    std::memcpy(out.data(), ms.pData, out.size() * sizeof(uint32_t));
    g_ctx->Unmap(staging.Get(), 0);
    return true;
}

/// Builds the islands and leaves nothing half built: on any failure g_island_srv stays null.
void build_islands_now() {
    std::vector<uint32_t> indices;
    if (g_cloth_rest.empty() || !read_indices(indices)) {
        std::fprintf(stderr, "colour by UV island: no CPU copy of the mesh, islands not built\n");
        return;
    }
    std::vector<dc::Corner> corners;
    corners.reserve(g_cloth_rest.size());
    for (const GVertex& v : g_cloth_rest) corners.push_back({v.px, v.py, v.pz, v.u, v.v});

    std::vector<uint32_t> colours;
    uint32_t islands = 0;
    g_island_lookup.assign(g_subs.size(), {});
    for (size_t k = 0; k < g_subs.size(); ++k) {
        g_island_lookup[k].assign(g_subs[k].lodRanges.size(), -1);
        for (size_t set = 0; set < g_subs[k].lodRanges.size(); ++set) {
            const auto [start, count] = g_subs[k].lodRanges[set];
            if (count < 3 || size_t(start) + count > indices.size()) continue;
            IslandRange r;
            r.sub = static_cast<int>(k);
            r.start = start;
            r.count = count;
            r.triBase = static_cast<uint32_t>(colours.size());
            r.islandBase = islands;
            const dc::Islands is = dc::uv_islands(corners, indices.data() + start, count);
            for (uint32_t t : is.of_triangle) colours.push_back(dc::debug_color_packed(r.islandBase + t));
            islands += static_cast<uint32_t>(is.islands.size());
            r.islands = is.islands;
            g_island_lookup[k][set] = static_cast<int>(g_island_ranges.size());
            g_island_ranges.push_back(std::move(r));
        }
    }
    if (colours.empty()) return;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.ByteWidth = static_cast<UINT>(colours.size() * sizeof(uint32_t));
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = colours.data();
    ComPtr<ID3D11Buffer> buf;
    if (FAILED(g_dev->CreateBuffer(&bd, &sd, &buf))) return;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_R32_UINT;
    vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    vd.Buffer.FirstElement = 0;
    vd.Buffer.NumElements = static_cast<UINT>(colours.size());
    g_dev->CreateShaderResourceView(buf.Get(), &vd, &g_island_srv);
}

/// Labels every index range a submesh can draw (each of its LOD sets) with its UV
/// islands, numbers the islands model-wide in range order, and uploads one packed
/// colour per triangle. Once per model: a failure is not retried until the next one.
void build_islands() {
    if (g_islands_tried) return;
    g_islands_tried = true;
    ++g_color_by_serial;   // the legend's islands, or that there are none
    g_island_ranges.clear();
    g_island_lookup.clear();
    g_island_srv.Reset();
    build_islands_now();
    if (!g_island_srv) {
        g_island_ranges.clear();
        g_island_lookup.clear();
    }
}

/// The island range submesh @p sub draws now (its active LOD set), or null.
const IslandRange* range_of(size_t sub) {
    if (sub >= g_subs.size() || sub >= g_island_lookup.size()) return nullptr;
    const SubMesh& s = g_subs[sub];
    const std::vector<int>& sets = g_island_lookup[sub];
    if (s.lod < 0 || static_cast<size_t>(s.lod) >= sets.size() || sets[static_cast<size_t>(s.lod)] < 0) return nullptr;
    const IslandRange& r = g_island_ranges[static_cast<size_t>(sets[static_cast<size_t>(s.lod)])];
    // A submesh's range always comes from its set (apply_lod, the LOD view); checked anyway.
    return (r.start == s.indexStart && r.count == s.indexCount) ? &r : nullptr;
}

std::string tris(UINT n) { return std::to_string(n) + (n == 1 ? " tri" : " tris"); }

/// One legend entry before its text: what it stands for and the copies it is drawn in.
struct Key {
    size_t sub = 0;                  // submesh / island: its submesh
    const IslandRange* range = nullptr;
    size_t island = 0;               // island: its number within range
    std::vector<int> copies;         // the copies it is drawn in, ascending, once each
    std::vector<UINT> tris;          // submesh: its triangles in each of those copies
    std::vector<int> meshes;         // material: its meshes' ordinals, ascending, once each
};

void add_once(std::vector<int>& v, int x) {
    if (std::find(v.begin(), v.end(), x) == v.end()) v.insert(std::upper_bound(v.begin(), v.end(), x), x);
}

/// " - LOD 0, LOD 1" for the copies of the LOD row a key is drawn in; "" for one copy.
std::string levels_of(const std::vector<int>& copies, bool row) {
    if (!row) return "";
    std::string s;
    for (int c : copies) {
        s += s.empty() ? " - " : ", ";
        s += (c >= 0 && static_cast<size_t>(c) < g_lod_levels.size()) ? g_lod_levels[static_cast<size_t>(c)].label
                                                                       : "copy " + std::to_string(c);
    }
    return s;
}

std::string text_of(const Key& k, uint32_t id, bool row) {
    switch (g_color_by) {
    case ColorBy::Submesh: {
        const SubMesh& s = g_subs[k.sub];
        std::string t = "mesh " + std::to_string(s.ordinal) + " (mat" + std::to_string(s.matIndex);
        const bool same = std::all_of(k.tris.begin(), k.tris.end(), [&](UINT n) { return n == k.tris.front(); });
        if (same) {
            t += ", " + tris(k.tris.front()) + ")" + levels_of(k.copies, row);
        } else {   // drawn with different sets in the row: each level's own count
            t += ")";
            for (size_t i = 0; i < k.copies.size(); ++i)
                t += (i ? ", " : " - ") + levels_of({k.copies[i]}, true).substr(3) + " " + tris(k.tris[i]);
        }
        // The submesh list's role note (" - far stand-in"), after its "(...)"; the row names
        // the level instead.
        const size_t close = s.label.find(')');
        if (!row && close != std::string::npos) t += s.label.substr(close + 1);
        if (!s.meshName.empty()) t += "  " + s.meshName;
        return t;
    }
    case ColorBy::Material: {
        std::string t = "material " + std::to_string(id) + (k.meshes.size() == 1 ? " - mesh " : " - meshes ");
        for (size_t i = 0; i < k.meshes.size(); ++i) t += (i ? ", " : "") + std::to_string(k.meshes[i]);
        return t + levels_of(k.copies, row);
    }
    case ColorBy::UvIsland: {
        const dc::Island& is = k.range->islands[k.island];
        return "island " + std::to_string(id) + " - mesh " + std::to_string(g_subs[k.sub].ordinal) + ", " +
               tris(is.triangles) + (is.clockwise ? ", mirrored" : "") + levels_of(k.copies, row);
    }
    case ColorBy::NormalMap:
    case ColorBy::WorldNormal:
    case ColorBy::Off:
        break;
    }
    return "";
}

ColorByRow note(std::string text) {
    ColorByRow r;
    r.swatch = false;
    r.name = std::move(text);
    return r;
}

} // namespace

bool color_by_drawable() {
    if (normal_mode(g_color_by)) return normal_view_drawable();
    if (!ensure_shaders()) return false;
    if (g_color_by != ColorBy::UvIsland) return true;
    build_islands();
    return static_cast<bool>(g_island_srv);
}

void clear_color_by_model() {
    g_island_ranges.clear();
    g_island_lookup.clear();
    g_island_srv.Reset();
    g_islands_tried = false;
    ++g_color_by_serial;
}

void set_color_by(ColorBy by) {
    if (by == g_color_by) return;
    g_color_by = by;
    ++g_color_by_serial;
}

ColorBy color_by() { return g_color_by; }

uint64_t color_by_generation() {
    if (g_color_by == ColorBy::Off) return 0;   // the legend is empty, whatever else changes
    // The serial, and what is drawn now: the LOD row, a LOD level or a submesh's own LOD
    // changes the ranges (and so the islands) without telling this file.
    constexpr uint64_t kPrime = 1099511628211ull;
    uint64_t h = g_color_by_serial * kPrime + static_cast<uint64_t>(g_color_by);
    h = (h ^ (g_lod_side_by_side ? 1u : 0u)) * kPrime;
    h = (h ^ static_cast<uint64_t>(static_cast<uint32_t>(g_lod_level))) * kPrime;
    for (const SubMesh& s : g_subs) h = (h ^ (uint64_t(s.indexStart) << 1 | (s.drawn() ? 1u : 0u))) * kPrime;
    return h | 1;   // never the value for off
}

std::vector<ColorByRow> color_by_legend(size_t max_rows) {
    std::vector<ColorByRow> out;
    if (g_color_by == ColorBy::Off || !g_has_model || g_subs.empty()) return out;
    if (!color_by_drawable()) {
        // "Unavailable" first: the Inspect panel elides a long row at its end.
        out.push_back(note(normal_mode(g_color_by) ? "Unavailable: the normal view's shaders could not be made; showing shading"
                           : g_cbyVs ? "Unavailable: the UV islands could not be built; showing shading"
                                   : "Unavailable: the colour-by shaders could not be made; showing shading"));
        return out;
    }
    if (normal_mode(g_color_by)) return normal_view_legend(max_rows);
    // Every copy the draw makes (render_color_by: the same walk, the same skip), each
    // colour once with the copies it is drawn in.
    std::map<uint32_t, Key> keys;
    int copies = 0;
    for_each_lod_copy([&](int copy) {
        ++copies;
        for (size_t i = 0; i < g_subs.size(); ++i) {
            const SubMesh& s = g_subs[i];
            if (!s.drawn() || s.indexCount == 0) continue;
            switch (g_color_by) {
            case ColorBy::Submesh: {
                Key& k = keys[static_cast<uint32_t>(i)];
                k.sub = i;
                if (k.copies.empty() || k.copies.back() != copy) {
                    k.copies.push_back(copy);
                    k.tris.push_back(s.indexCount / 3);
                }
                break;
            }
            case ColorBy::Material: {
                Key& k = keys[s.matIndex];
                add_once(k.copies, copy);
                add_once(k.meshes, s.ordinal);
                break;
            }
            case ColorBy::UvIsland: {
                const IslandRange* r = range_of(i);
                if (!r) break;
                for (size_t n = 0; n < r->islands.size(); ++n) {
                    Key& k = keys[r->islandBase + static_cast<uint32_t>(n)];
                    k.sub = i;
                    k.range = r;
                    k.island = n;
                    add_once(k.copies, copy);
                }
                break;
            }
            case ColorBy::NormalMap:
            case ColorBy::WorldNormal:
            case ColorBy::Off:
                break;
            }
        }
    });
    const bool row = copies > 1;
    // Only the rows shown get their text; the rest are counted.
    for (const auto& [id, k] : keys) {
        if (out.size() >= max_rows) break;
        const dc::Rgb c = dc::debug_color(id);
        out.push_back({id, c.r, c.g, c.b, true, text_of(k, id, row)});
    }
    if (keys.size() > out.size()) out.push_back(note(std::to_string(keys.size() - out.size()) + " more"));
    return out;
}

void render_color_by(const Mat4& view, const Mat4& proj, const Vec3& lightDir, bool wire) {
    // color_by_drawable() has made the shaders and, by island, the islands.
    if (!g_cbyVs || !g_cbyPs || !g_vb || !g_ib) return;
    const bool islands = g_color_by == ColorBy::UvIsland;
    if (islands && !g_island_srv) return;
    const float bf[4] = {0, 0, 0, 0};
    UINT stride = sizeof(GVertex), off = 0;
    ID3D11Buffer* vbs[] = {g_vb.Get()};   // rest pose: the VS skins it with the palette, as the reconstruction path does
    g_ctx->IASetInputLayout(g_il.Get());
    g_ctx->IASetVertexBuffers(0, 1, vbs, &stride, &off);
    g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_cbyVs.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_cbyPs.Get(), nullptr, 0);
    update_bone_palette();
    ID3D11Buffer* cbs[] = {g_cb.Get()};
    g_ctx->VSSetConstantBuffers(0, 1, cbs);
    g_ctx->PSSetConstantBuffers(0, 1, cbs);
    ID3D11ShaderResourceView* bsrv[] = {g_bonePaletteSRV.Get()};
    g_ctx->VSSetShaderResources(2, 1, bsrv);
    ID3D11ShaderResourceView* isrv[] = {g_island_srv.Get()};
    g_ctx->PSSetShaderResources(3, 1, isrv);
    g_ctx->OMSetDepthStencilState(g_dss.Get(), 0);
    g_ctx->OMSetBlendState(g_blendOpaque.Get(), bf, 0xffffffff);
    g_ctx->RSSetState(wire ? g_rsWire.Get() : g_rsSolid.Get());

    // color_by_legend walks the same copies with the same skip: keep the two in step.
    for_each_lod_copy([&](int) {
        const Mat4 model = model_matrix();
        const Mat4 mvp = mul(model, mul(view, proj));
        for (size_t i = 0; i < g_subs.size(); ++i) {
            const SubMesh& s = g_subs[i];
            if (!s.drawn() || s.indexCount == 0) continue;
            CB cb{};
            cb.model = model;
            cb.mvp = mvp;
            cb.lx = lightDir.x; cb.ly = lightDir.y; cb.lz = lightDir.z;
            cb.hasSkin = (s.hasSkin && g_skin_ok) ? 1.0f : 0.0f;
            if (islands) {
                const IslandRange* r = range_of(i);
                if (!r) continue;   // a range without a whole triangle: nothing to draw
                cb.isEffect = 1.0f;   // uIslands
                std::memcpy(&cb.cbpad2, &r->triBase, sizeof r->triBase);   // uTriBase, as uint bits
            } else {
                tint_of(g_color_by == ColorBy::Material ? s.matIndex : static_cast<uint32_t>(i), cb);
            }
            D3D11_MAPPED_SUBRESOURCE ms;
            if (SUCCEEDED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                std::memcpy(ms.pData, &cb, sizeof cb);
                g_ctx->Unmap(g_cb.Get(), 0);
            }
            g_ctx->DrawIndexed(s.indexCount, s.indexStart, 0);
        }
    });
    ID3D11ShaderResourceView* none[] = {nullptr};
    g_ctx->PSSetShaderResources(3, 1, none);
    g_ctx->RSSetState(g_rsSolid.Get());
}

} // namespace castlemist::render
