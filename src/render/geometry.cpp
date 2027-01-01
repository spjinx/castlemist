/// @file
/// @brief Uploading a ModelPreview or a scene (set_scene) to the GPU, plus the LOD/submesh selectors.

#include "detail/state.h"
#include "reversed_twins.h"
#include "detail/effect_alpha.h"

#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/model_looks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <unordered_map>

namespace castlemist::render {

namespace {

// g_ibTwins and SubMesh::lodPaired, from the packed buffers set_model uploads.
void build_twin_indices(const std::vector<GVertex>& verts, std::vector<uint32_t> indices) {
    const auto position = [&](uint32_t i) { return std::array<float, 3>{verts[i].px, verts[i].py, verts[i].pz}; };
    const auto influence = [&](uint32_t i) {
        CornerInfluence w{0, 0, 0, 0};
        size_t n = 0;
        for (int k = 0; k < 4; ++k) {
            const uint32_t w8 = static_cast<uint32_t>(std::lround(std::clamp(verts[i].bwt[k], 0.0f, 1.0f) * 255.0f));
            if (w8) w[n++] = (verts[i].bidx[k] << 8) | w8;
        }
        std::sort(w.begin(), w.begin() + static_cast<std::ptrdiff_t>(n));
        return w;
    };
    bool any = false;
    for (SubMesh& s : g_subs) {
        s.lodPaired.clear();
        for (const auto& [start, count] : s.lodRanges) {
            const auto at = indices.begin() + start;
            std::vector<uint32_t> range(at, at + count);
            s.lodPaired.push_back(static_cast<UINT>(partitionReversedTwins(range, position, influence)));
            any |= s.lodPaired.back() > 0;
            std::copy(range.begin(), range.end(), at);
        }
    }
    if (!any) return;
    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    bd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = indices.data();
    if (FAILED(g_dev->CreateBuffer(&bd, &sd, &g_ibTwins))) g_ibTwins.Reset();   // drawn undivided then
}

} // namespace

void clear_model() {
    g_riders.reset();
    drop_worn_model();
    clear_effects();
    g_vb.Reset();
    g_ib.Reset();
    g_ibTwins.Reset();
    g_vb_skinned.Reset();
    g_cpu_verts.clear();
    g_vb_cloth.Reset();
    g_cloth.clear();
    g_cloth_enabled = false;
    g_cloth_rest.clear();
    g_cloth_lod0.clear();
    g_cloth_work.clear();
    g_cloth_pieces.clear();
    g_cloth_file_active = false;
    g_mats.clear();
    g_subs.clear();
    g_game_mats.clear();
    g_game_any_ok = false;
    g_has_model = false;
    g_skelVb.Reset();
    g_skel_vert_count = 0;
    g_skel_vert_cap = 0;
    g_has_skeleton = false;
    g_joints.clear();
    forget_hand_pose();
    g_clips.clear();
    g_clip_uvs.clear();
    g_clip_consts.clear();
    g_aim.set_rig(nullptr, {}, {});
    g_stand.set_rig({}, nullptr, {});
    g_billboards = {};
    g_springs = {};
    g_spring_state.clear();
    g_clip_aims.clear();
    g_clip_index = -1;
    g_anim_time = 0.0f;
    g_anim_playing = false;
    g_clip_run = {};
    g_mix.end();
    g_shapes = ShapeView{};
    g_skin_ok = false;
    g_highlight_submesh = -1;
    clear_color_by_model();   // the mode stays; the islands were this model's
    g_alpha_cutoff = -1.0f;   // the next model starts with its own
    g_lod_levels.clear();
    g_lod_cells.clear();
    g_lod_stats.clear();
    g_lod_saved.clear();
    g_lod_level = 0;
    g_parts = castlemist::extract::PartVisibility{};
    g_ground_picture = {};
    // NOTE: the map scene is deliberately NOT torn down here. Previewing a model
    // used to destroy a loaded map, so going back to the map meant re-extracting
    // and re-uploading the whole thing. Model and scene are independent now:
    // clear_scene() drops the map, and g_scene_shown picks which one the surface
    // is displaying when both are live.
}

// The half-size copies "reduced textures" shows, made when it is first asked for.
static void make_reduced_textures() {
    std::map<ID3D11ShaderResourceView*, ComPtr<ID3D11ShaderResourceView>> made;   // a texture may serve many materials
    auto half = [&](const ComPtr<ID3D11ShaderResourceView>& full, ComPtr<ID3D11ShaderResourceView>& out) {
        if (!full || out) return;
        auto& h = made[full.Get()];
        if (!h) h = make_srv_half(full.Get());
        out = h;
    };
    for (MaterialGPU& m : g_mats) {
        half(m.srv, m.srvReduced);
        half(m.srvNormal, m.srvNormalReduced);
    }
}

// Reconstruction materials, by position in model.materials as meshes name them
// (ModelMeshCPU::materialIndex; the file's own numbers can skip): textures + blend state.
// Returns the textures it uploaded, by position, for build_game_materials.
std::vector<ComPtr<ID3D11ShaderResourceView>> build_materials(const ModelPreview& model) {
    g_mats.clear();
    // One upload per texture, however many materials share it (a character's atlas).
    std::vector<ComPtr<ID3D11ShaderResourceView>> uploaded(model.textures.size());
    auto upload = [&](int tex) {
        auto& full = uploaded[static_cast<size_t>(tex)];
        const auto& t = model.textures[static_cast<size_t>(tex)];
        if (!full) full = make_srv(t.rgba, t.width, t.height);
        return full;
    };
    for (const auto& m : model.materials) {
        MaterialGPU g;
        for (int k = 0; k < 4; ++k) g.tint[k] = m.tint[k];
        g.kind = m.kind;
        g.flat = m.flat;
        // A flat colour is a tool's, not the file's: no effect, fade, gate or glass (below) of the
        // material behind it may change or hide it.
        const bool own = m.flat == ModelMaterialCPU::Flat::None;
        const bool surface = own && has_surface(m, model.textures);
        if (own) {
            g.plant = m.plant;
            std::copy_n(m.plantSway, 4, g.sway);
            const EffectLook look = effect_look(m);
            std::copy_n(look.tint, 4, g.tint);
            g.hidden = look.hidden;
            g.gateBlack = look.gateBlack;
            g.isEffect = m.isEffect || surface;
            g.effectMode = effect_alpha_mode(m);
            if (surface) {   // baked with its fades and colours in it; it shows, so it draws something
                g.hidden = g.gateBlack = false;
                g.effectMode = surface_mode(m);
                std::fill_n(g.tint, 4, 1.0f);
            }
        }
        if (own && !surface && (m.isEffect || !m.hasRenderState)) {
            auto plan = castlemist::extract::build_clip_material_plan(
                model.animClipUvs, model.animClipConsts, castlemist::extract::rest_clip_index(model.animClips), m.materialId, {});
            if (!plan.rest.consts.empty())
                g.watched = std::make_shared<const WatchedMaterial>(WatchedMaterial{m, std::move(plan)});
        }
        // The diffuse, or the specular map of a surface whose diffuse is black all over.
        if (surface) {
            g.srv = upload(m.surfaceTex);
            g.uvSet = m.surfaceUv;
        } else if (const int base = material_base_texture(m, model.textures); base >= 0) {
            g.srv = upload(base);
            g.cutout = base == m.diffuseTex && diffuse_has_holes(m, model.textures[static_cast<size_t>(base)]);
        }
        if (!g.isEffect && m.normalTex >= 0 && m.normalTex < static_cast<int>(model.textures.size())) {
            g.srvNormal = upload(m.normalTex);
        }
        if (m.hasRenderState) {
            // Glass the game draws among its solids does not blend there: its surface does here.
            if (m.isEffect || !surface) g.blend = make_blend_state_from_bgfx(m.renderState);
            g.partStraight = ((m.renderState >> 12) & 0xf) == 5;   // bgfx source factor SrcAlpha
            g.partInk = sprite_ink(m);
            g.partSoft = m.softFade;
        }
        g_mats.push_back(std::move(g));
    }
    // gameMaterials runs parallel to materials.
    for (size_t i = 0; i < model.gameMaterials.size() && i < g_mats.size(); ++i)
        if (g_mats[i].flat == ModelMaterialCPU::Flat::None) {
            // Glass on armor takes its colour from the character's atlas: its surface has that, the glass pass has not.
            if (i < model.materials.size() && model.materials[i].atlasDiffuseUv >= 0 && has_surface(model.materials[i], model.textures)) continue;
            g_mats[i].glass = build_glass(model.gameMaterials[i], model);
            if (!g_mats[i].glass.on) g_mats[i].glass = build_cube_window(model.gameMaterials[i], model);
            if (!g_mats[i].glass.on && i < model.materials.size())
                g_mats[i].glass = build_gate(model.gameMaterials[i], model.materials[i], model);
            if (!g_mats[i].glass.on && !g_mats[i].isEffect) g_mats[i].layer = build_layer(model.gameMaterials[i], model);
        }
    if (std::any_of(g_subs.begin(), g_subs.end(), [](const SubMesh& s) { return s.texReduced; })) make_reduced_textures();
    return uploaded;
}

void refresh_model_materials(const ModelPreview& model) {
    if (!g_dev || !g_has_model) return;
    ++g_edited_materials;
    build_game_materials(model, build_materials(model));
}

// Animated world transform of a bone: p_model = lin * p_local + pos (column-vec).

uint64_t model_generation() { return g_model_generation; }

void set_model(const ModelPreview& model) {
    clear_model();
    ++g_model_generation;
    g_edited_materials = g_edited_clips = g_edited_vertices = 0;
    // Side by side is about one model's levels: a newly opened model starts with one level
    // shown, whatever the last model was left at (the UI unchecks its button to match).
    g_lod_side_by_side = false;
    // A model preview takes the surface, but leaves any loaded map intact behind
    // it -- the "Map" toggle brings it straight back with no reload.
    g_scene_shown = false;
    // An anim-only MODL (no GEOM chunk) has no meshes but still carries a rig +
    // clips -- model_preview.cpp keeps those (see build_model_preview's mesh/
    // skeleton bail-out), so only bail here when there is truly nothing to show.
    if (!g_dev || (model.meshes.empty() && model.joints.empty())) return;

    if (std::getenv("GW2_TEXDBG")) {
        auto file_of = [&](int ti) {
            return ti >= 0 && ti < static_cast<int>(model.textures.size()) ? model.textures[static_cast<size_t>(ti)].fileId : 0u;
        };
        for (const auto& mat : model.materials) {
            std::fprintf(stderr, "[tex mat %u] diffuse=%u normal=%u", mat.index, file_of(mat.diffuseTex), file_of(mat.normalTex));
            for (const auto& ex : mat.extraTextures) std::fprintf(stderr, " %s=%u", ex.role.c_str(), ex.fileId);
            std::fprintf(stderr, "\n");
        }
    }

    std::vector<GVertex> verts;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> lod0idx;   // LOD0 triangles only (for the cloth sim)
    int meshOrdinal = 0;
    for (const auto& m : model.meshes) {
        uint32_t voff = static_cast<uint32_t>(verts.size());
        SubMesh s;
        s.matIndex = m.materialIndex;
        s.overlay = m.materialIndex < model.materials.size() && model.materials[m.materialIndex].overlay;
        s.hasSkin = m.hasSkin;
        s.discarded = m.uvDiscarded || castlemist::extract::mesh_without_material(model, m);
        s.firstVertex = voff;
        // Submesh centroid (model space), for the game-shader transparent sort.
        double cx = 0, cy = 0, cz = 0;
        for (const auto& v : m.vertices) { cx += v.px; cy += v.py; cz += v.pz; }
        if (!m.vertices.empty()) {
            s.center[0] = static_cast<float>(cx / m.vertices.size());
            s.center[1] = static_cast<float>(cy / m.vertices.size());
            s.center[2] = static_cast<float>(cz / m.vertices.size());
        }
        if (m.morphs.empty()) {
            verts.insert(verts.end(), m.vertices.begin(), m.vertices.end());
        } else {
            const std::vector<GVertex> shaped = shaped_vertices(m);
            verts.insert(verts.end(), shaped.begin(), shaped.end());
        }
        // Pack LOD0 then each extra LOD contiguously into the shared index buffer,
        // recording a (start,count) range per LOD. All LODs index the same verts.
        auto packLod = [&](const std::vector<uint32_t>& src) {
            UINT start = static_cast<UINT>(indices.size());
            for (uint32_t i : src) indices.push_back(voff + i);
            s.lodRanges.emplace_back(start, static_cast<UINT>(indices.size()) - start);
            s.lodVerts.push_back(castlemist::extract::lod_view_set_vertices(src, m.vertices.size()));
        };
        s.uvSets = castlemist::extract::mesh_uv_sets(m.fvf);
        packLod(m.indices);                       // LOD0
        for (uint32_t i : m.indices) lod0idx.push_back(voff + i);   // cloth uses LOD0 topology
        for (const auto& lod : m.lodIndices)      // LOD1..N (skip empty ones so they don't blank the mesh)
            if (!lod.empty()) packLod(lod);
        if (s.lodRanges.empty() || s.lodRanges[0].second == 0) { ++meshOrdinal; continue; }
        s.lod = 0;
        s.indexStart = s.lodRanges[0].first;
        s.indexCount = s.lodRanges[0].second;
        s.view.sets = static_cast<int>(s.lodRanges.size());   // lod_view_meshes' count, by construction
        s.view.flags = m.meshFlags;
        char lbl[96];
        std::snprintf(lbl, sizeof lbl, "mesh %d (mat%u, %u tris, %zu LOD%s)", meshOrdinal, m.materialIndex,
                      s.lodRanges[0].second / 3, s.lodRanges.size(), s.lodRanges.size() == 1 ? "" : "s");
        s.label = lbl;
        s.ordinal = meshOrdinal;
        s.meshName = shown_mesh_name(m);
        g_subs.push_back(std::move(s));
        ++meshOrdinal;
    }
    bool hasMesh = !verts.empty() && !indices.empty();
    if (!hasMesh) g_subs.clear();
    init_parts(model);
    init_lod_view();   // stand-ins hidden, LOD 0 shown (a stand-ins-only model: its stand-in)
    // The same levels from the model's own index lists (lod_view_meshes is g_subs' rule).
    g_lod_stats = castlemist::extract::lod_view_level_stats(model);
    if (g_lod_stats.size() != g_lod_levels.size()) g_lod_stats.clear();

    std::vector<ComPtr<ID3D11ShaderResourceView>> uploaded;   // build_materials' textures
    if (hasMesh) {
        D3D11_BUFFER_DESC bd{};
        D3D11_SUBRESOURCE_DATA sd{};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(GVertex));
        sd.pSysMem = verts.data();
        if (FAILED(g_dev->CreateBuffer(&bd, &sd, &g_vb))) { clear_model(); return; }
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        bd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
        sd.pSysMem = indices.data();
        if (FAILED(g_dev->CreateBuffer(&bd, &sd, &g_ib))) { clear_model(); return; }
        if (!model.gameMaterials.empty()) build_twin_indices(verts, indices);

        uploaded = build_materials(model);

        // Keep the rest mesh + LOD0 topology for the live cloth sim (built lazily
        // when the Cloth toggle is switched on). A DYNAMIC buffer receives each
        // simulated frame; reused for any model regardless of skinning.
        g_cloth.clear();
        g_cloth_enabled = false;
        g_cloth_file_active = false;
        g_cloth_rest = verts;
        g_cloth_lod0 = std::move(lod0idx);
        g_cloth_work.clear();
        g_cloth_pieces = model.clothPieces;   // authored cloth (file-driven path)
        g_vb_cloth.Reset();
        {
            D3D11_BUFFER_DESC cbd{};
            cbd.Usage = D3D11_USAGE_DYNAMIC;
            cbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            cbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(GVertex));
            if (FAILED(g_dev->CreateBuffer(&cbd, nullptr, &g_vb_cloth))) g_vb_cloth.Reset();
        }
    }

    // model.center/radius come from mesh bounds when there's a mesh, or the
    // skeleton's bind-pose bounds when there isn't (see model_preview.cpp) --
    // either way there's something sane here to frame the orbit camera on.
    g_center = {model.center[0], model.center[1], model.center[2]};
    g_radius = model.radius > 1e-3f ? model.radius : 1.0f;
    // The box about g_center that holds every vertex (model.center is the box's centre when
    // there is a mesh, so this is its half-size); a skeleton-only model uses the radius.
    for (float& h : g_half_extent) h = 0.0f;
    for (const auto& m : model.meshes)
        for (const GVertex& v : m.vertices) {
            g_half_extent[0] = std::max(g_half_extent[0], std::fabs(v.px - g_center.x));
            g_half_extent[1] = std::max(g_half_extent[1], std::fabs(v.py - g_center.y));
            g_half_extent[2] = std::max(g_half_extent[2], std::fabs(v.pz - g_center.z));
        }
    if (g_half_extent[0] + g_half_extent[1] + g_half_extent[2] <= 1e-3f)
        for (float& h : g_half_extent) h = g_radius;
    g_has_model = true;
    build_game_materials(model, std::move(uploaded)); // real bgfx DXBC shaders for the "Shader" mode; no-op with no materials
    build_skeleton(model);       // mesh-independent: bind pose + clips from model.joints/animClips
    update_parts();              // at rest now that the clips are in
    init_shapes(model);
    capture_effects(model);      // baked particle clouds + effect lights; no-op with none
    // Skinning is possible whenever there's an inline rig (palette is dynamic).
    g_skin_ok = hasMesh && !g_joints.empty() && g_bonePaletteSRV;
    // For the game-shader path we CPU-skin, so keep a rest-pose vertex copy + a
    // DYNAMIC buffer to skin into (only for skinned models).
    if (g_skin_ok) {
        g_cpu_verts = verts;
        D3D11_BUFFER_DESC sbd{};
        sbd.Usage = D3D11_USAGE_DYNAMIC;
        sbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        sbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        sbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(GVertex));
        if (FAILED(g_dev->CreateBuffer(&sbd, nullptr, &g_vb_skinned))) g_vb_skinned.Reset();
    }
    set_worn(model);
    // Fresh model: clear any gizmo edit so the new mesh loads at identity.
    for (int i = 0; i < 3; ++i) { g_obj_pos[i] = 0; g_obj_rot[i] = 0; g_obj_scale[i] = 1; }
    g_gizmo_dragging = false; g_gizmo_axis = -1;
    reset_view();
}

