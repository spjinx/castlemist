/// @file
/// @brief export_world_folder: the world export's orchestrator
///        (docs/superpowers/specs/2026-10-15-world-export-design.md,
///        "Order of work", "Output folder", "Error handling").
#include "castlemist/core/write_atomic.h"
#include "castlemist/exportgltf/world_folder.h"

#include "castlemist/exportgltf/map_sound_export.h"
#include "castlemist/world/map_sounds.h"
#include "castlemist/world/frame.h"

#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/exportgltf/sound_export.h"
#include "castlemist/exportgltf/star_export.h"
#include "castlemist/exportgltf/world_cell.h"
#include "castlemist/exportgltf/world_decals.h"
#include "castlemist/exportgltf/world_export.h"
#include "castlemist/exportgltf/world_foliage.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/exportgltf/world_probe.h"
#include "castlemist/exportgltf/world_splats.h"
#include "castlemist/exportgltf/world_unity_terrain.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/cells.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/exportgltf/world_looks.h"
#include "castlemist/world/prop_swaps.h"
#include "castlemist/world/surface_rules.h"
#include "castlemist/world/map_piece.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/terrain_bake.h"
#include "castlemist/world/walk.h"

#include "internal.h"
#include "long_path.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace castlemist::exportgltf {

namespace {

namespace fs = std::filesystem;
namespace cw = castlemist::world;
using nlohmann::json;
using Clock = std::chrono::steady_clock;

fs::path u8path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string utf8(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

/// The first fatal error of a pool (dat I/O, a failed write); later ones are dropped.
struct Fatal {
    std::mutex mu;
    std::string error;
    std::atomic<bool> stop{false};
    const std::atomic<bool>* cancel = nullptr;   ///< WorldFolderOptions::cancel
    void set(const std::string& e) {
        std::lock_guard<std::mutex> lk(mu);
        if (error.empty()) error = e;
        stop = true;
    }
    /// True once a fatal error or the cancel flag stops the export.
    bool stopped() {
        if (!stop && cancel && cancel->load()) set("export cancelled");
        return stop;
    }
};

/// Runs body(i) for i in [0, n) on min(threads, n) workers popping an atomic
/// counter. Each thread body is under a catch-all: a world::DatIoError, or any
/// other exception the body does not handle itself, is fatal and stops the pool.
template <class F>
void run_pool(size_t n, unsigned threads, Fatal& fatal, F&& body) {
    if (n == 0) return;
    const unsigned workers = static_cast<unsigned>(std::max<size_t>(1, std::min<size_t>(threads, n)));
    std::atomic<size_t> next{0};
    auto work = [&] {
        try {
            for (size_t i; !fatal.stopped() && (i = next.fetch_add(1)) < n;) body(i);
        } catch (const cw::DatIoError& e) {
            fatal.set(e.what());
        } catch (const std::exception& e) {
            fatal.set(std::string("export: ") + e.what());
        } catch (...) {
            fatal.set("export: unknown exception");
        }
    };
    if (workers == 1) { work(); return; }
    std::vector<std::thread> pool;
    pool.reserve(workers);
    for (unsigned t = 0; t < workers; ++t) pool.emplace_back(work);
    for (auto& th : pool) th.join();
}

bool write_bytes(const fs::path& p, const std::vector<uint8_t>& b) {
    std::ofstream f(long_path(p), std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    f.close();   // the final buffered flush can fail (disk full): check after it
    return !f.fail();
}

uint64_t capped_bytes(int w, int h) { return uint64_t(std::max(w, 0)) * uint64_t(std::max(h, 0)) * 4 * 4 / 3; }

/// The model stage's result for one needed model (kept by model index).
struct ModelOut {
    ManifestModel mm;
    std::vector<std::string> warnings;
    std::vector<TextureIssue> missingTextures;
    std::multimap<std::string, std::pair<uint32_t, std::string>> blitMaterials;
    std::vector<uint32_t> textures;                    ///< distinct texture fileIds
    std::unordered_map<uint32_t, uint64_t> texBytes;   ///< RGBA8 + mips at the cap
    std::vector<uint64_t> clipTokens, allTokens;       ///< animClipTokens, animationTokens
    bool empty = false;                                ///< loaded, but no drawable meshes
    std::vector<VrchatFolderResult::MaterialKey> materialKeys;   ///< per materials.json entry (Task 15d)
    std::map<uint32_t, uint32_t> lookOfSet;            ///< ModelLooks::ofSet
    /// WP04: per material, {amat, how, tier, source, derivable, unhandled, differs} for the materialFacts rollup.
    json facts = json::array();
};

/// WP04: one material's line in the materialFacts rollup (the same reading as its materials.json shaderFacts).
json material_fact_line(const ModelMaterialCPU& mat) {
    const ProfileMatch pm = profile_match(mat, mat.renderState);
    const bool tabled = pm.how == ProfileMatch::How::ById || pm.how == ProfileMatch::How::ByTrait ||
                        pm.how == ProfileMatch::How::ByTwin;
    json f{{"amat", mat.materialFile}, {"how", profile_how_name(pm.how)},
           {"tier", tabled ? json(profile_source_name(pm.source)) : json()}};
    if (!mat.recipe) {
        f["source"] = "none";
        return f;
    }
    const DerivedProfile d = derive_profile(*mat.recipe);
    f["source"] = tabled ? "table" : d.derivable ? "dataflow" : "facts";
    if (!tabled) {
        f["derivable"] = d.derivable;
        f["unhandled"] = mat.recipe->unhandled;
        const json dj = derived_profile_json(d, *pm.p, table_env_scalar(*pm.p, mat.materialFile));
        json differs = json::array();
        for (const auto& [k, v] : dj["differs"].items()) differs.push_back(k);
        f["differs"] = std::move(differs);
    }
    return f;
}

/// WP04: the manifest's materialFacts block over every written model's materials.
json material_facts_json(const std::vector<ModelOut>& mouts) {
    std::map<std::string, size_t> bySource, byHow, byTier;
    struct Def { size_t materials = 0; bool derivable = false; std::set<std::string> unhandled, differs; };
    std::map<uint32_t, Def> defaults;
    size_t n = 0;
    for (const ModelOut& o : mouts) {
        if (!o.mm.ok) continue;
        for (const json& f : o.facts) {
            ++n;
            ++bySource[f.value("source", std::string("none"))];
            ++byHow[f.value("how", std::string("?"))];
            if (f.contains("tier") && f["tier"].is_string()) ++byTier[f["tier"].get<std::string>()];
            if (f["tier"].is_null()) {
                Def& d = defaults[f.value("amat", 0u)];
                ++d.materials;
                d.derivable = d.derivable || f.value("derivable", false);
                if (f.contains("unhandled"))
                    for (const auto& u : f["unhandled"]) d.unhandled.insert(u.get<std::string>());
                if (f.contains("differs"))
                    for (const auto& u : f["differs"]) d.differs.insert(u.get<std::string>());
            }
        }
    }
    json defs = json::array();
    for (const auto& [amat, d] : defaults)
        defs.push_back({{"amat", amat}, {"materials", d.materials}, {"derivable", d.derivable},
                        {"unhandled", std::vector<std::string>(d.unhandled.begin(), d.unhandled.end())},
                        {"derivedDiffers", std::vector<std::string>(d.differs.begin(), d.differs.end())}});
    return {{"version", 1}, {"materials", n}, {"bySource", bySource}, {"byHow", byHow}, {"byTier", byTier},
            {"derivedProfilesApplied", use_derived_profiles()}, {"gatedFields", derived_gate_fields()},
            {"defaultAmats", std::move(defs)}};
}

/// The pools of one export: dat textures by fileId (W8) and generated images
/// and Poiyomi maps by content (Task 15d), both under textures/.
struct Pools {
    std::shared_ptr<SharedImagePool> dat, generated;
    /// WP07: every written model's shaderFacts, once each (shader_facts.json at the folder root).
    std::shared_ptr<ShaderFactsTable> facts = std::make_shared<ShaderFactsTable>();
};

/// WP07: writes the shared shaderFacts table as <dir>/shader_facts.json; false on a failed write.
bool write_shader_facts(const fs::path& dir, const ShaderFactsTable& t) {
    const std::string text = t.dump();
    return write_bytes(dir / "shader_facts.json", std::vector<uint8_t>(text.begin(), text.end()));
}

/// The texture swap and shader value sets of the props an export writes (world_looks.h).
struct UsedSwaps {
    cw::PropSwaps swaps;
    std::vector<std::vector<uint32_t>> ofModel;   ///< per scene model: the sets a written prop has
    explicit UsedSwaps(const cw::WorldScene& scene) : swaps(cw::prop_swaps(scene)), ofModel(scene.models.size()) {}
    void add(uint32_t prop) {
        const int32_t k = prop < swaps.ofProp.size() ? swaps.ofProp[prop] : -1;
        if (k >= 0) used_.insert(static_cast<uint32_t>(k));
    }
    void done() {
        for (uint32_t k : used_) ofModel[swaps.sets[k].model].push_back(k);
    }
private:
    std::set<uint32_t> used_;
};

/// The model's folder and file name: "<fileId>", and "_<name>" for another set of its materials.
std::string model_id(const cw::PropModel& m) {
    std::string id = std::to_string(m.fileId);
    if (!m.permutation) return id;
    id += '_';
    for (const char c : castlemist::model::labelName64(m.permutation)) id += c == ' ' ? '-' : c;
    return id;
}

/// The names (mesh_node_name) of the parts @p m hides under each clip ("" = none), or null for none at all.
json hidden_parts_json(const ModelPreview& m, const std::string& stem) {
    json out;
    auto add = [&](const std::string& clip, uint64_t token) {
        const std::vector<int> hidden = placed_hidden_parts(m, token);
        if (hidden.empty()) return;
        json names = json::array();
        for (size_t i = 0; i < m.meshes.size(); ++i)
            if (mesh_drawable(m.meshes[i]) && std::binary_search(hidden.begin(), hidden.end(), m.meshes[i].sourceIndex))
                names.push_back(mesh_node_name(m, i, stem));
        if (!names.empty()) out[clip] = std::move(names);
    };
    add("", 0);
    for (size_t c = 0; c < m.animClips.size() && c < m.animClipTokens.size(); ++c) add(m.animClips[c].name, m.animClipTokens[c]);
    return out;
}

/// One material's colour layers for models[].colorLayers, bottom first (null: it has none, or a texture
/// was not written). Textures by file id: textures/<fileId>.png.
json color_layers_json(const ModelPreview& m, const ModelMaterialCPU& mat) {
    static constexpr const char* kCurve[] = {"2x", "x", "1-x", "2x-1", "2-2x"};   // LayerCurve, clamped to 0..1
    bool ok = true;
    auto tex = [&](const ModelLayerTextureCPU& t) {
        ok = ok && t.texIndex >= 0 && static_cast<size_t>(t.texIndex) < m.textures.size() &&
             !m.textures[static_cast<size_t>(t.texIndex)].rgba.empty();
        json j{{"texture", t.fileId}, {"uv", t.uv}};
        if (t.scale != 1) j["uvScale"] = t.scale;
        return j;
    };
    json out = json::array();
    for (const ModelColorLayerCPU& l : mat.colorLayers) {
        json j = tex(l.tex);
        if (out.empty()) {
            j["weight"] = json::array();
        } else {
            json w = json::array();
            for (const auto& f : l.weight) {
                json x = tex(f.tex);
                x["channel"] = std::string(1, "rgba"[f.channel & 3]);
                x["curve"] = kCurve[static_cast<size_t>(f.curve)];
                w.push_back(std::move(x));
            }
            j["weight"] = std::move(w);
            if (l.scale != 1) j["strength"] = l.scale;
            if (l.facing) j["upFall"] = {l.fall[0], l.fall[1]};
        }
        json by = json::array();
        for (const auto& t : l.times) {
            json x = tex(t.tex);
            x["fade"] = t.fade;
            by.push_back(std::move(x));
        }
        j["multiply"] = std::move(by);
        if (l.color[0] != 1 || l.color[1] != 1 || l.color[2] != 1) j["color"] = {l.color[0], l.color[1], l.color[2]};
        j["placementColor"] = l.modelColor;
        out.push_back(std::move(j));
    }
    return ok && !out.empty() ? out : json();
}

/// Fills the preview's textures from the capped decode, measures it, writes
/// models/<fileId>/ and releases it. A null load or a failed write fails the
/// model only; world::DatIoError reaches the pool (fatal).
void export_one_model(const cw::WorldScene& scene, uint32_t mi, ModelSource& src, const fs::path& dir,
                      const WorldFolderOptions& opts, const Pools& pools, const UsedSwaps& used, ModelOut& out,
                      bool materialsOnly = false) {
    const uint32_t fileId = scene.models[mi].fileId;
    ManifestModel& mm = out.mm;
    mm.index = mi;
    mm.fileId = fileId;
    const uint64_t permutation = scene.models[mi].permutation;
    const std::string id = model_id(scene.models[mi]);
    if (permutation) mm.permutation = castlemist::model::labelName64(permutation);
    std::shared_ptr<ModelPreview> m = permutation ? src.load_permutation(mi, fileId, permutation) : src.load(mi, fileId);
    if (!m) { mm.error = "model did not load"; return; }
    append_cloth_meshes(*m);   // drawn in game as simulated cloth: exported in its rest shape
    append_lightning_meshes(*m);   // chains and beams: a mesh-less effect model is not empty
    mm.meshes = static_cast<int>(m->meshes.size());
    mm.materialCount = static_cast<int>(m->materials.size());
    mm.wind = model_wind(*m);   // world-foliage spec D7: recorded, not acted on (D10)
    mm.tintMaterials = model_tint_materials(*m);
    if (m->meshes.empty() && !m->hasEffects()) {   // empty, not broken: counted apart (review M2)
        mm.error = "This model has no drawable meshes to export.";
        mm.empty = true;
        out.empty = true;
        return;
    }
    try {
        // The placements' looks: more materials, after the model's own (world_looks.h).
        const size_t ownMaterials = m->materials.size(), ownTextures = m->textures.size();
        const ModelLooks looks = add_model_looks(*m, used.swaps, used.ofModel[mi], id, [&](uint32_t f) {
            const auto t = src.texture(f, opts.maxTextureSize);
            return t && !t->mips.empty() && t->width > 0 && t->height > 0 &&
                   t->mips[0].size() >= size_t(t->width) * size_t(t->height) * 4;
        });
        // Textures: mip 0 of the capped decode, as the map window draws them.
        std::vector<std::shared_ptr<const CappedTexture>> capped(m->textures.size());
        std::set<uint32_t> ids;
        for (size_t i = 0; i < m->textures.size(); ++i) {
            ModelTextureCPU& t = m->textures[i];
            std::shared_ptr<const CappedTexture> c = src.texture(t.fileId, opts.maxTextureSize);
            const bool ok = c && !c->mips.empty() && c->width > 0 && c->height > 0 &&
                            c->mips[0].size() >= size_t(c->width) * size_t(c->height) * 4;
            t.rgba.clear();
            if (ok) {
                t.rgba = c->mips[0];
                t.width = c->width;
                t.height = c->height;
                t.hasCutout = c->hasCutout;   // measured on the pixels, which a header-only load cannot
                capped[i] = c;
            }
            if (i < ownTextures && t.fileId != 0 && ids.insert(t.fileId).second) {
                out.textures.push_back(t.fileId);
                if (ok) out.texBytes[t.fileId] = capped_bytes(c->width, c->height);
            }
        }
        for (const auto& [tex, b] : out.texBytes) mm.textureBytes += b;

        // Task 15b: levels, switch distances, triangles per level; the stand-in meshes by the
        // node names models/<fileId>/<fileId>.glb gives them.
        mm.lods = model_lods_json(*m, id);
        mm.hiddenParts = hidden_parts_json(*m, id);
        for (const ModelMaterialCPU& mat : m->materials)
            if (mat.placement_tints() && std::find(mm.colorMaterials.begin(), mm.colorMaterials.end(), material_name(mat)) == mm.colorMaterials.end())
                mm.colorMaterials.push_back(material_name(mat));
        // models[].triangles is LOD0, as lods.triangles[0] counts it (model_lod_triangles): the
        // drawable meshes less the far stand-ins (lods.farTriangles), which only the last LOD
        // draws and the foliage patches leave out (FoliagePatches.PartsOf) -- or, for a model of
        // stand-ins only, its far stand-ins, which Unity draws as LOD0 (R13-3). Cell budgets
        // (CellStats::modelTriangles) and foliage patch sizes use this count.
        mm.triangles = model_lod_triangles(*m, 1)[0];
        for (const auto& clip : m->animClips) mm.clips.push_back(clip.name);
        out.clipTokens = m->animClipTokens;
        out.allTokens = m->animationTokens;

        for (ModelMaterialCPU& mat : m->materials) {
            if (looks.lookOf[static_cast<size_t>(&mat - m->materials.data())] < 0)
                for (const auto& [file, slot] : mat.blitSlots)
                    out.blitMaterials.emplace(slot, std::pair{mat.index, material_name(mat)});
            const bool hasDiffuse = mat.diffuseTex >= 0 && static_cast<size_t>(mat.diffuseTex) < m->textures.size();
            const CappedTexture* d = hasDiffuse ? capped[static_cast<size_t>(mat.diffuseTex)].get() : nullptr;
            // No render state (a wantGame = false load): the pixel guesses the
            // map window makes (world_alpha_mode, src/render/world_materials.h).
            if (!mat.hasRenderState && d) {
                if (!mat.isEffect && d->looksLikeEffect) mat.isEffect = true;   // model_preview.cpp's map-path rule
                if (d->hasCutout && cw::dark_coverage(d->mips[0])) mm.darkDecalMaterials.push_back(material_name(mat));
            }
            // uvScroll: prop_materials' rule (world_materials.h): a diffuse on UV0/UV1, and
            // the first texTransforms entry on its own UV set that animates.
            if (!hasDiffuse || mat.diffuseUv > 1) continue;
            for (const ModelTexTransformCPU& tt : mat.texTransforms) {
                if (tt.uvIndex != mat.diffuseUv || !cw::tex_transform_animates(tt)) continue;
                mm.uvScroll.push_back({{"material", material_name(mat)},
                                       {"uvIndex", tt.uvIndex},
                                       {"scroll", {tt.scroll[0], tt.scroll[1]}}});
                break;
            }
        }
        // Task 15d: per material, the key input the importers act on beside materials.json:
        // its dark-decal switch and its uvScroll entry. Both go by material name
        // (models[].darkDecalMaterials, uvScroll), so every material of that name has them.
        for (size_t i = 0; i < ownMaterials; ++i) out.facts.push_back(material_fact_line(m->materials[i]));   // WP04
        std::vector<json> keyExtras, layers;
        for (const ModelMaterialCPU& mat : m->materials) {
            layers.push_back(color_layers_json(*m, mat));
            const std::string name = material_name(mat);
            json x{{"darkDecal", std::find(mm.darkDecalMaterials.begin(), mm.darkDecalMaterials.end(), name) !=
                                     mm.darkDecalMaterials.end()},
                   {"uvScroll", nullptr}};
            for (const json& u : mm.uvScroll)
                if (u["material"] == name) {
                    x["uvScroll"] = {{"uvIndex", u["uvIndex"]}, {"scroll", u["scroll"]}};
                    break;
                }
            if (!layers.back().is_null()) x["colorLayers"] = layers.back();
            keyExtras.push_back(std::move(x));
        }

        const fs::path folder = dir / "models" / id;
        VrchatFolderOptions vo;
        vo.gltf.rootMatrix = map_to_gltf_root(1.0);
        vo.gltf.imageDirUtf8 = utf8(folder / "Images");   // generated images (bakes) only
        vo.gltf.imageUriPrefix = "Images/";
        vo.gltf.sharedImages = pools.dat;                 // dat textures: <out>/textures/<fileId>.png (W8)
        vo.gltf.sharedImageUriPrefix = "../../textures/"; // from models/<fileId>/<fileId>.glb
        vo.gltf.uv1CopyToUv4 = true;                      // GW2 UV1 also in UV4: Unity's lightmapper owns UV1
        vo.gltf.allUvSets = true;                         // a shader's UV set is its VS's choice (189632)
        vo.gltf.vertexColors = true;                      // GW2 vertex colours: effect parameters (2591650)
        vo.gltf.exportLods = true;                        // Task 15b: <node>_LOD1 / _LOD2 (world_lods.h)
        // Task 15d: generated images and Poiyomi maps once per content in textures/gen/,
        // and every material keyed by its content (materials.json "key", glTF extras).
        vo.gltf.generatedImages = pools.generated;
        vo.gltf.generatedImageUriPrefix = "../../textures/gen/";
        vo.generatedMaps = pools.generated;
        vo.generatedMapsPrefix = "../../textures/gen/";
        vo.materialKeys = true;
        vo.materialKeyExtras = std::move(keyExtras);
        vo.lookOf = looks.lookOf;
        vo.shaderFacts = pools.facts;                     // WP07: shader_facts.json, one table per export
        vo.shaderFactsFile = "../../shader_facts.json";
        const VrchatFolderResult r = write_vrchat_folder(*m, utf8(folder), id, fileId, vo);
        out.missingTextures = r.missingTextures;
        // 2026-10-25: the model's sounds (its AMSP sound script) beside the glb.
        std::string sounds;
        mm.soundScript = m->soundScript;
        if (r.ok && opts.sounds && !materialsOnly && m->soundScript)
            if (const auto tpl = castlemist::tpl::get_or_auto_load()) {
                std::vector<std::string> sw;
                sounds = write_model_sounds(*m, [&](uint32_t f) { return src.file(f); }, *tpl, utf8(folder), id, sw);
                for (const std::string& w : sw) out.warnings.push_back("models: " + id + ": " + w);
            }
        m.reset();   // the preview is released once written
        // WP04 --materials-only: the glb was built for the material keys only; the target keeps its own.
        if (materialsOnly && r.ok && !r.glb.empty()) {
            std::error_code rec;
            fs::remove(long_path(u8path(r.glb)), rec);
        }
        for (const std::string& w : r.warnings) out.warnings.push_back("models: " + id + ": " + w);
        if (!r.ok) {
            mm.error = r.error.empty() ? "VRChat folder not written" : r.error;
            return;
        }
        mm.ok = true;
        mm.folder = "models/" + id;
        mm.glb = mm.folder + "/" + id + ".glb";
        mm.materials = mm.folder + "/materials.json";
        if (!sounds.empty()) mm.sounds = mm.folder + "/" + sounds;
        out.materialKeys = r.materialKeys;
        for (const auto& k : r.materialKeys) mm.materialKeys.push_back(k.key);
        for (size_t k = 0; k < layers.size() && k < r.materialKeys.size(); ++k)
            if (!layers[k].is_null())
                mm.colorLayers.push_back({{"material", r.materialKeys[k].name}, {"key", r.materialKeys[k].key}, {"layers", layers[k]}});
        mm.looks = model_looks_json(looks);
        out.lookOfSet = looks.ofSet;
    } catch (const cw::DatIoError&) {
        throw;
    } catch (const std::exception& e) {
        mm.ok = false;
        mm.error = std::string("model export failed: ") + e.what();
    }
}

/// One written cell (kept by cell index); `written` false = omitted.
struct CellOut {
    bool written = false;
    ManifestCell mc;
    size_t unbaked = 0;
    std::vector<std::string> warnings;
    size_t foliageSkipped = 0, foliageFailedModel = 0, foliageEmptyModel = 0, foliageScatter = 0, foliageDensity = 0;
    std::vector<uint32_t> foliageModels;   ///< scene.models indices with a written record
    /// The cell's records (models as manifest positions), written to foliage/<id>.bin after
    /// the unityTerrain stage, which sets their bit 3 (world-foliage spec D7).
    std::vector<FoliageRecord> records;
    std::vector<uint8_t> albedoRgb;        ///< the baked albedo, kept for the unityTerrain tiles
    std::vector<uint8_t> normalRgb;        ///< the baked ground normals (2026-10-27), for the same tiles
    std::vector<uint8_t> specMask;         ///< the terrain shader's specular mask (2026-10-27), W*H bytes
    std::vector<uint8_t> wetMask;          ///< and its reflection mask, W*H bytes
};

/// What the cell stage needs to write the foliage records (world-foliage spec D7).
struct FoliageCtx {
    FoliageExport mode = FoliageExport::Off;
    std::vector<uint32_t> manifestPos;   ///< scene.models index -> models[] position, UINT32_MAX = not exported
    std::vector<char> modelOk;           ///< by scene.models index
    std::vector<char> modelEmpty;        ///< by scene.models index: loaded, no drawable meshes
    std::vector<uint64_t> triangles;     ///< by scene.models index (LOD0, as measured)
};

/// The cell's records (sorted, models as manifest positions), with their counts.
std::vector<FoliageRecord> cell_foliage_kept(const cw::WorldScene& s, const cw::Cell& c, const FoliageCtx& f,
                                             CellOut& out) {
    std::vector<FoliageRecord> kept;
    if (f.mode == FoliageExport::Off || c.foliage.empty()) return kept;
    const std::vector<FoliageRecord> recs = cell_foliage_records(s, c, f.mode, out.foliageSkipped);
    kept.reserve(recs.size());
    for (FoliageRecord r : recs) {
        const uint32_t mi = r.model;
        if (mi >= f.manifestPos.size() || f.manifestPos[mi] == UINT32_MAX || !f.modelOk[mi]) {
            // Nothing to draw either way; an empty model is not a failure (final review M1).
            if (mi < f.modelEmpty.size() && f.modelEmpty[mi]) ++out.foliageEmptyModel;
            else ++out.foliageFailedModel;
            continue;
        }
        r.model = f.manifestPos[mi];
        const uint16_t source = uint16_t((r.flags >> kFoliageSourceShift) & 3u);
        if (source == uint16_t(cw::ZoneSource::Scatter)) ++out.foliageScatter;
        if (source == uint16_t(cw::ZoneSource::Density)) ++out.foliageDensity;
        if (r.flags & kFoliageFlagCollider) ++out.mc.colliderTrees;
        out.mc.foliageTriangles += f.triangles[mi];
        if (out.foliageModels.empty() || out.foliageModels.back() != mi) out.foliageModels.push_back(mi);
        kept.push_back(r);
        ++out.mc.foliageRecords;
    }
    return kept;
}

std::vector<uint8_t> foliage_bytes(const std::vector<FoliageRecord>& recs) {
    std::vector<uint8_t> bytes(recs.size() * kFoliageRecordBytes);
    for (size_t i = 0; i < recs.size(); ++i) encode_foliage_record(recs[i], bytes.data() + i * kFoliageRecordBytes);
    return bytes;
}

void export_one_cell(const cw::WorldScene& s, const cw::Cell& c, const cw::TextureLookup& lookup,
                     const std::unordered_map<int64_t, size_t>& chunkAt, const fs::path& dir,
                     const WorldFolderOptions& opts, const FoliageCtx& fol, const std::vector<char>& ownCollider,
                     Fatal& fatal, CellOut& out, const std::vector<CellDecal>* decals = nullptr) {
    CellMesh terrain = build_cell_terrain(s.terrain, c, &out.warnings);
    cut_cell_ground(terrain, s, c);
    const CellMesh water = build_cell_water(s, c, opts.waterTexelsPerChunk);
    // 2026-10-25: a prop whose model can be demolished (@p ownCollider, by scene.models index)
    // gets its own collision (PropCollider_<prop>), so the Unity importer can switch it off.
    std::vector<CellMesh> colliders;
    std::vector<std::pair<uint32_t, CellMesh>> propColliders;
    if (opts.collision) {
        std::vector<uint32_t> own;
        for (uint32_t p : c.props)
            if (p < s.props.size() && s.props[p].model < ownCollider.size() && ownCollider[s.props[p].model]) own.push_back(p);
        const CellCollisionSplit split = split_cell_collision(s, c, own);
        colliders = build_collider_parts(s, c, split.shared);
        for (const auto& [prop, instances] : split.props) {
            std::vector<CellMesh> parts = build_collider_parts(s, c, instances, SIZE_MAX);
            if (!parts.empty()) {
                propColliders.emplace_back(prop, std::move(parts.front()));
                out.mc.propColliders.push_back(prop);
            }
        }
    }
    out.records = cell_foliage_kept(s, c, fol, out);
    if (terrain.vertices() == 0 && water.vertices() == 0 && colliders.empty() && c.props.empty() && out.records.empty() &&
        (!decals || decals->empty()))
        return;

    const fs::path cellsDir = dir / "cells";
    CellImages img;
    out.mc.cell = &c;
    out.mc.glb = "cells/" + c.id + ".glb";

    if (terrain.vertices() > 0) {
        const int T = opts.texelsPerChunk, W = c.w * T, H = c.h * T;
        std::vector<uint8_t> rgb(size_t(W) * size_t(H) * 3, 128);
        cw::BakeSettings bs;
        bs.texelsPerChunk = T;
        bs.groundRepeats = opts.groundRepeats;
        bs.srgbColour = opts.srgbColour;
        std::vector<uint8_t> chunk;
        for (int y = c.cy0; y < c.cy0 + c.h; ++y)
            for (int x = c.cx0; x < c.cx0 + c.w; ++x) {
                const auto it = chunkAt.find(int64_t(y) * (int64_t(1) << 32) + x);
                if (it == chunkAt.end()) continue;   // no chunk there: stays grey, not a chunk to count
                if (!cw::bake_chunk_albedo(s.terrain.chunks[it->second], lookup, bs, chunk)) ++out.unbaked;
                if (chunk.size() < size_t(T) * T * 3) continue;
                for (int j = 0; j < T; ++j)
                    std::copy_n(chunk.begin() + ptrdiff_t(size_t(j) * T * 3), size_t(T) * 3,
                                rgb.begin() + ptrdiff_t(((size_t(y - c.cy0) * T + j) * W + size_t(x - c.cx0) * T) * 3));
            }
        // A piece of a map: the ground outside is not in the pictures either.
        static constexpr uint8_t kNoGround[3] = {128, 128, 128}, kFlatGround[3] = {128, 128, 255}, kDryGround[1] = {0};
        if (s.piece) cw::blank_outside(s.bounds, c.rect, W, H, 3, kNoGround, rgb);
        const std::vector<uint8_t> png = encode_png_pixels(W, H, 3, rgb);
        const std::string name = c.id + "_albedo.png";
        if (png.empty() || !write_bytes(cellsDir / name, png)) {
            fatal.set("cannot write " + utf8(cellsDir / name));
            return;
        }
        img.albedoUri = name;
        out.mc.albedo = "cells/" + name;
        out.mc.albedoW = W;
        out.mc.albedoH = H;
        if (opts.unityTerrain) {
            out.albedoRgb = std::move(rgb);   // the unityTerrain tiles assemble it
            // 2026-10-27: and the ground normals, on the same texel grid (default flat)
            std::vector<uint8_t> nrm(size_t(W) * size_t(H) * 3, 128), spec(size_t(W) * size_t(H), 0), wet(size_t(W) * size_t(H), 0), chunkSpec, chunkWet;
            for (size_t i = 2; i < nrm.size(); i += 3) nrm[i] = 255;
            for (int y = c.cy0; y < c.cy0 + c.h; ++y)
                for (int x = c.cx0; x < c.cx0 + c.w; ++x) {
                    const auto it = chunkAt.find(int64_t(y) * (int64_t(1) << 32) + x);
                    if (it == chunkAt.end()) continue;
                    cw::bake_chunk_normal(s.terrain.chunks[it->second], lookup, bs, chunk, &chunkSpec, &chunkWet);
                    if (chunk.size() < size_t(T) * T * 3 || chunkSpec.size() < size_t(T) * T || chunkWet.size() < size_t(T) * T) continue;
                    for (int j = 0; j < T; ++j) {
                        const size_t row = (size_t(y - c.cy0) * T + j) * W + size_t(x - c.cx0) * T;
                        std::copy_n(chunk.begin() + ptrdiff_t(size_t(j) * T * 3), size_t(T) * 3, nrm.begin() + ptrdiff_t(row * 3));
                        std::copy_n(chunkSpec.begin() + ptrdiff_t(size_t(j) * T), size_t(T), spec.begin() + ptrdiff_t(row));
                        std::copy_n(chunkWet.begin() + ptrdiff_t(size_t(j) * T), size_t(T), wet.begin() + ptrdiff_t(row));
                    }
                }
            if (s.piece) {
                cw::blank_outside(s.bounds, c.rect, W, H, 3, kFlatGround, nrm);
                cw::blank_outside(s.bounds, c.rect, W, H, 1, kDryGround, spec);
                cw::blank_outside(s.bounds, c.rect, W, H, 1, kDryGround, wet);
            }
            out.normalRgb = std::move(nrm);
            out.specMask = std::move(spec);
            out.wetMask = std::move(wet);
        }
    }

    if (water.vertices() > 0 && cw::water_has_preset(s)) {
        const int WT = opts.waterTexelsPerChunk;
        std::vector<uint8_t> rgba;
        if (cw::bake_cell_water(s, c.rect, c.w * WT, c.h * WT, opts.srgbColour, rgba)) {
            static constexpr uint8_t kNoWater[4] = {0, 0, 0, 0};
            if (s.piece) cw::blank_outside(s.bounds, c.rect, c.w * WT, c.h * WT, 4, kNoWater, rgba);
            const std::string name = c.id + "_water.png";
            const std::vector<uint8_t> png = encode_png_pixels(c.w * WT, c.h * WT, 4, rgba);
            if (png.empty() || !write_bytes(cellsDir / name, png)) {
                fatal.set("cannot write " + utf8(cellsDir / name));
                return;
            }
            img.waterUri = name;
            out.mc.water = "cells/" + name;
        }
    }

    // The cell's foliage records are written after the unityTerrain stage (it sets bit 3).

    for (const CellMesh& m : colliders) out.mc.colliderTriangles += m.idx.size() / 3;
    out.mc.colliderParts = colliders.size();
    std::string err;
    if (!write_cell_gltf(utf8(cellsDir / (c.id + ".glb")), c, terrain, water.vertices() ? &water : nullptr, colliders,
                         img, &err, &propColliders, decals)) {
        fatal.set("cannot write " + utf8(cellsDir / (c.id + ".glb")) + ": " + err);
        return;
    }
    out.written = true;
}

/// The output folder rule (world_folder.h).
bool prepare_dir(const fs::path& d, const std::string& dirUtf8, bool overwrite, std::string& error) {
    std::error_code ec;
    const fs::path ld = long_path(d, true);   // the clear walks children that may be past MAX_PATH
    if (fs::exists(ld, ec)) {
        if (!fs::is_directory(ld, ec)) { error = "output folder not empty: " + dirUtf8; return false; }
        // list_entries (Win32), never directory_iterator: past MAX_PATH the latter
        // lists the current folder's names instead (B02-F01, long_path.h).
        std::vector<fs::path> entries;
        if (!list_entries(d, entries, ec)) { error = "cannot read output folder " + dirUtf8 + ": " + ec.message(); return false; }
        if (!entries.empty()) {
            if (!overwrite) { error = "output folder not empty: " + dirUtf8; return false; }
            if (!is_world_export_folder(dirUtf8)) {
                error = "output folder not empty: " + dirUtf8 +
                        (fs::exists(ld / "manifest.json", ec)
                             ? " (its manifest.json is not a castlemist world export, so it is not replaced)"
                             : " (no manifest.json: not a previous world export, so it is not replaced)");
                return false;
            }
            // manifest.json first: an interrupted clear never leaves a manifest
            // describing a folder that is half gone.
            fs::remove(ld / "manifest.json", ec);
            if (ec) { error = "cannot clear " + utf8(d / "manifest.json") + ": " + ec.message(); return false; }
            if (!list_entries(d, entries, ec)) { error = "cannot read output folder " + dirUtf8 + ": " + ec.message(); return false; }
            for (const fs::path& p : entries)
                if (!remove_tree(p, ec)) {
                    error = "cannot clear " + utf8(d / p.filename()) + ": " + ec.message();
                    return false;
                }
        }
    }
    make_dirs(d / "cells", ec);
    if (!ec) make_dirs(d / "models", ec);
    if (!ec) make_dirs(d / "textures", ec);   // the manifest names it even when empty
    if (ec) { error = "cannot create " + dirUtf8 + ": " + ec.message(); return false; }
    return true;
}

/// Folder size by kind (WorldFolderReport::bytes).
std::map<std::string, uint64_t> folder_bytes(const fs::path& d) {
    std::map<std::string, uint64_t> b = {{"prop-textures", 0}, {"terrain", 0}, {"geometry", 0}, {"sky", 0}, {"foliage", 0},
                                          {"unity-terrain", 0}};
    const fs::path ld = long_path(d, true);
    std::error_code ec;
    // The first folder below @p d, by string: lexically_relative does not split the
    // extended-length `\\?\C:\...` paths walk_files gives (libstdc++), so every top
    // came out empty and prop-textures / terrain were always 0.
    using Str = fs::path::string_type;
    const Str base = ld.native();
    const fs::path::value_type seps[] = {'\\', '/', 0};
    walk_files(d, ec, [&](const fs::path& f, uint64_t n) {
        const Str& w = f.native();
        std::string top;
        if (w.size() > base.size() + 1 && w.compare(0, base.size(), base) == 0 &&
            (w[base.size()] == '\\' || w[base.size()] == '/')) {
            const Str rest = w.substr(base.size() + 1);
            const size_t cut = rest.find_first_of(seps);
            if (cut != Str::npos) top = utf8(fs::path(rest.substr(0, cut)));
        }
        const std::string ext = utf8(f.extension());
        if (top == "sky") b["sky"] += n;
        else if (ext == ".glb" || ext == ".fbx") b["geometry"] += n;
        else if (ext == ".png" && (top == "models" || top == "textures")) b["prop-textures"] += n;
        else if (ext == ".png" && top == "cells") b["terrain"] += n;
        else if (ext == ".bin" && top == "foliage") b["foliage"] += n;
        else if (top == "terrain") b["unity-terrain"] += n;
    });
    return b;
}

/// The manifest's sky block from what write_skybox wrote: the first mode
/// written in its own folder is the default; its equirect when baked.
json sky_block(const fs::path& dir) {
    std::ifstream in(long_path(dir / "sky" / "sky.json"), std::ios::binary);
    if (!in) return nullptr;
    json sj;
    try { sj = json::parse(in); } catch (...) { return nullptr; }
    if (!sj.contains("modes") || !sj["modes"].is_array()) return nullptr;
    for (const json& m : sj["modes"]) {
        if (!m.is_object() || !m.value("aliasOf", json()).is_null()) continue;
        const bool baked = m.value("baked", false), skybox = m.value("skybox", false);
        if (!baked && !skybox) continue;
        const std::string name = m.value("name", std::string());
        if (name.empty()) continue;
        return {{"json", "sky/sky.json"},
                {"default", name},
                {"equirect", baked ? json("sky/" + name + "/baked/equirect.png") : json(nullptr)}};
    }
    return nullptr;
}

/// Task 15d: the manifest's sharedMaterials block -- one entry per material key,
/// in first-use order over models[] (position, then materials.json order).
/// name: the most common display name of the key's slots, the smallest on a tie;
/// model / material: the first slot with usedByMeshes (else the first slot),
/// which the Unity importer builds the shared material from.
json shared_materials_json(const std::vector<ModelOut>& mouts, const SharedImagePool& gen) {
    struct Agg {
        std::map<std::string, size_t> names;
        size_t model = 0, material = 0, slots = 0;
        std::set<size_t> models;
        bool used = false;
    };
    std::vector<std::string> order;
    std::map<std::string, Agg> agg;
    for (size_t p = 0; p < mouts.size(); ++p) {
        if (!mouts[p].mm.ok) continue;
        const auto& keys = mouts[p].materialKeys;
        for (size_t j = 0; j < keys.size(); ++j) {
            auto [it, fresh] = agg.try_emplace(keys[j].key);
            Agg& a = it->second;
            if (fresh) { order.push_back(keys[j].key); a.model = p; a.material = j; }
            if (keys[j].usedByMeshes && !a.used) { a.used = true; a.model = p; a.material = j; }
            ++a.names[keys[j].name];
            ++a.slots;
            a.models.insert(p);
        }
    }
    json entries = json::array();
    for (const std::string& k : order) {
        const Agg& a = agg.at(k);
        std::string name;
        size_t best = 0;
        for (const auto& [n, c] : a.names)   // std::map: ascending, so the first of the most common wins
            if (c > best) { best = c; name = n; }
        entries.push_back({{"key", k}, {"name", name}, {"model", a.model}, {"material", a.material},
                           {"slots", a.slots}, {"models", a.models.size()}, {"usedByMeshes", a.used}});
    }
    return {{"generatedMaps", {{"dir", "textures/gen"}, {"count", gen.written()}, {"bytes", gen.bytes_written()},
                               {"bytesRequested", gen.bytes_requested()}}},
            {"entries", std::move(entries)}};
}

} // namespace

namespace {

/// The export itself; may throw (export_world_folder catches). @p manifestWritten
/// is set once manifest.json exists, so a later exception can remove it.
json file_or_null(uint32_t f) { return f ? json(f) : json(nullptr); }

/// WP13: "" when every number in @p v is finite, else the path of the first one that is not.
std::string first_non_finite_value(const json& v, const std::string& path = "") {
    if (v.is_number_float()) return std::isfinite(v.get<double>()) ? std::string() : (path.empty() ? std::string("value") : path);
    if (v.is_array()) {
        for (size_t i = 0; i < v.size(); ++i) {
            const std::string b = first_non_finite_value(v[i], path + "[" + std::to_string(i) + "]");
            if (!b.empty()) return b;
        }
    } else if (v.is_object()) {
        for (auto it = v.begin(); it != v.end(); ++it) {
            const std::string b = first_non_finite_value(it.value(), path + "." + it.key());
            if (!b.empty()) return b;
        }
    }
    return {};
}

/// WP13: the manifest `audio` block, writing audio/<script>/ and music/<playlist>/ (see the 7i step).
json map_audio_json(const cw::WorldScene& scene, ModelSource& src, const fs::path& dir, const WorldFolderOptions& opts,
                    const std::map<uint32_t, uint32_t>& modelScripts, const std::set<uint32_t>& keptProps,
                    std::vector<std::string>& warnings) {
    namespace cm = castlemist::model;
    const auto& A = scene.extras.audio;
    const auto tpl = castlemist::tpl::get_or_auto_load();
    auto readFile = [&](uint32_t f) { return src.file(f); };
    auto tokenJson = [](uint64_t t) { return json{{"id", std::to_string(t)}, {"name", cm::detokenizeName64(t)}}; };

    // The scripts and how each was found.
    json scripts = json::object();
    std::vector<cm::Extractor::ScriptLinks> mapLinks;   // the ambient and region scripts' links (music)
    std::set<uint32_t> done;
    std::vector<std::pair<uint32_t, int>> queue;          // (script, depth)
    auto want = [&](uint32_t f, int depth) { if (f && !done.count(f)) { done.insert(f); queue.emplace_back(f, depth); } };

    // Ambient slots (world/map_sounds.h): audi, else the map object's slots 56 (surface) / 64 (underwater),
    // each for day and night. Other sound sources (prop sounds, weather sounds) will join through the same
    // `want` queue: a script is written once, however many uses name it.
    const cw::MapAmbience amb = cw::map_ambience(scene);
    if (amb.objectsDisagree)
        warnings.push_back("audio: the map content objects name different ambience scripts; the first object's (" +
                           std::to_string(amb.objectDataId) + ") is used");
    json ambient = json::object();
    for (cw::MapSoundKind kind : {cw::MapSoundKind::AmbientDaySurface, cw::MapSoundKind::AmbientDayUnderwater,
                                  cw::MapSoundKind::AmbientNightSurface, cw::MapSoundKind::AmbientNightUnderwater}) {
        json slot = nullptr;
        if (const cw::MapSoundUse* u = amb.find(kind)) {
            slot = {{"script", u->script}, {"source", u->source}};
            if (u->source == "contentObject") { slot["contentObject"] = u->contentObject; slot["field"] = u->field; }
            want(u->script, 0);
        }
        ambient[cw::map_sound_key(kind)] = slot;
    }
    if (amb.uses.empty())
        warnings.push_back(std::string("audio: no map ambience: no map object names an ambience script") +
                           (scene.mapDef.source.empty() ? " (content objects not read: pass --cmap or an index DB)" : ""));

    json regions = json::array();
    for (const auto& r : A.regions) {
        for (uint32_t f : {r.sourceDay, r.ambientDay, r.sourceNight, r.ambientNight, r.interior}) want(f, 0);
        float pu[3], ou[3];
        cw::map_to_unity(r.position, pu);
        cw::map_to_unity(r.orientation, ou);
        json pts = json::array(), upts = json::array();
        for (size_t i = 0; i + 2 < r.points.size(); i += 3) {
            float u[3];
            cw::map_to_unity(&r.points[i], u);
            pts.push_back({r.points[i], r.points[i + 1], r.points[i + 2]});
            upts.push_back({u[0], u[1], u[2]});
        }
        json j = {{"guid", std::to_string(r.guid)}, {"regionType", r.regionType}, {"overrideMode", r.overrideMode},
                  {"sourceDay", file_or_null(r.sourceDay)}, {"ambientDay", file_or_null(r.ambientDay)},
                  {"sourceNight", file_or_null(r.sourceNight)}, {"ambientNight", file_or_null(r.ambientNight)},
                  {"interior", file_or_null(r.interior)}, {"exteriorVolume", r.exteriorVolume}, {"priority", r.priority},
                  {"points", pts}, {"unityPoints", upts}, {"map", {r.position[0], r.position[1], r.position[2]}},
                  {"unity", {pu[0], pu[1], pu[2]}}, {"orientation", {r.orientation[0], r.orientation[1], r.orientation[2]}},
                  {"fadeBand", r.fadeBand}, {"height", r.height}, {"radius", r.radius}, {"flags", r.flags}};
        if (!first_non_finite_value(j).empty()) { warnings.push_back("audio: region " + std::to_string(r.guid) + " left out: a non-finite number"); continue; }
        regions.push_back(std::move(j));
    }

    // Write each script (and its scriptRef[] scripts, depth 2).
    size_t written = 0, files = 0;
    for (size_t qi = 0; qi < queue.size() && qi < 256; ++qi) {
        const auto [f, depth] = queue[qi];
        json sj = {{"sidecar", nullptr}, {"sounds", 0}, {"read", false}, {"depth", depth}};
        if (tpl && opts.sounds) {
            std::vector<std::string> sw;
            const fs::path folder = dir / "audio" / std::to_string(f);
            const ScriptSounds ss = write_script_sounds(f, readFile, *tpl, utf8(folder), sw);
            for (const std::string& w : sw) warnings.push_back(w.rfind("audio:", 0) == 0 ? w : "audio: " + std::to_string(f) + ": " + w);
            sj["read"] = ss.read;
            sj["sounds"] = ss.sounds;
            if (!ss.sidecar.empty()) {
                sj["sidecar"] = "audio/" + std::to_string(f) + "/" + ss.sidecar;
                ++written;
                std::error_code ec;
                std::vector<DirEntry> sounds;   // list_entries, not directory_iterator (B02-F01)
                if (list_entries(folder / "sounds", sounds, ec))
                    for (const DirEntry& e : sounds) files += e.kind == EntryKind::File ? 1 : 0;
            }
            sj["musicCue"] = ss.links.musicCue ? tokenJson(ss.links.musicCue) : json(nullptr);
            json refs = json::array(), handlers = json::array();
            for (const auto& [name, file] : ss.links.scriptRefs) {
                refs.push_back({{"name", cm::detokenizeName64(name)}, {"script", file_or_null(file)}});
                if (depth < 2) want(file, depth + 1);
            }
            for (const auto& [name, code] : ss.links.handlerCode) handlers.push_back({{"name", cm::detokenizeName64(name)}, {"byteCodeBytes", code.size()}});
            sj["scriptRefs"] = refs;
            sj["handlers"] = handlers;
            if (depth == 0 && ss.read) mapLinks.push_back(ss.links);
        }
        scripts[std::to_string(f)] = sj;
    }
    if (!queue.empty())
        warnings.push_back("audio: " + std::to_string(written) + " of " + std::to_string(queue.size()) +
                           " map scripts written to audio/<script>/ (" + std::to_string(files) + " sound files)" +
                           (opts.sounds ? "" : "; --no-sounds: none written"));

    // env blocks' audio tokens (PackMapEnvDataAudio*.token), as stored.
    json envTokens = json::array();
    for (const auto& b : scene.extras.spawns.blocks) {
        if (b.audio.empty()) continue;
        json t = json::array();
        for (uint64_t a : b.audio) {
            json tj = tokenJson(a);
            // The weather sound the token names (content type 266), when the content packs were read.
            if (a && scene.mapDef.soundsRead) tj["script"] = file_or_null(cw::weather_sound_script(scene.mapDef, a));
            t.push_back(std::move(tj));
        }
        envTokens.push_back({{"block", b.kind}, {"index", b.index}, {"name", b.name}, {"tokens", t}});
    }

    // Music.
    json music = json::array();
    json settings = nullptr;
    float distanceScale = 1;
    if (scene.audioSettingsScript && tpl) {
        cm::Extractor::AudioSettings S;
        const std::vector<uint8_t> bytes = src.file(scene.audioSettingsScript);
        try {
            if (!bytes.empty()) S = cm::Extractor(bytes, *tpl).parseAudioSettings();
        } catch (const std::exception& e) {
            warnings.push_back("music: audio settings " + std::to_string(scene.audioSettingsScript) + ": " + e.what());
        }
        settings = {{"script", scene.audioSettingsScript}, {"present", S.present}, {"playlists", S.playlists.size()},
                    {"musicConditions", S.musicConditions.size()}};
        if (!S.present) {
            warnings.push_back("music: AMSP " + std::to_string(scene.audioSettingsScript) +
                               " has no audioSettings (the global settings AMSP moves with patches: pass --audio-settings <id>)");
        } else {
            distanceScale = std::isfinite(S.distanceScale) ? S.distanceScale : 1.0f;
            std::vector<std::string> names;
            for (const auto& o : scene.mapDef.objects) for (const std::string& n : o.strings) names.push_back(n);
            const std::vector<MusicPick> picks = resolve_map_music(S, mapLinks, names);
            if (picks.empty()) warnings.push_back("music: no playlist found");
            for (const MusicPick& pk : picks) {
                const auto& P = S.playlists[pk.playlist];
                const std::string name = cm::detokenizeName64(P.name);
                json fl = json::array();
                size_t ok = 0;
                for (const auto& f : P.files) {
                    std::string path;
                    if (opts.sounds) {
                        std::vector<std::string> mw;
                        const std::string fn = write_audio_file(f.fileId, readFile, utf8(dir / "music" / name), mw);
                        for (const std::string& w : mw) warnings.push_back("music: " + name + ": " + w);
                        if (!fn.empty()) { path = "music/" + name + "/" + fn; ++ok; }
                    }
                    fl.push_back({{"fileId", f.fileId}, {"path", path.empty() ? json(nullptr) : json(path)},
                                  {"weight", f.weight}, {"volume", f.volume}});
                }
                json m = {{"playlist", name}, {"token", std::to_string(P.name)}, {"index", pk.playlist},
                          {"when", pk.when}, {"resolvedBy", pk.resolvedBy},
                          {"status", pk.resolvedBy == "musicCue" ? "stored" : "UNPROVEN"},
                          {"files", fl}, {"initialSilence", {P.initialSilence[0], P.initialSilence[1]}},
                          {"intervalSilence", {P.intervalSilence[0], P.intervalSilence[1]}},
                          {"maxPlayLength", {P.maxPlayLength[0], P.maxPlayLength[1]}},
                          {"fadeIn", P.fadeIn}, {"fadeOut", P.fadeOut}, {"volume", P.volume},
                          {"iterateMode", P.iterateMode}, {"flags", P.flags}};
                if (!first_non_finite_value(m).empty()) { warnings.push_back("music: " + name + " left out: a non-finite number"); continue; }
                music.push_back(std::move(m));
                warnings.push_back("music: playlist " + name + " (" + pk.when + ", by " + pk.resolvedBy + "): " +
                                   std::to_string(ok) + " of " + std::to_string(P.files.size()) + " files written");
            }
        }
    } else if (!scene.audioSettingsScript) {
        warnings.push_back("music: no audio settings script (--audio-settings 0)");
    }

    // Prop sounds and weather sounds (map_sound_export.h), each sound file once.
    json mapSounds = nullptr;
    if (!opts.mapSounds || !opts.sounds) {
        warnings.push_back("map sounds: prop and weather sounds were switched off: none written");
    } else if (!scene.mapDef.soundsRead) {
        warnings.push_back("map sounds: the content packs were not read (they need the index DB), so no prop or "
                           "weather sounds were written");
    } else if (tpl) {
        const MapSoundsReport ms = write_map_sounds(scene, readFile, *tpl, utf8(dir), modelScripts, &keptProps);
        for (const std::string& l : ms.log) warnings.push_back(l);
        mapSounds = ms.manifest;
    }

    json surfaces = nullptr;
    if (scene.extras.surfaces.present) {
        const auto& F = scene.extras.surfaces;
        json attrs = json::array();
        for (const auto& a : F.attributes)
            attrs.push_back({{"id", std::to_string(a.id)}, {"sound", tokenJson(a.sound)}, {"flags", a.flags},
                             {"name", a.name}, {"category", a.category}});
        surfaces = {{"version", F.version}, {"attributes", attrs}, {"terrainOverrides", F.terrainOverrides},
                    {"propOverrides", F.propOverrides}, {"status", "report-only"}};
    }
    json deps = json::array();
    for (const auto& [f, fl] : A.deps) deps.push_back({{"fileId", f}, {"flags", fl}});

    return {{"present", A.present},
            {"version", A.version},
            {"ambient", ambient},
            {"regions", regions},
            {"regionTools", A.regionTools},
            {"deps", deps},
            {"scripts", scripts},
            {"envTokens", envTokens},
            {"mapSounds", mapSounds},
            {"settings", settings},
            {"distanceScale", distanceScale},
            {"music", music},
            {"surfaces", surfaces},
            {"status", "UNPROVEN"},
            {"note", "audi chunk as stored; it is empty on every retail map, so the ambience comes from the map "
                     "content object: slot 56 is the surface bed (its scripts hold day and night sounds), slot 64 the "
                     "underwater bed (ambient.*.source; likely, from what the scripts hold: the client's reader was not "
                     "read). Each script is audio/<script>/<script>_sounds.json (the model sidecar format) "
                     "+ sounds/; music files are music/<playlist>/<fileId>.<ext>. Region semantics (regionType, "
                     "overrideMode, prism vs sphere) and every music resolution but musicCue are UNPROVEN"}};
}

WorldFolderReport export_world_folder_impl(const cw::WorldScene& scene, ModelSource& src, const sky::SkyInputs* sky,
                                           const std::string& dirUtf8, const WorldFolderOptions& opts,
                                           bool& manifestWritten) {
    WorldFolderReport rep;
    rep.dir = dirUtf8;
    auto t = Clock::now();
    auto lap = [&](const char* stage) {
        const auto now = Clock::now();
        rep.seconds[stage] = std::chrono::duration<double>(now - t).count();
        t = now;
    };
    if (opts.texelsPerChunk < 1 || opts.waterTexelsPerChunk < 1 || opts.maxTextureSize < 1) {
        rep.error = "texelsPerChunk, waterTexelsPerChunk and maxTextureSize must be positive";
        return rep;
    }
    const fs::path dir = u8path(dirUtf8);
    const unsigned threads = opts.threads > 0 ? static_cast<unsigned>(opts.threads)
                                              : std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::string> warnings;
    Fatal fatal;
    fatal.cancel = opts.cancel;

    // 1. The cells the region keeps, without stats (no splits): their props name the needed models.
    //    A region that keeps nothing is refused before the folder is touched.
    std::vector<uint32_t> needed;
    UsedSwaps used(scene);
    {
        const cw::CellPlan first = cw::partition_cells(scene, cw::CellStats{}, opts.budget, opts.region);
        if (!opts.region.whole() && first.cells.empty()) {
            const cw::ChunkRegion& g = opts.region;
            rep.error = "region " + std::to_string(g.cx0) + "," + std::to_string(g.cy0) + "," + std::to_string(g.cx1) +
                        "," + std::to_string(g.cy1) + " keeps no cells (the terrain is " +
                        std::to_string(scene.terrain.chunksX) + " x " + std::to_string(scene.terrain.chunksY) +
                        " chunks)";
            return rep;
        }
        std::vector<char> use(scene.models.size(), 0);
        for (const cw::Cell& c : first.cells)
            for (uint32_t pi : c.props)
                if (pi < scene.props.size() && scene.props[pi].model < use.size()) {
                    use[scene.props[pi].model] = 1;
                    used.add(pi);
                }
        used.done();
        // Zone-only models are used too (world-foliage spec D2, D7): the models of the
        // zone instances in the kept cells that the foliage mode keeps.
        if (opts.foliage != FoliageExport::Off)
            for (const cw::Cell& c : first.cells)
                for (uint32_t zi : c.foliage) {
                    if (zi >= scene.zones.instances.size()) continue;
                    const cw::ZoneInstance& z = scene.zones.instances[zi];
                    if (opts.foliage == FoliageExport::Colliders && z.source != cw::ZoneSource::Collider) continue;
                    if (z.model < use.size()) use[z.model] = 1;
                }
        for (uint32_t i = 0; i < use.size(); ++i) if (use[i]) needed.push_back(i);
    }
    if (!prepare_dir(dir, dirUtf8, opts.overwrite, rep.error)) return rep;
    lap("world-cells");

    if (scene.piece) {   // it may hold no model at all, and the manifest names the folder
        std::error_code ec;
        make_dirs(dir / "textures" / "gen", ec);
    }
    // 2. The model stage; dat textures go once into the shared pool (W8).
    Pools pools;
    pools.dat = std::make_shared<SharedImagePool>(utf8(dir / "textures"));
    pools.generated = std::make_shared<SharedImagePool>(utf8(dir / "textures" / "gen"));   // Task 15d
    const auto& pool = pools.dat;
    std::vector<ModelOut> mouts(needed.size());
    if (opts.progress) {
        opts.progress->next("Saving the models");
        opts.progress->count(0, needed.size(), "models");
    }
    run_pool(needed.size(), threads, fatal, [&](size_t k) {
        export_one_model(scene, needed[k], src, dir, opts, pools, used, mouts[k]);
        if (opts.progress) opts.progress->add_done();
    });
    src.release_textures();   // W9: the models are written; their textures are not needed again
    lap("models");
    if (fatal.stopped()) { rep.error = fatal.error; return rep; }

    std::vector<const ModelOut*> outOf(scene.models.size(), nullptr);
    for (const ModelOut& o : mouts) {
        outOf[o.mm.index] = &o;
        rep.missingTextures.insert(rep.missingTextures.end(), o.missingTextures.begin(), o.missingTextures.end());
    }

    // 2026-11-10: the placements' texture swaps (prp2 blitTextures; manifest instances[].blit) into the shared
    // pool as textures/<fileId>.png, decoded as the models' own textures are (capped at maxTextureSize).
    {
        std::set<uint32_t> blits;
        for (const cw::PropInstance& p : scene.props)
            for (uint32_t f : p.blit)
                if (f) blits.insert(f);
        std::map<uint32_t, extract::MissingTextureReason> failedBlits;
        for (uint32_t id : blits) {
            const auto tex = src.texture(id, opts.maxTextureSize);
            const int w = tex ? tex->width : 0, h = tex ? tex->height : 0;
            if (!tex || tex->mips.empty() || w <= 0 || h <= 0 || tex->mips[0].size() < size_t(w) * h * 4) {
                failedBlits.emplace(id, src.texture_failure(id));
                continue;
            }
            std::string err;
            if (!pool->ensure(id, [&] { return encode_png_pixels(w, h, 4, tex->mips[0]); }, &err))
                failedBlits.emplace(id, extract::MissingTextureReason::WriteFailed);
        }
        if (!failedBlits.empty()) {
            // The importer uses these slot names to pick a material's swap target.
            const auto& slots = cw::kPropBlitSlots;
            for (const cw::PropInstance& p : scene.props) {
                if (p.model >= outOf.size()) continue;
                for (size_t i = 0; i < std::size(p.blit); ++i) {
                    auto failure = failedBlits.find(p.blit[i]);
                    if (failure == failedBlits.end()) continue;
                    const uint32_t modelId = scene.models[p.model].fileId;
                    const std::string slot = i < std::size(slots) ? slots[i] : "";
                    const std::string role = slot.empty() ? "texture swap" : "texture swap " + slot;
                    const ModelOut* model = outOf[p.model];
                    if (model && model->blitMaterials.contains(slot)) {
                        const auto [begin, end] = model->blitMaterials.equal_range(slot);
                        for (auto it = begin; it != end; ++it)
                            rep.missingTextures.push_back({modelId, it->second.first, it->second.second,
                                                           p.blit[i], role, failure->second});
                    } else {
                        rep.missingTextures.push_back({modelId, {}, {}, p.blit[i], role, failure->second});
                    }
                }
            }
            warnings.push_back(failedBlits.size() == 1
                                   ? std::string("1 texture swap file is missing. Those props keep their old textures.")
                                   : std::to_string(failedBlits.size()) +
                                         " texture swap files are missing. Those props keep their old textures.");
        }
    }

    if (opts.progress) opts.progress->next("Saving the ground textures");
    // 3. partition_cells from the measurements.
    cw::CellStats st;
    st.modelTriangles.assign(scene.models.size(), 0);
    st.modelTextures.assign(scene.models.size(), {});
    for (const ModelOut& o : mouts) {
        if (!o.mm.ok) continue;
        st.modelTriangles[o.mm.index] = o.mm.triangles;
        st.modelTextures[o.mm.index] = o.textures;
        for (const auto& [id, b] : o.texBytes) st.textureBytes[id] = b;
    }
    st.bakedBytesPerChunk = uint64_t(opts.texelsPerChunk) * opts.texelsPerChunk * 3 +
                            uint64_t(opts.waterTexelsPerChunk) * opts.waterTexelsPerChunk * 4;
    const cw::CellPlan plan = cw::partition_cells(scene, st, opts.budget, opts.region);
    warnings.insert(warnings.end(), plan.warnings.begin(), plan.warnings.end());
    if (plan.propsOutsideRegion)
        warnings.push_back("cells: " + std::to_string(plan.propsOutsideRegion) +
                           " placements and collision instances outside the region left out");
    if (plan.foliageOutsideRegion && opts.foliage != FoliageExport::Off)
        warnings.push_back("foliage: " + std::to_string(plan.foliageOutsideRegion) +
                           " zone instances outside the region left out");
    for (const ModelOut& o : mouts) {
        warnings.insert(warnings.end(), o.warnings.begin(), o.warnings.end());
        if (!o.mm.ok)
            warnings.push_back("models: " + std::to_string(o.mm.fileId) + (o.mm.empty ? " empty: " : " failed: ") +
                               o.mm.error);
    }

    // 4. The kept cells' terrain textures, once each.
    std::unordered_map<int64_t, size_t> chunkAt;   // (cy << 32) + cx -> terrain.chunks index
    for (size_t i = 0; i < scene.terrain.chunks.size(); ++i)
        chunkAt.emplace(int64_t(scene.terrain.chunks[i].cy) * (int64_t(1) << 32) + scene.terrain.chunks[i].cx, i);
    std::vector<size_t> keptChunks;
    for (const cw::Cell& c : plan.cells) {
        if (c.all) continue;
        for (int y = c.cy0; y < c.cy0 + c.h; ++y)
            for (int x = c.cx0; x < c.cx0 + c.w; ++x) {
                const auto it = chunkAt.find(int64_t(y) * (int64_t(1) << 32) + x);
                if (it != chunkAt.end()) keptChunks.push_back(it->second);
            }
    }
    std::sort(keptChunks.begin(), keptChunks.end());
    const std::vector<uint32_t> texIds =
        scene.terrain.present ? cw::terrain_texture_ids(scene.terrain, &keptChunks) : std::vector<uint32_t>{};
    std::vector<std::shared_ptr<const CappedTexture>> terrainTex(texIds.size());
    run_pool(texIds.size(), threads, fatal,
             [&](size_t k) { terrainTex[k] = src.texture(texIds[k], opts.maxTextureSize); });
    src.release_textures();   // W9: terrainTex holds them until the cells are baked
    lap("terrain-textures");
    if (fatal.stopped()) { rep.error = fatal.error; return rep; }
    std::unordered_map<uint32_t, const CappedTexture*> texById;
    auto mapTextureIssue = [&](uint32_t id, const std::string& role, extract::MissingTextureReason reason) {
        rep.missingTextures.push_back({0, {}, {}, id, role, reason});
    };
    for (size_t k = 0; k < texIds.size(); ++k) {
        if (terrainTex[k] && !terrainTex[k]->mips.empty()) texById.emplace(texIds[k], terrainTex[k].get());
        else mapTextureIssue(texIds[k], "terrain", src.texture_failure(texIds[k]));
    }
    const cw::TextureLookup lookup = [&texById](uint32_t id) -> const CappedTexture* {
        const auto it = texById.find(id);
        return it == texById.end() ? nullptr : it->second;
    };

    // 4b. The map's decals (dcal), as the map window draws them (world_decals.h): each one that has a look and
    //     whose position lies in a kept cell becomes a Decal_<id> node of that cell's glb, projected on the
    //     terrain and on the props it names, with its picture baked into textures/gen/. Its own textures go
    //     into the shared pool too; the raw AMAT and constants are in cells[].decals[].material.
    const auto& decalList = scene.extras.decals.decals;
    const DecalExport decals = export_world_decals({scene, plan.cells, src, *pools.dat, *pools.generated, opts.maxTextureSize,
                                                    [&](size_t n, const std::function<void(size_t)>& f) { run_pool(n, threads, fatal, f); },
                                                    [&](uint32_t id, extract::MissingTextureReason r) { mapTextureIssue(id, "decal", r); }});
    if (fatal.stopped()) { rep.error = fatal.error; return rep; }
    if (!decals.summary.empty()) warnings.push_back(decals.summary);
    lap("decals");

    // 5. Bake and write each cell, and its foliage records (world-foliage spec D7).
    FoliageCtx fol;
    fol.mode = scene.zones.present ? opts.foliage : FoliageExport::Off;
    fol.manifestPos.assign(scene.models.size(), UINT32_MAX);
    fol.modelOk.assign(scene.models.size(), 0);
    fol.modelEmpty.assign(scene.models.size(), 0);
    fol.triangles.assign(scene.models.size(), 0);
    for (size_t k = 0; k < mouts.size(); ++k) {
        const uint32_t mi = mouts[k].mm.index;
        fol.manifestPos[mi] = static_cast<uint32_t>(k);
        fol.modelOk[mi] = mouts[k].mm.ok ? 1 : 0;
        fol.modelEmpty[mi] = mouts[k].mm.empty ? 1 : 0;
        fol.triangles[mi] = mouts[k].mm.triangles;
    }
    if (fol.mode != FoliageExport::Off) {
        bool any = false;
        for (const cw::Cell& c : plan.cells) any = any || !c.foliage.empty();
        std::error_code ec;
        if (any) make_dirs(dir / "foliage", ec);
        if (ec) {
            rep.error = "cannot create " + utf8(dir / "foliage") + ": " + ec.message();
            return rep;
        }
    }
    // Models with a "Demolish" clip (any case): their props get their own collision.
    std::vector<char> ownCollider(scene.models.size(), 0);
    for (const ModelOut& o : mouts)
        for (const std::string& clip : o.mm.clips) {
            std::string low = clip;
            std::transform(low.begin(), low.end(), low.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
            if (low == "demolish" && o.mm.index < ownCollider.size()) ownCollider[o.mm.index] = 1;
        }
    std::vector<CellOut> couts(plan.cells.size());
    if (opts.progress) {
        opts.progress->next("Saving the pieces of the map");
        opts.progress->count(0, plan.cells.size(), "pieces");
    }
    run_pool(plan.cells.size(), threads, fatal, [&](size_t k) {
        export_one_cell(scene, plan.cells[k], lookup, chunkAt, dir, opts, fol, ownCollider, fatal, couts[k], &decals.nodes[k]);
        if (opts.progress) opts.progress->add_done();
    });
    lap("cells");
    if (fatal.stopped()) { rep.error = fatal.error; return rep; }

    // 5b. The unityTerrain tiles (world-foliage spec D7), before the records are written:
    //     the Terrain trees get flag bit 3 here.
    json unityTerrain = nullptr;
    if (opts.unityTerrain && scene.terrain.present) {
        std::vector<std::vector<FoliageRecord>> recs(plan.cells.size());
        std::vector<std::vector<uint8_t>> albedo(plan.cells.size()), normals(plan.cells.size()), specs(plan.cells.size()), wets(plan.cells.size());
        for (size_t k = 0; k < couts.size(); ++k) {
            if (!couts[k].written) continue;
            recs[k] = std::move(couts[k].records);
            albedo[k] = std::move(couts[k].albedoRgb);
            normals[k] = std::move(couts[k].normalRgb);
            specs[k] = std::move(couts[k].specMask);
            wets[k] = std::move(couts[k].wetMask);
        }
        std::vector<ManifestModel> mm;
        mm.reserve(mouts.size());
        for (const ModelOut& o : mouts) mm.push_back(o.mm);
        UnityTerrainInput ui;
        ui.scene = &scene;
        ui.plan = &plan;
        ui.cellAlbedoRgb = &albedo;
        ui.cellNormalRgb = &normals;
        ui.cellSpecMask = &specs;
        ui.cellWetMask = &wets;
        ui.texelsPerChunk = opts.texelsPerChunk;
        ui.records = &recs;
        ui.models = &mm;
        std::string err;
        unityTerrain = write_unity_terrain(ui, utf8(dir), warnings, &err);
        if (!err.empty()) { rep.error = err; return rep; }
        for (size_t k = 0; k < couts.size(); ++k) {
            couts[k].albedoRgb = {};
            if (couts[k].written) couts[k].records = std::move(recs[k]);
        }
        lap("unity-terrain");
        if (opts.groundLayers && unityTerrain.is_object()) {
            TerrainSplatOptions so;
            so.groundRepeats = opts.groundRepeats;
            const TerrainSplatReport sr = export_terrain_splats(scene, src, utf8(dir / "terrain-splats~"), so);
            for (const std::string& w : sr.warnings) warnings.push_back("ground layers: " + w);
            if (!sr.ok) warnings.push_back("ground layers: not written: " + sr.error);
            lap("ground-layers");
        }
    }

    // 5c. Each written cell's foliage records (world-foliage spec D7), only when it has any.
    run_pool(couts.size(), threads, fatal, [&](size_t k) {
        CellOut& c = couts[k];
        if (!c.written || c.records.empty()) return;
        const std::string name = plan.cells[k].id + ".bin";
        if (!write_bytes(dir / "foliage" / name, foliage_bytes(c.records))) {
            fatal.set("cannot write " + utf8(dir / "foliage" / name));
            return;
        }
        c.mc.foliageFile = "foliage/" + name;
        if (const std::vector<uint8_t> colors = foliage_colors(c.records); !colors.empty()) {
            c.mc.foliageColors = "foliage/" + plan.cells[k].id + ".colors.bin";
            if (!write_bytes(dir / c.mc.foliageColors, colors)) {
                fatal.set("cannot write " + utf8(dir / c.mc.foliageColors));
                return;
            }
        }
        c.records = {};
    });
    if (fatal.stopped()) { rep.error = fatal.error; return rep; }
    std::vector<ManifestCell> mcells;
    size_t unbaked = 0, folSkipped = 0, folFailed = 0, folEmpty = 0, folScatter = 0, folDensity = 0;
    std::vector<char> folUsed(mouts.size(), 0);   // models[] positions with a written record
    for (const CellOut& c : couts) {
        warnings.insert(warnings.end(), c.warnings.begin(), c.warnings.end());
        unbaked += c.unbaked;
        folSkipped += c.foliageSkipped;
        folFailed += c.foliageFailedModel;
        folEmpty += c.foliageEmptyModel;
        if (!c.written) continue;
        mcells.push_back(c.mc);
        folScatter += c.foliageScatter;
        folDensity += c.foliageDensity;
        for (uint32_t mi : c.foliageModels) folUsed[fol.manifestPos[mi]] = 1;
    }
    if (folSkipped)
        warnings.push_back("foliage: " + std::to_string(folSkipped) + " placements with a degenerate transform skipped");
    if (folFailed)
        warnings.push_back("foliage: " + std::to_string(folFailed) + " placements of failed or missing models skipped");
    if (folEmpty)
        warnings.push_back("foliage: " + std::to_string(folEmpty) +
                           " placements of empty models (no drawable meshes) skipped");
    if (unbaked) warnings.push_back("terrain: " + std::to_string(unbaked) + " chunks with no usable colour texture baked grey");
    texById.clear();
    terrainTex.clear();

    // 6. The sky.
    json skyJson = nullptr, liveStars = nullptr;
    if (!opts.sky) {
        // not asked for: sky null, nothing to say
    } else if (!sky) {
        warnings.push_back("sky: no sky inputs; sky: null");
    } else {
        sky::SkyExportOptions so;
        so.approximate = opts.skyApproximate;
        so.cancel = opts.cancel;   // R24 M1: a held sky file must not outlast the app's shutdown wait
        // 2026-10-25: the texture sky cards go to manifest.environment.skyCards, which the Unity
        // importer draws turning (GW2SkyCards); the bake leaves them out so they do not show twice.
        // Material cards (no Unity port) stay in the bake.
        sky::SkyInputs baked = *sky;
        auto& cards = baked.sky.cards;
        cards.erase(std::remove_if(cards.begin(), cards.end(),
                                   [](const castlemist::model::Extractor::MapSkyCard& k) { return k.materialFile == 0; }),
                    cards.end());
        if (opts.stars3d) {   // the stars as files of their own, so the bake leaves them out
            if (can_export_live_stars(baked)) {
                std::string why;
                liveStars = write_live_stars(baked, utf8(dir), why);
                if (liveStars.is_null()) { rep.error = why; return rep; }
                baked.sky.starFile = 0;
            } else {
                warnings.push_back("stars: this map has no stars that can be shown in 3D; the baked sky is as without the option");
            }
        }
        if (opts.progress) opts.progress->next("Baking the sky");
        const sky::SkyExportReport sr = sky::write_skybox(baked, utf8(dir), "sky", so);
        if (sr.cancelled && fatal.stopped()) { rep.error = fatal.error; return rep; }   // "export cancelled"
        if (!sr.ok && sr.error.rfind("cannot ", 0) == 0) { rep.error = "sky: " + sr.error; return rep; }
        for (const std::string& w : sr.warnings) warnings.push_back("sky: " + w);
        if (sr.ok) skyJson = sky_block(dir);
        if (!sr.ok) warnings.push_back("sky: " + sr.error + "; sky: null");
        else if (skyJson.is_null()) warnings.push_back("sky: sky.json names no written mode; sky: null");
    }
    lap("sky");
    if (fatal.stopped()) { rep.error = fatal.error; return rep; }

    // 7. The probe and the spawn: a ray down (+Z) from above the region centre.
    std::string err;
    if (!write_frame_probe(utf8(dir / "probe.glb"), &err)) { rep.error = "cannot write probe.glb: " + err; return rep; }
    json spawn = nullptr;
    {
        float lo[2] = {0, 0}, hi[2] = {0, 0};
        bool any = false;
        for (const ManifestCell& mc : mcells) {
            const cw::Cell& c = *mc.cell;
            if (!any) { lo[0] = c.rect[0]; lo[1] = c.rect[1]; hi[0] = c.rect[2]; hi[1] = c.rect[3]; any = true; }
            lo[0] = std::min(lo[0], c.rect[0]); lo[1] = std::min(lo[1], c.rect[1]);
            hi[0] = std::max(hi[0], c.rect[2]); hi[1] = std::max(hi[1], c.rect[3]);
        }
        if ((!any || scene.piece) && scene.hasBounds) { lo[0] = scene.bounds[0]; lo[1] = scene.bounds[1]; hi[0] = scene.bounds[2]; hi[1] = scene.bounds[3]; }
        const cw::CollisionIndex ci = cw::CollisionIndex::build(scene, true);
        if (!ci.empty()) {
            float blo[3], bhi[3];
            ci.bounds(blo, bhi);
            const float origin[3] = {0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), blo[2] - 1000.f};
            const float down[3] = {0, 0, 1};
            if (auto hit = ci.raycast(origin, down, bhi[2] - blo[2] + 2000.f))
                spawn = {{"map", {hit->point[0], hit->point[1], hit->point[2]}}};
        }
        if (spawn.is_null()) warnings.push_back("spawn: no ground under the region centre; spawn: null");
    }

    // 7b. The colour lookup texture of the environment's effect slot (the day slot 0, as
    //     world_environment_json picks it; else none).
    //     Every CLUT read (24 files, 2026-10-22) is a plain 2D DDS, 256 x 16 BGRA8:
    //     16 slices of 16 x 16, red along x in a slice, green down the rows (row 0
    //     green 0), blue the slice. The PNG is written bottom-up (green 0 on the
    //     last row) so that Unity, which puts a PNG's first row at v = 1, sees
    //     green rise with v as its LUT strips do. Whether the client samples it
    //     that way is UNPROVEN (the effect import is not traced).
    // The env effects' colour LUTs (environment/clut_<fileId>.png): dataGlobal's (effect slot 0) as `clut`, and
    // (2026-11-10) every zone's (dataLocalArray effect slots) under clut["zones"][fileId].
    std::string clutError;
    auto writeClut = [&](uint32_t id) -> json {
        const auto tex = src.texture(id, 4096);
        const int w = tex ? tex->width : 0, h = tex ? tex->height : 0;
        if (!tex || tex->mips.empty() || w <= 0 || h <= 0 || tex->mips[0].size() < size_t(w) * h * 4) {
            mapTextureIssue(id, "colour lookup", src.texture_failure(id));
            warnings.push_back("environment: clut " + std::to_string(id) + " did not decode; effect.clut: null");
            return nullptr;
        }
        std::vector<uint8_t> flipped(size_t(w) * h * 4);
        for (int y = 0; y < h; ++y)
            std::copy_n(tex->mips[0].begin() + ptrdiff_t(size_t(h - 1 - y) * w * 4), size_t(w) * 4,
                        flipped.begin() + ptrdiff_t(size_t(y) * w * 4));
        const bool strip = w == h * h;
        const std::string name = "clut_" + std::to_string(id) + ".png";
        std::error_code ec;
        make_dirs(dir / "environment", ec);
        const std::vector<uint8_t> png = encode_png_pixels(w, h, 4, flipped);
        if (ec || png.empty() || !write_bytes(dir / "environment" / name, png)) {
            mapTextureIssue(id, "colour lookup", extract::MissingTextureReason::WriteFailed);
            clutError = "cannot write " + utf8(dir / "environment" / name);
            return nullptr;
        }
        if (!strip)
            warnings.push_back("environment: clut " + std::to_string(id) + " is " + std::to_string(w) + " x " +
                               std::to_string(h) + ", not a size^2 x size strip; written as is");
        return {{"fileId", id},
                {"path", "environment/" + name},
                {"layout", {{"width", w}, {"height", h}, {"size", strip ? json(h) : json(nullptr)},
                            {"kind", strip ? "strip" : "2d"}, {"greenZero", "bottom"}}}};
    };
    json clut = nullptr;
    {
        const auto& fx = scene.environment.sky.effect;
        const auto* e = fx.empty() ? nullptr : &fx.front();
        if (e && e->clutFile) clut = writeClut(e->clutFile);
        if (!clutError.empty()) { rep.error = clutError; return rep; }
        json zc = json::object();
        std::vector<const castlemist::model::Extractor::MapEnvZone*> blocks;
        for (const auto& z : scene.environment.sky.zones) blocks.push_back(&z);
        for (const auto& z : scene.environment.sky.overrides) blocks.push_back(&z);
        for (const auto* zp : blocks)
            for (const auto& ze : zp->effect) {
                const std::string key = std::to_string(ze.clutFile);
                if (!ze.clutFile || zc.contains(key)) continue;
                zc[key] = writeClut(ze.clutFile);
                if (!clutError.empty()) { rep.error = clutError; return rep; }
            }
        if (!zc.empty()) {
            if (!clut.is_object()) clut = json::object();
            clut["zones"] = zc;
        }
    }

    // 7c. The ambient particle fields' textures (environment/pfield_<fileId>.png, rows as stored).
    json fieldTextures = json::object();
    for (const auto& f : scene.environment.sky.particleFields) {
        const std::string key = std::to_string(f.texFile);
        if (!f.texFile || f.particleCount == 0 || fieldTextures.contains(key)) continue;
        const auto tex = src.texture(f.texFile, 4096);
        const int w = tex ? tex->width : 0, h = tex ? tex->height : 0;
        if (!tex || tex->mips.empty() || w <= 0 || h <= 0 || tex->mips[0].size() < size_t(w) * h * 4) {
            mapTextureIssue(f.texFile, "particle field", src.texture_failure(f.texFile));
            warnings.push_back("environment: particle field texture " + key + " did not decode; texture: null");
            continue;
        }
        const std::string name = "pfield_" + key + ".png";
        std::error_code ec;
        make_dirs(dir / "environment", ec);
        const std::vector<uint8_t> png = encode_png_pixels(w, h, 4, tex->mips[0]);
        if (ec || png.empty() || !write_bytes(dir / "environment" / name, png)) {
            mapTextureIssue(f.texFile, "particle field", extract::MissingTextureReason::WriteFailed);
            rep.error = "cannot write " + utf8(dir / "environment" / name);
            return rep;
        }
        fieldTextures[key] = "environment/" + name;
    }

    // 7d. The cloud layers' textures (environment/cloud_<fileId>.png, rows as stored).
    json cloudTextures = json::object();
    for (const auto& L : scene.environment.sky.clouds) {
        const std::string key = std::to_string(L.texture);
        if (!L.texture || cloudTextures.contains(key)) continue;
        const auto tex = src.texture(L.texture, 4096);
        const int w = tex ? tex->width : 0, h = tex ? tex->height : 0;
        if (!tex || tex->mips.empty() || w <= 0 || h <= 0 || tex->mips[0].size() < size_t(w) * h * 4) {
            mapTextureIssue(L.texture, "cloud", src.texture_failure(L.texture));
            warnings.push_back("environment: cloud texture " + key + " did not decode; texture: null");
            continue;
        }
        const std::string name = "cloud_" + key + ".png";
        std::error_code ec;
        make_dirs(dir / "environment", ec);
        const std::vector<uint8_t> png = encode_png_pixels(w, h, 4, tex->mips[0]);
        if (ec || png.empty() || !write_bytes(dir / "environment" / name, png)) {
            mapTextureIssue(L.texture, "cloud", extract::MissingTextureReason::WriteFailed);
            rep.error = "cannot write " + utf8(dir / "environment" / name);
            return rep;
        }
        cloudTextures[key] = "environment/" + name;
    }

    // 7e. The texture sky cards' day and night textures (environment/card_<fileId>.png, rows as stored).
    json cardTextures = json::object();
    for (const auto& k : scene.environment.sky.cards) {
        if (k.materialFile) continue;
        for (uint32_t id : {k.day.texture, k.night.texture}) {
            const std::string key = std::to_string(id);
            if (!id || cardTextures.contains(key)) continue;
            const auto tex = src.texture(id, 4096);
            const int w = tex ? tex->width : 0, h = tex ? tex->height : 0;
            if (!tex || tex->mips.empty() || w <= 0 || h <= 0 || tex->mips[0].size() < size_t(w) * h * 4) {
                mapTextureIssue(id, "sky card", src.texture_failure(id));
                warnings.push_back("environment: sky card texture " + key + " did not decode; texture: null");
                continue;
            }
            const std::string name = "card_" + key + ".png";
            std::error_code ec;
            make_dirs(dir / "environment", ec);
            const std::vector<uint8_t> png = encode_png_pixels(w, h, 4, tex->mips[0]);
            if (ec || png.empty() || !write_bytes(dir / "environment" / name, png)) {
                mapTextureIssue(id, "sky card", extract::MissingTextureReason::WriteFailed);
                rep.error = "cannot write " + utf8(dir / "environment" / name);
                return rep;
            }
            cardTextures[key] = "environment/" + name;
        }
    }

    // 7f. The water preset's textures (environment/water_<fileId>.png, rows as stored), 2026-10-25:
    // the preset light.presetIndex picks, as water_json does.
    json waterTextures = json::object();
    if (cw::water_has_preset(scene)) {
        const auto& wp = scene.environment.water[size_t(scene.environment.light.presetIndex)];
        std::vector<uint32_t> ids = wp.textureFileIds;
        ids.push_back(wp.bumpTextureFileId);
        ids.push_back(wp.patternTextureFileId);
        for (uint32_t id : ids) {
            const std::string key = std::to_string(id);
            if (!id || waterTextures.contains(key)) continue;
            const auto tex = src.texture(id, 2048);
            const int w = tex ? tex->width : 0, h = tex ? tex->height : 0;
            if (!tex || tex->mips.empty() || w <= 0 || h <= 0 || tex->mips[0].size() < size_t(w) * h * 4) {
                mapTextureIssue(id, "water", src.texture_failure(id));
                warnings.push_back("water: texture " + key + " did not decode; left out");
                continue;
            }
            const std::string name = "water_" + key + ".png";
            std::error_code ec;
            make_dirs(dir / "environment", ec);
            const std::vector<uint8_t> png = encode_png_pixels(w, h, 4, tex->mips[0]);
            if (ec || png.empty() || !write_bytes(dir / "environment" / name, png)) {
                mapTextureIssue(id, "water", extract::MissingTextureReason::WriteFailed);
                rep.error = "cannot write " + utf8(dir / "environment" / name);
                return rep;
            }
            waterTextures[key] = "environment/" + name;
        }
    }

    // 7g. The world map's point icons (environment/map_icons/<name>.png, 2026-10-25): the GW2 API's
    // /v2/files names them by dat fileId (map_waypoint 157353, ...); the Unity waypoint map uses them.
    for (const auto& [name, id] : std::initializer_list<std::pair<const char*, uint32_t>>{
             {"waypoint", 157353}, {"waypoint_hover", 157354}, {"vista", 358415}, {"landmark", 97461}, {"heropoint", 156626},
             // 2026-10-27: the map markers (MapMarkers.cs): map_special_event, map_node_mining, and the Shadow of
             // the Mad King achievement category's jack-o'-lantern (/v2/achievements/categories 193) for carved pumpkins
             {"event", 502087}, {"node_mining", 157334}, {"pumpkin_carved", 1862652}}) {
        const auto tex = src.texture(id, 256);
        const int w = tex ? tex->width : 0, h = tex ? tex->height : 0;
        if (!tex || tex->mips.empty() || w <= 0 || h <= 0 || tex->mips[0].size() < size_t(w) * h * 4) continue;
        std::error_code ec;
        make_dirs(dir / "environment" / "map_icons", ec);
        const std::vector<uint8_t> png = encode_png_pixels(w, h, 4, tex->mips[0]);
        if (ec || png.empty() || !write_bytes(dir / "environment" / "map_icons" / (std::string(name) + ".png"), png))
            warnings.push_back(std::string("environment: map icon ") + name + " not written");
    }

    // 7h. WP07: the cube chunk's cubemap files (every slot of every sample, once each), written as stored when
    //     the file is a plain DDS cubemap (DDSCAPS2_CUBEMAP, the check of extract::read_dds_cube_by_fileid):
    //     environment/cubemaps/cube_<fileId>.dds. Anything else is named by its first four bytes, not written.
    json cubemapFiles = json::object();
    {
        const auto& C = scene.environment.cubemaps;
        std::set<uint32_t> ids;
        for (const auto& s : C.samples)
            for (uint32_t f : {s.dayDefault, s.nightDefault, s.dayScript, s.nightScript, s.dayDefaultHiRes,
                               s.nightDefaultHiRes, s.dayScriptHiRes, s.nightScriptHiRes})
                if (f) ids.insert(f);
        size_t written = 0, other = 0, missing = 0;
        for (uint32_t id : ids) {
            const std::vector<uint8_t> bytes = src.file(id);
            const std::string key = std::to_string(id);
            if (bytes.size() < 4) { ++missing; cubemapFiles[key] = {{"file", nullptr}, {"format", nullptr}}; continue; }
            uint32_t caps2 = 0;
            if (bytes.size() >= 128) std::memcpy(&caps2, bytes.data() + 112, 4);
            if (std::memcmp(bytes.data(), "DDS ", 4) != 0 || !(caps2 & 0x200u)) {
                std::string magic;
                for (int k = 0; k < 4; ++k) magic += (bytes[k] >= 0x20 && bytes[k] < 0x7F) ? char(bytes[k]) : '?';
                ++other;
                cubemapFiles[key] = {{"file", nullptr}, {"format", magic}};
                continue;
            }
            const std::string name = "cube_" + key + ".dds";
            std::error_code ec;
            make_dirs(dir / "environment" / "cubemaps", ec);
            if (ec || !write_bytes(dir / "environment" / "cubemaps" / name, bytes)) {
                rep.error = "cannot write " + utf8(dir / "environment" / "cubemaps" / name);
                return rep;
            }
            ++written;
            cubemapFiles[key] = {{"file", "environment/cubemaps/" + name}, {"format", "dds-cube"}};
        }
        if (!ids.empty())
            warnings.push_back("cubemaps: " + std::to_string(written) + " of " + std::to_string(ids.size()) +
                               " cube files written as stored DDS cubemaps" +
                               (other ? ", " + std::to_string(other) + " not a DDS cubemap (not written)" : std::string()) +
                               (missing ? ", " + std::to_string(missing) + " not read" : std::string()));
    }
    lap("cubemaps");

    // 7i. WP13: the map's audio. Ambient scripts from the audi chunk, else the map content objects' fields 56 / 64
    //     (scene.mapDef, read by the CLI); the audio regions' scripts; every script they name in scriptRef[]
    //     (depth 2). Each is written like a model's sound script: audio/<script>/<script>_sounds.json + sounds/.
    //     Music: the global audio settings AMSP (scene.audioSettingsScript) and resolve_map_music.
    // A homestead layer (--homestead-only) has none of these: no audio block.
    const bool anyAudio = scene.extras.audio.present || !scene.mapDef.objects.empty() || scene.audioSettingsScript ||
                          !scene.mapDef.propSounds.empty() || !scene.mapDef.weatherSounds.empty();
    std::map<uint32_t, uint32_t> modelScripts;   // Each prop model's own sound script
    for (const ModelOut& o : mouts)
        if (o.mm.soundScript) modelScripts[o.mm.fileId] = o.mm.soundScript;
    std::set<uint32_t> keptProps;   // the props of the exported cells: a region gets only their sounds
    for (const cw::Cell& c : plan.cells) keptProps.insert(c.props.begin(), c.props.end());
    json audioBlock = anyAudio ? map_audio_json(scene, src, dir, opts, modelScripts, keptProps, warnings) : json(nullptr);
    lap("audio");

    // 8. The manifest, last (not once cancelled).
    if (fatal.stopped()) { rep.error = fatal.error; return rep; }
    size_t animated = 0, resolved = 0, failedDecode = 0;
    std::unordered_map<uint32_t, std::string> clipOf;
    for (const ManifestCell& mc : mcells)
        for (uint32_t pi : mc.cell->props) {
            if (pi >= scene.props.size() || scene.props[pi].animSequence == 0) continue;
            ++animated;
            const cw::PropInstance& p = scene.props[pi];
            const ModelOut* o = p.model < outOf.size() ? outOf[p.model] : nullptr;
            if (!o || !o->mm.ok) continue;
            // The clip, or the suffixed sequence ("on04+on08": intro then loop, played in order).
            std::string names;
            for (int c : cw::resolve_prop_sequence(o->clipTokens, p.animSequence, (p.flags & cw::kPropPlayOnce) != 0))
                if (static_cast<size_t>(c) < o->mm.clips.size())
                    names += (names.empty() ? "" : "+") + o->mm.clips[static_cast<size_t>(c)];
            if (!names.empty()) {
                ++resolved;
                clipOf[pi] = names;
            } else if (std::find(o->allTokens.begin(), o->allTokens.end(), p.animSequence) != o->allTokens.end()) {
                ++failedDecode;   // the clip exists but did not decode (sub-project 3's split)
            }
        }

    // Each written cell's decals (attached to man["cells"] below) and the decals block.
    std::map<std::string, json> cellDecalJson;
    json decalsBlock = nullptr;
    {
        std::unordered_map<uint64_t, int> propGuids;   // instances[].guid -> 1 (written)
        for (const cw::PropInstance& p : scene.props)
            if (p.guid) propGuids[p.guid] = 1;
        size_t matched = 0, unmatched = 0, nodes = 0;
        for (size_t ci = 0; ci < plan.cells.size(); ++ci) {
            if (decals.index[ci].empty() || !couts[ci].written) continue;
            json arr = json::array();
            for (size_t k : decals.index[ci]) {
                const auto& d = decalList[k];
                json textures = json::array();
                for (uint32_t f : d.textures)
                    textures.push_back({{"fileId", f},
                                        {"path", decals.texture_ok(f) ? json("textures/" + SharedImagePool::file_name(f)) : json(nullptr)}});
                json constants = json::array();
                for (const auto& [tok, v] : d.constants) constants.push_back({{"token", tok}, {"value", {v[0], v[1], v[2], v[3]}}});
                json propIds = json::array();
                for (uint64_t g : d.propIds) {
                    propIds.push_back(std::to_string(g));
                    (propGuids.count(g) ? matched : unmatched) += 1;
                }
                float pu[3];
                cw::map_to_unity(d.position, pu);
                json j = {{"id", std::to_string(d.id)},
                          {"node", decals.node[k]},
                          {"mesh", "projected"},
                          {"picture", decals.picture[k]},
                          {"map", {d.position[0], d.position[1], d.position[2]}},
                          {"unity", {pu[0], pu[1], pu[2]}},
                          {"extents", {d.extents[0], d.extents[1], d.extents[2]}},
                          {"rotation", {d.rotation[0], d.rotation[1], d.rotation[2]}},
                          {"uv0", {{"scale", {d.uvScale0[0], d.uvScale0[1]}}, {"offset", {d.uvOffset0[0], d.uvOffset0[1]}}}},
                          {"uv1", {{"scale", {d.uvScale1[0], d.uvScale1[1]}}, {"offset", {d.uvOffset1[0], d.uvOffset1[1]}}}},
                          {"gridSize", {d.gridSize[0], d.gridSize[1]}},
                          {"material", {{"amat", d.material ? json(d.material) : json(nullptr)},
                                        {"textures", textures}, {"constants", constants}}},
                          {"flags", d.flags},
                          {"projection", d.projection},
                          {"surfaceBias", d.surfaceBias},
                          {"surfaceId", std::to_string(d.surfaceId)},
                          {"anim", {{"translation", {d.animTranslation[0], d.animTranslation[1]}},
                                    {"scaleRangeX", {d.animScaleRangeX[0], d.animScaleRangeX[1]}},
                                    {"scaleRangeY", {d.animScaleRangeY[0], d.animScaleRangeY[1]}},
                                    {"scaleSpeed", {d.animScaleSpeed[0], d.animScaleSpeed[1]}},
                                    {"rotation", d.animRotation}}},
                          {"propIds", propIds}};
                const std::string bad = first_non_finite_value(j);
                if (!bad.empty()) { warnings.push_back("decals: " + decals.node[k] + " left out of the manifest: non-finite " + bad); continue; }
                ++nodes;
                arr.push_back(std::move(j));
            }
            cellDecalJson[plan.cells[ci].id] = std::move(arr);
        }
        if (scene.extras.decals.present) {
            decalsBlock = {{"version", scene.extras.decals.version},
                             {"count", decalList.size()},
                             {"written", nodes},
                             {"outsideCells", decals.outside},
                             {"startHidden", decals.hidden},
                             {"noSurface", decals.noSurface},
                             {"notDrawn", decals.unknown},
                             {"reliefs", decals.relief},
                             {"nothingInBox", decals.empty},
                             {"propIdsMatched", matched},
                             {"propIdsUnmatched", unmatched},
                             {"status", "PROVEN"},
                             {"note", "Each written decal is a node cells[].decals[].node of its cell's glb (under \"Cell\"): its "
                                      "box cut out of the terrain and of the props it names (propIds = cells[].instances[].guid), "
                                      "lifted one unit, as the game does. picture is colour x tint with the whole opacity in its "
                                      "alpha, baked from material.textures and material.constants; bumps, shine and moving "
                                      "textures (anim) are not in it. Left out: startHidden (off until the game turns them on), "
                                      "noSurface (set to print on nothing), reliefs (bumps only, glTF cannot blend them), "
                                      "notDrawn (a material this cannot read), nothingInBox. numbers as stored"}};
        }
    }
    WorldManifestInput in;
    in.scene = &scene;
    WorldFolderOptions manOpts = opts;
    manOpts.region = plan.region;   // what was written: the request snapped to whole blocks
    in.opts = &manOpts;
    for (const ModelOut& o : mouts) in.models.push_back(o.mm);
    in.cells = mcells;
    in.sky = skyJson;
    in.spawn = spawn;
    in.environmentClut = clut;
    in.particleFieldTextures = fieldTextures;
    in.cloudTextures = cloudTextures;
    in.cardTextures = cardTextures;
    in.liveStars = liveStars;
    in.waterTextures = waterTextures;
    in.cubemapFiles = cubemapFiles;
    in.counts = {{"chunksUnbaked", unbaked}, {"animated", animated}, {"animatedResolved", resolved},
                 {"clipsFailedDecode", failedDecode},
                 {"foliage", {{"scatter", folScatter}, {"density", folDensity}, {"skipped", folSkipped},
                              {"failedModel", folFailed}, {"emptyModel", folEmpty}}}};
    if (fol.mode != FoliageExport::Off) in.foliage = foliage_manifest_json(scene, in.models, folUsed);
    in.unityTerrain = unityTerrain;
    in.warnings = warnings;
    in.textures = {{"dir", "textures"}, {"count", pool->written()}};
    in.sharedMaterials = shared_materials_json(mouts, *pools.generated);
    in.clipOf = [&clipOf](uint32_t pi) {
        const auto it = clipOf.find(pi);
        return it == clipOf.end() ? std::string() : it->second;
    };
    in.lookOf = [&](uint32_t pi) {
        const int32_t set = pi < used.swaps.ofProp.size() ? used.swaps.ofProp[pi] : -1;
        const ModelOut* o = set < 0 ? nullptr : outOf[used.swaps.sets[static_cast<size_t>(set)].model];
        if (!o) return -1;
        const auto it = o->lookOfSet.find(static_cast<uint32_t>(set));
        return it == o->lookOfSet.end() ? -1 : static_cast<int>(it->second);
    };
    json man = world_manifest_json(in);
    sort_texture_issues(rep.missingTextures);
    add_texture_issues(man, rep.missingTextures);
    // WP13: the audio block, the decals block and each written cell's decals.
    if (!audioBlock.is_null()) man["audio"] = audioBlock;
    if (!decalsBlock.is_null()) man["decals"] = decalsBlock;
    if (man["cells"].is_array())
        for (json& c : man["cells"]) {
            const auto it = cellDecalJson.find(c.value("id", std::string()));
            if (it != cellDecalJson.end()) c["decals"] = it->second;
        }
    man["materialFacts"] = material_facts_json(mouts);   // WP04
    // WP07: the materials' shaderFacts, out of materials.json into one content-addressed table.
    if (!write_shader_facts(dir, *pools.facts)) { rep.error = "cannot write " + utf8(dir / "shader_facts.json"); return rep; }
    man["shaderFactsTable"] = {{"file", "shader_facts.json"}, {"entries", pools.facts->size()}};
    rep.materialFacts = man["materialFacts"];
    {
        // The shared atomic writer (core/write_atomic.h, C2 item 3).
        std::string why;
        bool published = false;
        if (!core::write_atomic(dir / "manifest.json", man.dump(2) + '\n', why, {}, &published)) {
            // R10: a failure after publishing (closing the file) is still a failed export, and a
            // failed export leaves no manifest.json, as on every other error path.
            if (published) {
                std::error_code rec;
                fs::remove(long_path(dir / "manifest.json"), rec);
                why += rec ? "; the manifest.json it published could not be removed (" + rec.message() + ")"
                           : std::string("; the manifest.json it published was removed");
            }
            rep.error = why;
            return rep;
        }
        manifestWritten = true;
    }
    lap("manifest");

    const json& cn = man["counts"];
    rep.ok = true;
    rep.manifest = utf8(dir / "manifest.json");
    rep.cells = cn.value("cells", size_t(0));
    rep.modelsFailed = cn.value("modelsFailed", size_t(0));
    rep.modelsWritten = cn.value("models", size_t(0)) - rep.modelsFailed;
    rep.propsWritten = cn.value("propsWritten", size_t(0));
    rep.propsSkipped = cn.value("propsSkipped", size_t(0));
    rep.chunksUnbaked = unbaked;
    rep.animated = animated;
    rep.animatedResolved = resolved;
    rep.clipsFailedDecode = failedDecode;
    for (const ModelOut& o : mouts)
        if (o.empty) ++rep.modelsEmpty;
    rep.warnings = man["warnings"].get<std::vector<std::string>>();
    if (cn.contains("foliage")) rep.foliage = cn["foliage"];
    rep.bytes = folder_bytes(dir);
    // Task 15d: the generated images and Poiyomi maps as written once each, and as
    // they would have been written per material (the bytes the content pool saved).
    rep.bytes["generated-maps"] = pools.generated->bytes_written();
    rep.bytes["generated-maps-requested"] = pools.generated->bytes_requested();
    return rep;
}

} // namespace

WorldFolderReport export_world_folder(const cw::WorldScene& scene, ModelSource& src, const sky::SkyInputs* sky,
                                      const std::string& dirUtf8, const WorldFolderOptions& opts) {
    bool manifestWritten = false;
    std::string error;
    try {
        return export_world_folder_impl(scene, src, sky, dirUtf8, opts, manifestWritten);
    } catch (const std::exception& e) {
        error = std::string("export: ") + e.what();
    } catch (...) {
        error = "export: unknown exception";
    }
    // Never throws (spec "Error handling"); a failed export leaves no manifest.json.
    if (manifestWritten) {
        std::error_code ec;
        fs::remove(long_path(u8path(dirUtf8) / "manifest.json"), ec);
    }
    WorldFolderReport rep;
    rep.dir = dirUtf8;
    rep.error = error;
    return rep;
}

namespace {

/// export_world_materials' folder rule: absent, empty, or (overwrite) a previous materials-only folder.
bool prepare_materials_dir(const fs::path& d, const std::string& dirUtf8, bool overwrite, std::string& error) {
    std::error_code ec;
    const fs::path ld = long_path(d, true);
    if (fs::exists(ld, ec)) {
        if (!fs::is_directory(ld, ec)) { error = "output folder not empty: " + dirUtf8; return false; }
        std::vector<fs::path> entries;   // list_entries, not directory_iterator (B02-F01)
        if (!list_entries(d, entries, ec)) { error = "cannot read output folder " + dirUtf8 + ": " + ec.message(); return false; }
        if (!entries.empty()) {
            bool ours = false;
            if (std::ifstream in(ld / "materials_manifest.json", std::ios::binary); in) {
                const json j = json::parse(in, nullptr, false);
                ours = !j.is_discarded() && j.is_object() && j.value("format", std::string()) == "castlemist-world-materials";
            }
            if (!overwrite || !ours) {
                error = "output folder not empty: " + dirUtf8 +
                        (ours ? "" : " (not a previous --materials-only folder, so it is not replaced)");
                return false;
            }
            fs::remove(ld / "materials_manifest.json", ec);
            for (const char* sub : {"models", "textures"})
                if (!remove_tree(d / sub, ec)) { error = "cannot clear " + utf8(d / sub) + ": " + ec.message(); return false; }
        }
    }
    make_dirs(d / "models", ec);
    if (!ec) make_dirs(d / "textures", ec);
    if (ec) { error = "cannot create " + dirUtf8 + ": " + ec.message(); return false; }
    return true;
}

WorldFolderReport export_world_materials_impl(const cw::WorldScene& scene, ModelSource& src, const std::string& dirUtf8,
                                              const WorldFolderOptions& optsIn, const std::string& targetDirUtf8) {
    WorldFolderReport rep;
    rep.dir = dirUtf8;
    auto t = Clock::now();
    auto lap = [&](const char* stage) {
        const auto now = Clock::now();
        rep.seconds[stage] = std::chrono::duration<double>(now - t).count();
        t = now;
    };
    const fs::path dir = u8path(dirUtf8), target = u8path(targetDirUtf8);
    std::error_code ec;
    if (targetDirUtf8.empty()) { rep.error = "--materials-only needs the target export (--materials-target)"; return rep; }
    if (fs::exists(dir, ec) && fs::equivalent(dir, target, ec)) {
        rep.error = "--materials-only writes a side folder: the output may not be the target export";
        return rep;
    }
    json tman;
    {
        std::ifstream in(long_path(target / "manifest.json"), std::ios::binary);
        if (!in) { rep.error = "cannot read " + utf8(target / "manifest.json"); return rep; }
        tman = json::parse(in, nullptr, false);
        if (tman.is_discarded() || !tman.is_object() || tman.value("format", std::string()) != "castlemist-world") {
            rep.error = utf8(target / "manifest.json") + " is not a castlemist world export";
            return rep;
        }
    }
    WorldFolderOptions opts = optsIn;
    opts.sounds = false;
    std::vector<std::string> warnings;
    if (tman.contains("settings") && tman["settings"].contains("maxTextureSize")) {
        const json& v = tman["settings"]["maxTextureSize"];
        const json& x = v.is_object() ? v["value"] : v;
        if (x.is_number_integer() && x.get<int>() != opts.maxTextureSize) {
            warnings.push_back("materials-only: texture cap " + std::to_string(x.get<int>()) +
                               " from the target's settings (not " + std::to_string(opts.maxTextureSize) + ")");
            opts.maxTextureSize = x.get<int>();
        }
    }
    if (tman.contains("map") && tman["map"].contains("fileId") && tman["map"]["fileId"].is_number_unsigned() &&
        tman["map"]["fileId"].get<uint32_t>() != scene.mapFileId)
        warnings.push_back("materials-only: the target is map " + std::to_string(tman["map"]["fileId"].get<uint32_t>()) +
                           ", this scene is map " + std::to_string(scene.mapFileId));

    // The target's written models, by folder name -> this scene's model index.
    std::unordered_map<std::string, uint32_t> indexOf;
    for (uint32_t i = 0; i < scene.models.size(); ++i) indexOf.emplace(model_id(scene.models[i]), i);
    std::vector<uint32_t> needed;
    std::unordered_map<uint32_t, size_t> targetCount;   // model index -> materials in the target's materials.json
    for (const json& tm : tman.value("models", json::array())) {
        if (tm.value("status", std::string()) != "ok" && !tm.contains("materials")) continue;
        if (!tm.contains("materials") || !tm["materials"].is_string()) continue;
        const uint32_t fid = tm.value("fileId", 0u);
        std::string id = std::to_string(fid);
        if (const std::string set = tm.value("permutation", std::string()); !set.empty()) {
            id += '_';
            for (const char c : set) id += c == ' ' ? '-' : c;
        }
        const auto it = indexOf.find(id);
        if (it == indexOf.end()) { warnings.push_back("materials-only: model " + id + " is not in this scene"); continue; }
        needed.push_back(it->second);
        if (tm.contains("materialKeys") && tm["materialKeys"].is_array()) targetCount[it->second] = tm["materialKeys"].size();
    }
    if (needed.empty()) { rep.error = "the target export lists no written models"; return rep; }
    // The looks the target's instances have; an export before looks gets none.
    UsedSwaps used(scene);
    for (const json& c : tman.value("cells", json::array()))
        for (const json& i : c.value("instances", json::array()))
            if (i.contains("look")) used.add(i.value("prop", UINT32_MAX));
    used.done();
    if (!prepare_materials_dir(dir, dirUtf8, opts.overwrite, rep.error)) return rep;
    lap("world-cells");

    const unsigned threads = opts.threads > 0 ? static_cast<unsigned>(opts.threads)
                                              : std::max(1u, std::thread::hardware_concurrency());
    Fatal fatal;
    fatal.cancel = opts.cancel;
    Pools pools;
    pools.dat = std::make_shared<SharedImagePool>(utf8(dir / "textures"));
    pools.generated = std::make_shared<SharedImagePool>(utf8(dir / "textures" / "gen"));
    std::vector<ModelOut> mouts(needed.size());
    run_pool(needed.size(), threads, fatal,
             [&](size_t k) { export_one_model(scene, needed[k], src, dir, opts, pools, used, mouts[k], true); });
    src.release_textures();
    lap("models");
    if (fatal.stopped()) { rep.error = fatal.error; return rep; }

    json models = json::array();
    for (const ModelOut& o : mouts) {
        rep.missingTextures.insert(rep.missingTextures.end(), o.missingTextures.begin(), o.missingTextures.end());
        for (const std::string& w : o.warnings) warnings.push_back(w);
        if (!o.mm.ok) {
            ++rep.modelsFailed;
            warnings.push_back("materials-only: model " + std::to_string(o.mm.fileId) + " failed: " + o.mm.error);
            continue;
        }
        ++rep.modelsWritten;
        const auto tc = targetCount.find(o.mm.index);
        if (tc != targetCount.end() && tc->second != o.mm.materialKeys.size()) {
            ++rep.materialsOnlyCountMismatches;
            warnings.push_back("materials-only: model " + std::to_string(o.mm.fileId) + " has " +
                               std::to_string(o.mm.materialKeys.size()) + " materials, the target " +
                               std::to_string(tc->second));
        }
        models.push_back({{"fileId", o.mm.fileId}, {"index", o.mm.index}, {"materials", o.mm.materials},
                          {"materialKeys", o.mm.materialKeys}, {"darkDecalMaterials", o.mm.darkDecalMaterials},
                          {"uvScroll", o.mm.uvScroll}});
        // One fileId is here once per material set: the set tells them apart, as in the world's manifest.
        if (!o.mm.permutation.empty()) models.back()["permutation"] = o.mm.permutation;
        if (!o.mm.looks.empty()) models.back()["looks"] = o.mm.looks;
    }
    rep.materialsOnlyModels = rep.modelsWritten;
    rep.materialFacts = material_facts_json(mouts);
    if (!write_shader_facts(dir, *pools.facts)) { rep.error = "cannot write " + utf8(dir / "shader_facts.json"); return rep; }
    json man{{"format", "castlemist-world-materials"},
                   {"version", 1},
                   {"map", {{"fileId", scene.mapFileId}}},
                   {"target", targetDirUtf8},
                   {"settings", {{"maxTextureSize", opts.maxTextureSize}}},
                   {"models", std::move(models)},
                   {"sharedMaterials", shared_materials_json(mouts, *pools.generated)},
                   {"textures", {{"dir", "textures"}, {"count", pools.dat->written()}}},
                   {"materialFacts", rep.materialFacts},
                   {"shaderFactsTable", {{"file", "shader_facts.json"}, {"entries", pools.facts->size()}}},
                   {"counts", {{"models", rep.modelsWritten}, {"modelsFailed", rep.modelsFailed},
                               {"materialCountMismatches", rep.materialsOnlyCountMismatches}}},
                   {"warnings", warnings}};
    sort_texture_issues(rep.missingTextures);
    add_texture_issues(man, rep.missingTextures);
    {
        std::ofstream f(long_path(dir / "materials_manifest.json"), std::ios::binary);
        f << man.dump(2) << '\n';
        f.close();
        if (f.fail()) { rep.error = "cannot write " + utf8(dir / "materials_manifest.json"); return rep; }
    }
    lap("manifest");
    rep.ok = true;
    rep.manifest = utf8(dir / "materials_manifest.json");
    rep.warnings = std::move(warnings);
    rep.bytes = folder_bytes(dir);
    rep.bytes["generated-maps"] = pools.generated->bytes_written();
    return rep;
}

}  // namespace

WorldFolderReport export_world_materials(const cw::WorldScene& scene, ModelSource& src, const std::string& dirUtf8,
                                         const WorldFolderOptions& opts, const std::string& targetDirUtf8) {
    try {
        return export_world_materials_impl(scene, src, dirUtf8, opts, targetDirUtf8);
    } catch (const std::exception& e) {
        WorldFolderReport rep;
        rep.dir = dirUtf8;
        rep.error = std::string("materials-only export: ") + e.what();
        return rep;
    } catch (...) {
        WorldFolderReport rep;
        rep.dir = dirUtf8;
        rep.error = "materials-only export: unknown exception";
        return rep;
    }
}

bool is_world_export_folder(const std::string& dirUtf8) {
    std::error_code ec;
    const fs::path p = long_path(u8path(dirUtf8) / "manifest.json");
    if (!fs::is_regular_file(p, ec)) return false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    const json j = json::parse(in, nullptr, false);
    return !j.is_discarded() && j.is_object() && j.contains("format") && j["format"] == "castlemist-world";
}

json report_json(const WorldFolderReport& r) {
    json doc{{"ok", r.ok},
                {"error", r.error.empty() ? json(nullptr) : json(r.error)},
                {"dir", r.dir},
                {"manifest", r.manifest.empty() ? json(nullptr) : json(r.manifest)},
                {"counts",
                 {{"cells", r.cells},
                  {"modelsWritten", r.modelsWritten},
                  {"modelsFailed", r.modelsFailed},
                  {"modelsEmpty", r.modelsEmpty},
                  {"propsWritten", r.propsWritten},
                  {"propsSkipped", r.propsSkipped},
                  {"chunksUnbaked", r.chunksUnbaked},
                  {"animated", r.animated},
                  {"animatedResolved", r.animatedResolved},
                  {"clipsFailedDecode", r.clipsFailedDecode},
                  {"foliage", r.foliage}}},
                {"seconds", r.seconds},
                {"bytes", r.bytes},
                {"warnings", r.warnings},
                {"materialFacts", r.materialFacts}};
    add_texture_issues(doc, r.missingTextures);
    return doc;
}

} // namespace castlemist::exportgltf