bool update_vertices(size_t first, const GVertex* vertices, size_t count) {
    // g_cloth_rest is every vertex as uploaded; g_cpu_verts the same, of a rigged model.
    if (!g_dev || !g_ctx || !g_vb || !vertices || first > g_cloth_rest.size() || count > g_cloth_rest.size() - first) return false;
    if (count == 0) return true;
    ++g_edited_vertices;
    std::copy_n(vertices, count, g_cloth_rest.begin() + static_cast<std::ptrdiff_t>(first));
    shapes_given_vertices(first, count);
    return upload_vertices(first, count);
}

bool upload_vertices(size_t first, size_t count) {
    if (!g_ctx || !g_vb || first > g_cloth_rest.size() || count > g_cloth_rest.size() - first) return false;
    const GVertex* vertices = g_cloth_rest.data() + first;
    if (g_cpu_verts.size() == g_cloth_rest.size())
        std::copy_n(vertices, count, g_cpu_verts.begin() + static_cast<std::ptrdiff_t>(first));
    if (g_cloth_file_active && g_cloth_work.size() == g_cloth_rest.size())   // the moving cloth's place is set again each frame
        std::copy_n(vertices, count, g_cloth_work.begin() + static_cast<std::ptrdiff_t>(first));
    D3D11_BUFFER_DESC bd{};
    g_vb->GetDesc(&bd);
    if (bd.Usage == D3D11_USAGE_DEFAULT) {
        const UINT size = sizeof(GVertex);
        const D3D11_BOX box{static_cast<UINT>(first) * size, 0, 0, static_cast<UINT>(first + count) * size, 1, 1};
        g_ctx->UpdateSubresource(g_vb.Get(), 0, &box, vertices, 0, 0);
        return true;
    }
    // Uploaded immutable, as every model is: from its first change on, a buffer that can be written.
    bd.Usage = D3D11_USAGE_DEFAULT;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = g_cloth_rest.data();
    ComPtr<ID3D11Buffer> vb;
    if (FAILED(g_dev->CreateBuffer(&bd, &sd, &vb))) return false;
    g_vb = vb;
    return true;
}

bool upload_scene_model(const ModelPreview& model, SceneModelGPU& out) {
    if (!g_dev || model.meshes.empty()) return false;
    std::vector<GVertex> verts;
    std::vector<uint32_t> indices;
    for (const auto& m : model.meshes) {
        uint32_t voff = static_cast<uint32_t>(verts.size());
        SubMesh s;
        s.indexStart = static_cast<UINT>(indices.size());
        s.matIndex = m.materialIndex;
        s.overlay = m.materialIndex < model.materials.size() && model.materials[m.materialIndex].overlay;
        s.hasSkin = false; // props render static (no per-scene skinning)
        verts.insert(verts.end(), m.vertices.begin(), m.vertices.end());
        for (uint32_t i : m.indices) indices.push_back(voff + i);
        s.indexCount = static_cast<UINT>(indices.size()) - s.indexStart;
        if (m.materialIndex >= model.materials.size() && !model.materials.empty()) continue;   // an editor helper
        if (s.indexCount) out.subs.push_back(s);
    }
    if (verts.empty() || indices.empty()) return false;

    // Model-space bounds (for map picking + inset framing).
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const auto& v : verts) {
        lo[0] = std::min(lo[0], v.px); hi[0] = std::max(hi[0], v.px);
        lo[1] = std::min(lo[1], v.py); hi[1] = std::max(hi[1], v.py);
        lo[2] = std::min(lo[2], v.pz); hi[2] = std::max(hi[2], v.pz);
    }
    out.center[0] = (lo[0] + hi[0]) * 0.5f; out.center[1] = (lo[1] + hi[1]) * 0.5f;
    out.center[2] = (lo[2] + hi[2]) * 0.5f;
    float ex = hi[0] - lo[0], ey = hi[1] - lo[1], ez = hi[2] - lo[2];
    out.radius = 0.5f * std::sqrt(ex * ex + ey * ey + ez * ez);
    if (!(out.radius > 1e-4f)) out.radius = 1.0f;

    D3D11_BUFFER_DESC bd{}; D3D11_SUBRESOURCE_DATA sd{};
    bd.Usage = D3D11_USAGE_IMMUTABLE; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(GVertex));
    sd.pSysMem = verts.data();
    if (FAILED(g_dev->CreateBuffer(&bd, &sd, &out.vb))) return false;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER; bd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    sd.pSysMem = indices.data();
    if (FAILED(g_dev->CreateBuffer(&bd, &sd, &out.ib))) return false;

    out.mats.clear();   // by position, as build_materials
    for (const auto& m : model.materials) {
        MaterialGPU g;
        for (int k = 0; k < 4; ++k) g.tint[k] = m.tint[k];
        g.isEffect = m.isEffect;
        g.flat = m.flat;
        g.kind = m.kind;
        if (m.diffuseTex >= 0 && m.diffuseTex < static_cast<int>(model.textures.size())) {
            const auto& t = model.textures[m.diffuseTex];
            g.srv = make_srv(t.rgba, t.width, t.height);
            g.cutout = diffuse_has_holes(m, t);
        }
        if (!m.isEffect && m.normalTex >= 0 && m.normalTex < static_cast<int>(model.textures.size())) {
            const auto& t = model.textures[m.normalTex];
            g.srvNormal = make_srv(t.rgba, t.width, t.height);
        }
        if (m.hasRenderState) {
            g.blend = make_blend_state_from_bgfx(m.renderState);
            g.partStraight = ((m.renderState >> 12) & 0xf) == 5;   // bgfx source factor SrcAlpha
            g.partInk = sprite_ink(m);
            g.partSoft = m.softFade;
        }
        out.mats.push_back(std::move(g));
    }
    out.ok = true;
    return true;
}

void clear_scene() {
    g_scene_models.clear();
    g_scene_game_scrolls = false;
    g_scene_insts.clear();
    g_scene_mode = false;
    g_scene_shown = false;
    g_focus_model = -1;
}

void set_scene(const std::vector<ModelPreview>& models, const std::vector<SceneInstance>& instances) {
    clear_model();
    clear_scene();
    if (!g_dev || models.empty() || instances.empty()) return;

    g_scene_models.resize(models.size());
    for (size_t i = 0; i < models.size(); ++i) upload_scene_model(models[i], g_scene_models[i]);

    // Two bounding boxes: `plo/phi` = PROPS only, `lo/hi` = props + terrain. The
    // terrain plane spans the WHOLE map rect (often 6k-30k units wide) while the
    // actual content (props/buildings) clusters in a small part of it, so framing
    // on the combined box pushes the camera so far out that the props render tiny
    // -- the "peta daratan terlihat dikompres" symptom. So we frame on the PROP
    // box when there are props, and only fall back to the terrain box for a
    // terrain-only map. The terrain still renders full-size; it just doesn't drag
    // the camera out. COLLISION/ZONE overlays never drive framing (a stray havk
    // volume could blow the box up).
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    float plo[3] = {1e30f, 1e30f, 1e30f}, phi[3] = {-1e30f, -1e30f, -1e30f};
    for (const auto& in : instances) {
        if (in.model < 0 || in.model >= static_cast<int>(g_scene_models.size())) continue;
        if (!g_scene_models[in.model].ok) continue;
        SceneInstGPU g;
        g.model = in.model;
        g.world = sceneWorld(in.pos, in.rot, in.scale);
        g.layer = in.layer;
        g_scene_insts.push_back(g);
        if (in.layer == LAYER_COLLISION || in.layer == LAYER_ZONE || in.layer == LAYER_NAVMESH) continue;
        const ModelPreview& mp = models[in.model];
        float r = mp.radius * in.scale;
        // Extra guard: ignore non-finite / absurd extents outright instead of
        // letting one bad instance poison the whole bounding box.
        if (!std::isfinite(r) || r > 200000.0f) continue;
        for (int k = 0; k < 3; ++k) {
            float c = in.pos[k] + mp.center[k] * in.scale;
            if (!std::isfinite(c)) continue;
            lo[k] = std::min(lo[k], c - r);
            hi[k] = std::max(hi[k], c + r);
            if (in.layer == LAYER_PROP) {
                plo[k] = std::min(plo[k], c - r);
                phi[k] = std::max(phi[k], c + r);
            }
        }
    }
    if (g_scene_insts.empty()) return;

    // Prefer the prop box; fall back to the full (prop+terrain) box if no props.
    bool haveProps = plo[0] <= phi[0];
    const float* flo = haveProps ? plo : lo;
    const float* fhi = haveProps ? phi : hi;
    g_scene_center = {(flo[0]+fhi[0])*0.5f, (flo[1]+fhi[1])*0.5f, (flo[2]+fhi[2])*0.5f};
    float ext[3] = {fhi[0]-flo[0], fhi[1]-flo[1], fhi[2]-flo[2]};
    g_scene_radius = 0.5f * std::sqrt(ext[0]*ext[0] + ext[1]*ext[1] + ext[2]*ext[2]);
    if (g_scene_radius < 1e-2f) g_scene_radius = 1.0f;
    // Full box (props + terrain).
    if (lo[0] <= hi[0]) {
        g_scene_lo = {lo[0], lo[1], lo[2]};
        g_scene_hi = {hi[0], hi[1], hi[2]};
    } else {
        g_scene_lo = {flo[0], flo[1], flo[2]};
        g_scene_hi = {fhi[0], fhi[1], fhi[2]};
    }
    g_scene_mode = true;
    g_scene_shown = true;   // a freshly loaded map takes the surface
    reset_view();
}

// Appends more models + instances (e.g. a lazily-loaded zone layer) to the live
// scene without disturbing the camera. instance.model is 0-based over `models`.
void add_scene_models(const std::vector<ModelPreview>& models, const std::vector<SceneInstance>& instances) {
    if (!g_dev || !g_scene_mode || models.empty() || instances.empty()) return;
    int base = static_cast<int>(g_scene_models.size());
    g_scene_models.resize(g_scene_models.size() + models.size());
    for (size_t i = 0; i < models.size(); ++i) upload_scene_model(models[i], g_scene_models[base + i]);
    for (const auto& in : instances) {
        if (in.model < 0 || in.model >= static_cast<int>(models.size())) continue;
        int gm = base + in.model;
        if (!g_scene_models[gm].ok) continue;
        SceneInstGPU g;
        g.model = gm;
        g.world = sceneWorld(in.pos, in.rot, in.scale);
        g.layer = in.layer;
        g_scene_insts.push_back(g);
    }
}

bool scene_active() { return g_scene_mode; }

// A map scene survives a model preview now, so the surface needs to be told
// which of the two to draw. Switching back to the map is free: nothing is
// re-extracted or re-uploaded.
void set_scene_shown(bool on) { g_scene_shown = on && g_scene_mode; }
bool scene_shown() { return g_scene_mode && g_scene_shown; }

// Builds GPU game (bgfx DXBC) materials for the scene models from a set of
// ModelPreviews whose gameMaterials were extracted (want_game). `models` is
// index-aligned with the FIRST models uploaded by set_scene (props/terrain/
// collision); zone models appended later are left on the reconstruction fallback.
// Idempotent: a model already built is skipped. Enables the map "Shader" mode.

bool scene_game_ready() {
    for (const auto& sm : g_scene_models) if (sm.gameOk) return true;
    return false;
}

// --- map focus/inset preview API (forwarded to the file-local implementations) ---
int scene_pick(int sx, int sy);
int pick_scene_instance(int sx, int sy) { return scene_pick(sx, sy); }
void set_scene_focus(int model_index) {
    g_focus_model = (model_index >= 0 && model_index < static_cast<int>(g_scene_models.size())) ? model_index : -1;
}
int scene_focus() { return g_focus_model; }
void set_show_focus(bool on) { g_show_focus = on; }
bool show_focus() { return g_show_focus; }

void set_layer_visible(int layer, bool visible) { if (layer >= 0 && layer < LAYER_COUNT) g_layer_visible[layer] = visible; }
bool layer_visible(int layer) { return (layer >= 0 && layer < LAYER_COUNT) ? g_layer_visible[layer] : false; }

void set_mode(RenderMode mode) { g_mode = mode; }
bool overlays_shown() { return g_mode == RenderMode::Full; }

// --- per-submesh LOD + texture-size selection (single-model path) -----------
int submesh_count() { return static_cast<int>(g_subs.size()); }
const char* submesh_label(int i) {
    return (i >= 0 && i < static_cast<int>(g_subs.size())) ? g_subs[i].label.c_str() : "";
}
const char* submesh_mesh_name(int i) {
    return (i >= 0 && i < static_cast<int>(g_subs.size())) ? g_subs[i].meshName.c_str() : "";
}
int submesh_lod_count(int i) {
    return (i >= 0 && i < static_cast<int>(g_subs.size())) ? static_cast<int>(g_subs[i].lodRanges.size()) : 0;
}
int submesh_vertices(int i, int lod) {
    if (i < 0 || i >= static_cast<int>(g_subs.size())) return 0;
    const std::vector<int>& n = g_subs[i].lodVerts;
    return lod >= 0 && lod < static_cast<int>(n.size()) ? n[static_cast<size_t>(lod)] : 0;
}

// -1 = no highlight. Out-of-range indices clamp to "none" rather than
// crashing, since a stale index from a previously loaded model is otherwise
// easy to leave behind across a model swap.
void set_highlight_submesh(int i) {
    g_highlight_submesh = (i >= 0 && i < static_cast<int>(g_subs.size())) ? i : -1;
}
int highlight_submesh() { return g_highlight_submesh; }
int max_lod_count() {
    int m = 0;
    for (const auto& s : g_subs) m = std::max(m, static_cast<int>(s.lodRanges.size()));
    return m;
}
static void apply_lod(SubMesh& s, int lod) {
    if (s.lodRanges.empty()) return;
    s.lod = std::clamp(lod, 0, static_cast<int>(s.lodRanges.size()) - 1);
    s.indexStart = s.lodRanges[s.lod].first;
    s.indexCount = s.lodRanges[s.lod].second;
}
// sub < 0 => apply to every submesh (global). Out-of-range LODs clamp per submesh.
void set_submesh_lod(int sub, int lod) {
    if (sub < 0) { for (auto& s : g_subs) apply_lod(s, lod); return; }
    if (sub < static_cast<int>(g_subs.size())) apply_lod(g_subs[sub], lod);
}
int submesh_lod(int i) {
    return (i >= 0 && i < static_cast<int>(g_subs.size())) ? g_subs[i].lod : 0;
}
void set_submesh_tex_reduced(int sub, bool reduced) {
    if (reduced) make_reduced_textures();
    if (sub < 0) { for (auto& s : g_subs) s.texReduced = reduced; return; }
    if (sub < static_cast<int>(g_subs.size())) g_subs[sub].texReduced = reduced;
}
bool submesh_tex_reduced(int i) {
    return (i >= 0 && i < static_cast<int>(g_subs.size())) && g_subs[i].texReduced;
}


} // namespace castlemist::render
