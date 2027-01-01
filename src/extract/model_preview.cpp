/// @file
/// @brief MODL packfile to renderable ModelPreview.

#include <cstdlib>
#include <cstdio>
#include "internal.h"
#include "castlemist/extract/material_edit.h"
#include "castlemist/extract/aim_ik.h"
#include "castlemist/extract/clip_shapes.h"
#include "castlemist/extract/billboard_pose.h"
#include "castlemist/extract/skeleton_nodes.h"
#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/material_tint.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/extract/see_through.h"
#include "castlemist/extract/shader_recipe.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>

#include <span>
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/core/packfile.h"
#include "castlemist/core/text.h"
#include "castlemist/format/struct_template.h"

namespace castlemist::extract {

std::vector<uint8_t> load_modl_bytes_by_fileid(Gw2Dat& dat, uint32_t fileId); // defined below

bool is_layer_role(const std::string& r) {
    return r == "mask" || r == "decal" || r.rfind("glow", 0) == 0 || r == "detail";
}

std::set<uint32_t> layer_only_files(const std::vector<MaterialTextureSlot>& slots) {
    std::set<uint32_t> files;
    for (const auto& s : slots)
        if (is_layer_role(s.role)) files.insert(s.fileId);
    for (const auto& s : slots)
        if (!is_layer_role(s.role)) files.erase(s.fileId);
    return files;
}

void assign_texture_slots(ModelMaterialCPU& mat, const std::vector<MaterialTextureSlot>& slots,
                          const std::set<uint32_t>& layerOnly,
                          const std::function<int(uint32_t)>& texIndexOf) {
    // The role that claimed the diffuse / normal file (nullptr: not yet claimed).
    const std::string* diffuseRole = nullptr;
    const std::string* normalRole = nullptr;
    // A slot of the claimed file: the first non-layer slot claims it, a later
    // slot with the same role merges; true when the slot was taken.
    auto claim = [](const MaterialTextureSlot& s, const std::string*& role, uint8_t& uv, uint8_t& uvAnim) {
        if (is_layer_role(s.role)) return false;
        if (!role) {
            role = &s.role;
            uv = s.uv;
            uvAnim = s.uvAnim;
            return true;
        }
        return *role == s.role;
    };
    for (const auto& s : slots) {
        int ti = texIndexOf(s.fileId);
        if (ti < 0) continue;
        if (layerOnly.count(s.fileId) && ti == mat.diffuseTex) mat.diffuseTex = -1;
        if (ti == mat.diffuseTex && claim(s, diffuseRole, mat.diffuseUv, mat.diffuseUvAnim)) continue;
        if (ti == mat.normalTex && claim(s, normalRole, mat.normalUv, mat.normalUvAnim)) continue;
        mat.extraTextures.push_back({ti, s.uv, s.fileId, s.role, s.uvAnim});
    }
}

void fill_color_layers(ModelMaterialCPU& mat, const castlemist::model::Material& m, const ColorLayerRules& rules,
                       const std::function<int(uint32_t)>& texIndexOf) {
    mat.colorLayers.clear();
    if (rules.layers.empty() || (rules.layers.size() == 1 && rules.layers[0].times.empty() && rules.layers[0].tints.empty() &&
                                 !rules.uvScale.count(rules.layers[0].texture))) return;
    bool ok = true;
    auto constant = [&](const std::string& name) {
        for (const auto& c : m.constants)
            if (castlemist::model::decodeToken23(c.name) == castlemist::model::canonicalTokenName23(name))
                return std::to_array(c.value);
        ok = false;   // a number this material does not have: no guess
        return std::array<float, 4>{};
    };
    auto texture = [&](int index) {
        ModelLayerTextureCPU t;
        if (index < 0 || static_cast<size_t>(index) >= m.textures.size()) { ok = false; return t; }
        const castlemist::model::MatTexture& x = m.textures[static_cast<size_t>(index)];
        t.fileId = x.fileId;
        t.uv = x.uvIndex;
        if (const auto by = rules.uvScale.find(index); by != rules.uvScale.end()) t.scale = constant(by->second)[0];
        t.texIndex = x.fileId ? texIndexOf(x.fileId) : -1;
        if (t.texIndex < 0 || t.uv > 7) ok = false;
        return t;
    };
    std::vector<ModelColorLayerCPU> out;
    for (const ColorLayerRule& r : rules.layers) {
        ModelColorLayerCPU l;
        l.tex = texture(r.texture);
        for (const LayerFactor& f : r.weight) l.weight.push_back({texture(f.texture), static_cast<uint8_t>(f.channel), f.curve});
        for (const std::string& c : r.scale) l.scale *= constant(c)[0];
        for (const LayerProduct& t : r.times) l.times.push_back({texture(t.texture), t.fade.empty() ? 1.0f : constant(t.fade)[0]});
        for (const std::string& c : r.tints)
            for (size_t k = 0; k < 3; ++k) l.color[k] *= constant(c)[k];
        for (float& c : l.color) c *= r.gain;
        l.modelColor = r.modelColor;
        l.facing = r.facing;
        if (r.facing) std::copy_n(constant("prjfall").begin(), 2, l.fall);
        out.push_back(std::move(l));
    }
    // The bottom must be the texture the material draws with already.
    if (!ok || out[0].tex.texIndex != mat.diffuseTex || out[0].tex.uv != mat.diffuseUv) return;
    mat.colorLayers = std::move(out);
}

void append_decoded_clips(const std::vector<castlemist::model::AnimClip>& clips, ModelPreview& out,
                          const std::function<castlemist::granny::Anim(const castlemist::model::AnimClip&)>& decode) {
    for (const auto& c : clips) {
        out.animationTokens.push_back(c.token);
        castlemist::granny::Anim clip = decode(c);
        if (!clip.valid) {
            // N7: a malformed blob is reported and nothing of it is kept; an empty
            // (no track groups) or absent one is simply nothing to play.
            if (clip.status == castlemist::granny::Status::Malformed)
                out.animClipErrors.push_back({c.token, c.bankFileId, clip.name, clip.error});
            continue;
        }
        std::vector<ModelUvAnimCPU> uvs;             // before `clip` moves: its vector tracks
        std::vector<ModelMatConstAnimCPU> consts;
        clip_material_tracks(c, clip, uvs, consts);
        std::vector<EffectTrackCPU> tracks;          // likewise; joints are resolved with the effects
        for (const auto& t : c.effectTracks) {
            EffectTrackCPU k;
            k.target = static_cast<EffectTrackTarget>(t.target);
            k.bone = t.bone; k.type = t.type; k.trackGroup = t.trackGroup; k.vectorTrack = t.vectorTrack;
            for (int q = 0; q < 4; ++q) k.initial[q] = t.initial[q];
            if (const castlemist::granny::VectorTrack* vt = clip.vectorTrack(t.trackGroup, t.vectorTrack)) {
                k.hasTrack = true;
                k.curve = vt->curve;
            }
            tracks.push_back(std::move(k));
        }
        if (clip.duration > 0.0f && !out.clipFootDowns.contains(c.token)) {
            static const uint64_t left = castlemist::model::tokenizeBoneName("lfootdown"), right = castlemist::model::tokenizeBoneName("rfootdown");
            for (const auto& mark : c.marks)
                if (mark.token == left || mark.token == right) out.clipFootDowns[c.token].push_back(mark.at * clip.duration);
        }
        out.animClips.push_back(std::move(clip));
        out.animClipBank.push_back(c.bankFileId);
        out.animClipTokens.push_back(c.token);
        out.animClipMoveSpeed.push_back(c.moveSpeed);
        std::vector<std::pair<uint64_t, std::vector<float>>> vis;
        for (const auto& t : c.visTracks) vis.emplace_back(t.bone, t.keys);
        out.animClipVis.push_back(std::move(vis));
        out.animClipAims.push_back(c.aimPreset);
        out.animClipConsts.push_back(std::move(consts));
        out.animClipEffectTracks.push_back(std::move(tracks));
        out.animClipUvs.push_back(std::move(uvs));
    }
}

void append_decoded_clips(const std::vector<castlemist::model::AnimClip>& clips, ModelPreview& out) {
    append_decoded_clips(clips, out, castlemist::granny::decodeClip);
}

std::vector<MorphTargetCPU> game_blend_shapes(const castlemist::model::Mesh& mesh) {
    std::vector<MorphTargetCPU> out;
    const size_t n = mesh.vertices.size();
    const std::vector<std::string> names = shape_names(mesh);
    for (size_t k = 0; k < mesh.morphTargets.size(); ++k) {
        const auto& t = mesh.morphTargets[k];
        MorphTargetCPU m;
        m.token = t.token;
        m.name = names[k];
        m.delta.assign(n * 3, 0.0f);
        for (const auto& v : t.positions) {
            if (v.index >= n || (v.v[0] == 0 && v.v[1] == 0 && v.v[2] == 0)) continue;
            std::copy_n(v.v, 3, &m.delta[size_t{v.index} * 3]);
            ++m.moved;
        }
        if (m.moved) out.push_back(std::move(m));   // one that only turns normals would do nothing here
    }
    return out;
}

std::shared_ptr<ModelPreview> build_model_preview(const std::vector<uint8_t>& modl_bytes, Gw2Dat& dat,
                                                   const nlohmann::json& tpl, bool want_game) {
    return build_model_preview(modl_bytes, dat, tpl, ModelLoadOptions{want_game, true});
}

std::shared_ptr<ModelPreview> build_model_preview(const std::vector<uint8_t>& modl_bytes, Gw2Dat& dat,
                                                   const nlohmann::json& tpl, const ModelLoadOptions& opts) {
    const bool want_game = opts.wantGame;
    castlemist::model::Model model;
    try {
        model = castlemist::model::Extractor(modl_bytes, tpl).extract(opts.permutation);
    } catch (const std::exception&) {
        return nullptr;
    }
    // An anim-only MODL (a container "MODL" packfile with ANIM/SKEL chunks but
    // no GEOM) has no meshes at all -- it is still worth previewing as a bare
    // skeleton + its clips, so meshes.empty() alone is not disqualifying; the
    // real "nothing here" bail-out is further down, once the skeleton (inline
    // or external) is known too.

    auto out = std::make_shared<ModelPreview>();
    out->lodOverride[0] = model.lodOverride[0];
    out->lodOverride[1] = model.lodOverride[1];
    out->soundScript = model.soundScript;
    out->hasLodOverride = model.hasLodOverride;
    out->rigProps = castlemist::extract::read_rig_props(modl_bytes);
    out->boneOffsets = model.boneOffsets;

    // Resolve an external skeleton reference up front, before the mesh loop, so
    // BOTH the vertex skin bindings and the joint list bind to the right rig. A
    // .modl with no inline skeleton points at another model's rig by fileId
    // (Skeleton.fileReference); Granny keys bones by name, so we load that rig,
    // then re-map every mesh's boneBindings token -> external bone index (gw2model
    // resolved them against the absent inline skeleton, leaving them all -1).
    // Without this the mesh stays unskinned AND gets no joints -- the visible
    // "shared skeleton" failure. `skel` then feeds the joint list below.
    castlemist::model::Model extRig;                              // storage kept alive for the joints section
    const castlemist::model::Skeleton* skel = &model.skeleton;
    if (model.skeleton.bones.empty() && model.skeleton.externalRef != 0) {
        try {
            std::vector<uint8_t> rigBytes = load_modl_bytes_by_fileid(dat, model.skeleton.externalRef);
            if (!rigBytes.empty()) {
                extRig = castlemist::model::Extractor(rigBytes, tpl).extract();
                if (!extRig.skeleton.bones.empty()) {
                    skel = &extRig.skeleton;
                    if (!out->rigProps.found) out->rigProps = castlemist::extract::read_rig_props(rigBytes);
                    castlemist::model::applySpringOverrides(extRig.skeleton, model.skeleton.springOverrides);
                    std::unordered_map<uint64_t, int> tokMap;
                    for (size_t i = 0; i < extRig.skeleton.bones.size(); ++i)
                        tokMap[castlemist::model::tokenizeBoneName(extRig.skeleton.bones[i].name)] = (int)i;
                    for (auto& mesh : model.meshes) {
                        mesh.boneBindingSkelIndex.assign(mesh.boneBindings.size(), -1);
                        for (size_t k = 0; k < mesh.boneBindings.size(); ++k) {
                            auto it = tokMap.find(castlemist::model::bindingToken(mesh, k, model.meshes));
                            if (it != tokMap.end()) mesh.boneBindingSkelIndex[k] = it->second;
                        }
                    }
                    for (auto& cp : model.clothPieces) {
                        cp.boneBindingSkelIndex.assign(cp.boneBindings.size(), -1);
                        for (size_t k = 0; k < cp.boneBindings.size(); ++k) {
                            auto it = tokMap.find(cp.boneBindings[k]);
                            if (it != tokMap.end()) cp.boneBindingSkelIndex[k] = it->second;
                        }
                    }
                }
            }
        } catch (const std::exception&) { /* leave unresolved; info panel still shows the ref */ }
    }

    const auto decode = [&](uint32_t file, ModelTextureCPU& tex) {
        return opts.reducedTextures ? decode_texture_by_fileid_res(dat, file, tex, false) : decode_texture_by_fileid(dat, file, tex);
    };
    // The textures the materials name, decoded ahead on several threads (opts.parallel). They
    // still join out->textures in the order the materials ask for them.
    struct Ahead { bool done = false, ok = false; ModelTextureCPU tex; };
    std::unordered_map<uint32_t, Ahead> decoded;
    if (opts.parallel && opts.decodeTextures) {
        std::vector<std::pair<uint32_t, Ahead*>> todo;
        for (const auto& m : model.materials)
            for (const auto& t : m.textures)
                if (t.fileId)
                    if (const auto [it, fresh] = decoded.try_emplace(t.fileId); fresh) todo.emplace_back(t.fileId, &it->second);
        parallel_for(todo.size(), [&](size_t i) {
            Ahead& a = *todo[i].second;
            try {
                a.ok = decode(todo[i].first, a.tex);
                a.done = true;
            } catch (const std::exception&) {}   // not done: read again below, where it may throw
        });
    }

    std::map<uint32_t, int> tex_cache; // fileId -> index into out->textures (-1 = tried, failed)
    auto get_texture = [&](uint32_t fileId) -> int {
        if (fileId == 0) return -1;
        auto it = tex_cache.find(fileId);
        if (it != tex_cache.end()) return it->second;
        ModelTextureCPU tex;
        int idx = -1;
        bool got = false;
        if (const auto ahead = decoded.find(fileId); ahead != decoded.end() && ahead->second.done) {
            got = ahead->second.ok;
            tex = std::move(ahead->second.tex);
        } else {
            got = opts.decodeTextures ? decode(fileId, tex)
                                      : peek_texture_by_fileid(dat, fileId, tex);
        }
        if (got) {
            idx = static_cast<int>(out->textures.size());
            out->textures.push_back(std::move(tex));
        }
        tex_cache[fileId] = idx;
        return idx;
    };

    // materialName lives per-MESH in the file (ModelMeshDataV66.materialName),
    // not per-material -- collect the first non-empty one for each
    // materialIndex before building materials, since a real GW2 material
    // usually names every mesh that uses it the same way.
    std::unordered_map<uint32_t, std::string> materialNameByIndex;
    for (const auto& src : model.meshes) {
        if (src.materialName.empty()) continue;
        materialNameByIndex.try_emplace(src.materialIndex, src.materialName);
    }

    // Materials: decode textures, classify diffuse vs normal, detect effects.
    for (const auto& m : model.materials) {
        ModelMaterialCPU mat;
        mat.index = m.index;
        mat.materialFile = m.materialFile;
        mat.materialId = m.materialId;
        mat.materialFlags = m.materialFlags;
        mat.sortLayer = m.sortLayer;
        mat.sortOrder = m.sortOrder;
        {
            auto it = materialNameByIndex.find(m.index);
            if (it != materialNameByIndex.end()) mat.materialName = it->second;
        }
        mat.textureFileIds = m.textureFileIds();
        for (const auto& tt : m.texTransforms) {
            ModelTexTransformCPU c;
            c.flags = tt.flags; c.uvIndex = tt.uvIndex; c.columns = tt.columns; c.rows = tt.rows;
            c.count = tt.count; c.fps = tt.fps; c.rotate = tt.rotate; c.rotate2 = tt.rotate2;
            for (int k = 0; k < 2; ++k) {
                c.scroll[k] = tt.scroll[k]; c.scrollFreq[k] = tt.scrollFreq[k];
                c.scale[k] = tt.scale[k]; c.scaleFreq[k] = tt.scaleFreq[k];
            }
            mat.texTransforms.push_back(c);
        }
        // A texture the material names ONLY as a mask / decal / glow layer is
        // never its base colour, even when it is the biggest one it has --
        // character armor and hair leave the real diffuse slot empty (fileId 0,
        // filled from the composite atlas) and keep only those layers. Roles are
        // the material's token up to its first '_' ("mask", "decal", "glow", ...).
        std::vector<MaterialTextureSlot> slots;
        mat.uvAnimBindings = uv_anim_bindings(m);
        for (const auto& t : m.textures) {
            slots.push_back({t.fileId, castlemist::model::detokenizeName64(t.token), t.uvIndex, t.uvAnimId});
            if (t.blitId && t.fileId) mat.blitSlots.push_back({t.fileId, castlemist::model::detokenizeName64(t.blitId)});
            if (slots.back().role.starts_with("emblem")) mat.emblemUv = static_cast<int8_t>(t.uvIndex);
            if (t.fileId != 0) continue;
            if (slots.back().role == "diffuse") mat.atlasDiffuseUv = static_cast<int8_t>(t.uvIndex);
            else if (slots.back().role == "normal") mat.atlasNormalUv = static_cast<int8_t>(t.uvIndex);
        }
        const std::set<uint32_t> layerFiles = layer_only_files(slots);
        // The normal map by role: a material with a slot named "normal" takes that file (the
        // biggest normal-format one if it names several); a normal-format (BC5) file whose
        // roles are all UV-offset data ("perturb", "*ptrb", "distort", "flow") is never it --
        // 3036412's "perturb" was taken for the normal by size (2026-10-22).
        std::set<uint32_t> normalRoleFiles, offsetOnlyFiles;
        for (const auto& sl : slots)
            if (sl.role == "normal") normalRoleFiles.insert(sl.fileId);
        for (const auto& sl : slots)
            if (sl.role == "perturb" || sl.role.find("ptrb") != std::string::npos ||
                sl.role.rfind("distort", 0) == 0 || sl.role.rfind("flow", 0) == 0)
                offsetOnlyFiles.insert(sl.fileId);
        for (const auto& sl : slots)
            if (!(sl.role == "perturb" || sl.role.find("ptrb") != std::string::npos ||
                  sl.role.rfind("distort", 0) == 0 || sl.role.rfind("flow", 0) == 0))
                offsetOnlyFiles.erase(sl.fileId);
        // 2026-11-05: the base colour by role. A slot the material names "diffuse" is it; a slot it
        // names "normal" / "normalmap" never is, whatever its format. The size rule below took the
        // Tome of Justice's V8U8 "normalmap" (1601536, not BC5, as big as the diffuse) for the base
        // colour: effects drew their normal map as their colour.
        std::set<uint32_t> diffuseRoleFiles, normalNamedFiles;
        for (const auto& sl : slots) {
            if (sl.role == "diffuse") diffuseRoleFiles.insert(sl.fileId);
            if (sl.role == "normal" || sl.role == "normalmap") normalNamedFiles.insert(sl.fileId);
        }
        for (uint32_t fid : diffuseRoleFiles) normalNamedFiles.erase(fid);
        long bestDiffuseArea = -1, bestNormalArea = -1;
        bool diffuseByRole = false;
        for (uint32_t fid : mat.textureFileIds) {
            if (layerFiles.count(fid)) continue;
            int ti = get_texture(fid);
            if (ti < 0) continue;
            const ModelTextureCPU& t = out->textures[ti];
            long area = static_cast<long>(t.width) * t.height;
            // A DDS counts at the size of the file the material names, not of the full copy the
            // pixels came from: doubled detail normal maps (32-bit DDS, so not isNormal) would
            // outgrow the real colour. 3314780 took 277859 for 722849 (2026-12-22).
            if (t.fmt == "DDS") {
                const uint32_t own = get_by_base_id(dat, fid);
                int w = 0, h = 0;
                if (own != 0 && own != t.baseId && dds_row_size(dat, own - 1, w, h))
                    area = static_cast<long>(w) * h;
            }
            if (t.isNormal) {
                if (offsetOnlyFiles.count(fid)) continue;
                if (!normalRoleFiles.empty() && !normalRoleFiles.count(fid)) continue;
                if (area > bestNormalArea) { bestNormalArea = area; mat.normalTex = ti; }
            } else {
                if (normalNamedFiles.count(fid)) continue;
                const bool named = diffuseRoleFiles.count(fid) > 0;
                if (diffuseByRole && !named) continue;
                if ((named && !diffuseByRole) || area > bestDiffuseArea) {
                    bestDiffuseArea = area;
                    mat.diffuseTex = ti;
                    diffuseByRole = diffuseByRole || named;
                }
            }
        }
        // MODL-side transparency hint for the RECONSTRUCTION path only (the
        // game-shader path below overwrites `isEffect` from the real bgfx blend
        // word). `sortLayer` does not exist on ModelMaterialDataV65 -- the field is
        // `sortOrder` -- so the old `m.sortLayer > 0` half of this test was dead and
        // the hint never fired. Use sortOrder, which is what the file actually
        // carries; materialFlags bit 0 alone is not enough (verified on 291977: the
        // solid jade rods carry it too).
        bool flaggedTranslucent = (m.materialFlags & 0x1u) != 0 && (m.sortOrder > 0 || m.sortLayer > 0);
        if (flaggedTranslucent) {
            mat.isEffect = true;
        } else if (mat.diffuseTex >= 0 && !want_game && !out->textures[mat.diffuseTex].rgba.empty()) {
            // Pixel guess ONLY on the fast map-scene path (want_game=false), where
            // we won't get the material's real bgfx render state. On the
            // single-model path the authoritative blend word below decides, so we
            // skip this leaky heuristic -- it was the source of opaque weapon/armor/
            // mount skins being wrongly forced into the effect glow shader.
            mat.isEffect = looks_like_effect(out->textures[mat.diffuseTex].rgba);
        }

        // MODL material constants decode straight to their real, short GW2
        // engine names (base-23 packed, not a hash -- see
        // castlemist::model::decodeToken23's own doc comment). `mtlness` is
        // already a plain [0,1] PBR metalness scalar, used as-is. GW2 has no
        // roughness constant (it's a classic specular-power/strength model,
        // not metallic-roughness); `specstr` (specular strength, itself
        // presumed [0,1]) is the closest available signal, so a HIGH specular
        // strength becomes a LOW glTF roughness as an approximation -- not a
        // verified conversion, just closer than the flat default for a
        // material that clearly has some. Every other named constant is kept
        // in namedConstants regardless (glow/scroll/sss/...), so real
        // per-material data always survives into the export as glTF `extras`
        // even where castlemist doesn't know what to do with it.
        for (const auto& c : m.constants) {
            std::string name = castlemist::model::decodeToken23(c.name);
            if (name.empty()) continue;
            if (name == "mtlness") mat.metallic = std::clamp(c.value[0], 0.0f, 1.0f);
            else if (name == "specstr") mat.roughness = 1.0f - std::clamp(c.value[0], 0.0f, 1.0f);
            mat.namedConstantVectors.emplace_back(
                name, std::array<float, 4>{c.value[0], c.value[1], c.value[2], c.value[3]});
            mat.namedConstants.emplace_back(std::move(name), c.value[0]);
        }

        bool matIsEffect = mat.isEffect; // captured before the move below

        // Real game shaders (bgfx DXBC from the material's AMAT), for the
        // "Shader" render mode. Only for the single-model preview path -- the
        // map scene loads many props and skips this to stay fast. Pass the effect
        // flag so translucent materials pick the AMAT's transparent variant.
        GameMaterial gm;
        std::shared_ptr<const castlemist::extract::ColorLayerRules> layerRules;
        if (want_game) {
            gm = extract_game_material(dat, tpl, m, get_texture, matIsEffect);
        }
        if (opts.blendWords) {
            const MaterialBlendWords::Word w = opts.blendWords->get(dat, m.materialFile, m.token);
            layerRules = w.layers;
            if (!want_game) {
                mat.blendWord = w.state;
                mat.modelColor = w.modelColor;
                mat.modelColorAll = w.modelColorAll;
                mat.neverCut = w.neverCut;
                mat.plant = w.plant;
            }
        }
        if (gm.ok) {
            // Prefer the diffuse/albedo texture the real PS actually samples
            // (resolved from its own sampler bindings) over the "biggest
            // non-normal-format texture this material references" guess
            // above -- a material can reference textures (masks, lightmaps,
            // detail maps) that the largest-area heuristic can pick by
            // mistake even though the shader never binds them as albedo.
            //
            // Picked by LOWEST bound register (t0/s0 first), not by biggest
            // area: GW2 consistently samples the real albedo/diffuse at slot 0
            // (see gw2model.hpp's AmatShader::samplesSlot0 and its callers),
            // with masks/detail/AO maps at higher slots. Area is not a
            // reliable tiebreaker -- a mask authored at the same resolution as
            // the real diffuse (common; 1768614 material 28 ships a 256x256
            // diffuse AND a 256x256 non-albedo texture) ties or even wins on
            // size alone, and which one "wins" then depends on unrelated
            // sampler enumeration order rather than which one the shader
            // actually treats as the base colour.
            int bestSlotTex = -1;
            int bestSlot = std::numeric_limits<int>::max();
            // 2026-11-05: by role first: a sampler the material names "diffuse" is the albedo, one
            // named "normal" / "normalmap" never is (1601525 binds its V8U8 normalmap at t0).
            bool slotByRole = false;
            for (const auto& s : gm.samplers) {
                if (s.global != 0 || s.gameTex < 0) continue;
                const ModelTextureCPU& t = out->textures[s.gameTex];
                if (t.isNormal || s.role == "normal" || s.role == "normalmap") continue;
                const bool named = s.role == "diffuse";
                if (slotByRole && !named) continue;
                if ((named && !slotByRole) || s.slot < bestSlot) {
                    bestSlot = s.slot;
                    bestSlotTex = s.gameTex;
                    slotByRole = slotByRole || named;
                }
            }
            if (bestSlotTex >= 0) mat.diffuseTex = bestSlotTex;
            mat.renderState = gm.renderState;
            mat.hasRenderState = true;
            mat.shaderDiscards = gm.prepassTextureCutout || gm.colourDiscard;
            mat.colourTimesTwo = gm.colourTimesTwo;
            mat.softFade = gm.softFade;
            for (const auto* u : {&gm.vsUniforms, &gm.psUniforms})
                mat.modelColor = mat.modelColor || std::any_of(u->begin(), u->end(), [](const GameShaderUniform& x) { return x.name == "ModelColor"; });
            mat.modelColorAll = gm.modelColorAll;
            mat.recipe = gm.recipe;
            mat.sceneDistortion = gm.recipe && castlemist::extract::samples_scene(*gm.recipe);
            mat.plant = castlemist::extract::plant_kind(gm.vsDXBC, gm.vsUniforms);
            mat.passFlags = gm.shaderPassFlags;
            // The real shader's own bgfx blend word is authoritative: nonzero =>
            // the material is genuinely drawn blended (glow / glass / foliage);
            // zero => it is opaque. Trust it in BOTH directions -- combined with
            // the MODL translucent flag as an OR (either real signal counts), but
            // NO pixel guessing -- so an opaque skin whose diffuse merely *looks*
            // masky is no longer rendered as an effect blob.
            uint32_t blendBits = static_cast<uint32_t>((gm.renderState >> 12) & 0xffffu);
            mat.isEffect = (blendBits != 0) || flaggedTranslucent;
            if (castlemist::extract::is_see_through(gm)) mat.seeThrough = std::make_shared<const GameMaterial>(gm);
        }

        if (mat.plant)
            for (const auto& [name, value] : mat.namedConstantVectors)
                if (name == "grvegp") std::copy_n(std::begin(value), 4, mat.plantSway);

        // The material's one constant can be its flat colour or its fade (material_tint.h). Only by
        // name: any single constant used to count, so `diffade` (1,0,0,0), an opacity, made a
        // ring red with alpha 0, and `speccp`, a specular power, a solid half as bright with
        // alpha 32. Asked here, where the shader's reading of a fade is known.
        if (m.constants.size() == 1) {
            const auto t = castlemist::extract::lone_constant_tint(castlemist::model::decodeToken23(m.constants[0].name),
                                                                   m.constants[0].value, mat.recipe.get(), mat.isEffect);
            std::copy_n(t.begin(), 4, mat.tint);
        }
        mat.paintsNothing = gm.paintsNothing;
        if (mat.paintsNothing) mat.tint[3] = 0.0f;   // or an export shows the hull

        // Which UV channel each of this material's real textures samples (see
        // ModelMaterialCPU::diffuseUv's doc comment) -- read straight off the
        // raw material's own texture list (tex_cache maps its fileId back to
        // the resolved ModelPreview::textures index), since that's the only
        // place uvIndex survives; ModelTextureCPU (deduped by fileId, shared
        // across materials) has nowhere per-material to keep it. Keyed by slot,
        // not file: a file can be the diffuse AND the glow (AMAT 511663), so
        // every slot that isn't the diffuse's / normal's own role is kept as an
        // ExtraTexture instead of silently dropped (see that struct's doc comment).
        assign_texture_slots(mat, slots, layerFiles, get_texture);
        if (layerRules) fill_color_layers(mat, m, *layerRules, get_texture);
        // Heat haze as a mesh (AMAT 47396, the haunted door 499261): it bends the picture behind it
        // and has none of its own. Alpha 0, or an export shows a white plane.
        if (mat.isEffect && mat.sceneDistortion && mat.diffuseTex < 0 && mat.namedConstantVectors.size() == 1 &&
            mat.namedConstantVectors[0].first == "distort")
            mat.tint[3] = 0.0f;
        // A material that names no texture at all ("Black", "AmatShader1") is meant to have none:
        // only slots the file actually names can be missing.
        // A slot no RGBA8 path decodes may be a DDS cubemap (the water 3121604's
        // projection / reflect): kept raw, for the export to write as .dds.
        for (const auto& s : slots) {
            if (get_texture(s.fileId) >= 0) continue;
            const MissingTextureReason reason = missing_texture_reason(dat, s.fileId);
            if (reason != MissingTextureReason::DecodeFailed) {
                mat.missingTextureSlots.push_back({s.fileId, s.role, reason});
                continue;
            }
            if (!out->cubeMaps.count(s.fileId)) {
                std::vector<uint8_t> bytes;
                if (!read_dds_cube_by_fileid(dat, s.fileId, bytes)) {
                    mat.missingTextureSlots.push_back({s.fileId, s.role, reason});
                    continue;
                }
                out->cubeMaps.emplace(s.fileId, std::move(bytes));
            }
            mat.cubeTextures.push_back({-1, s.uv, s.fileId, s.role});
        }

        out->materials.push_back(std::move(mat));
        if (want_game) out->gameMaterials.push_back(std::move(gm));
    }

    // 2026-10-26: a model's material list can skip slots (506639 holds only slot 1, its "helmet_container"
    // helper mesh names slot 0): every consumer takes materialIndex as the position in `materials`, so
    // slots become positions here, and a slot with no material becomes one past the end (no material:
    // the exporter's editor-helper rule drops the mesh). Before, the helper took slot 1's material and
    // the real mesh was dropped.
    auto materialPos = [&](uint32_t slot) -> uint32_t {
        for (size_t i = 0; i < out->materials.size(); ++i)
            if (out->materials[i].index == slot) return static_cast<uint32_t>(i);
        return static_cast<uint32_t>(out->materials.size());
    };

    // Meshes: convert to GVertex + compute overall bounds.
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const auto& src : model.meshes) {
        ModelMeshCPU mesh;
        mesh.materialIndex = materialPos(src.materialIndex);
        for (const auto& m : model.materials)
            if (m.index == src.materialIndex) { mesh.materialToken = m.token; break; }
        mesh.meshName = src.meshName;
        mesh.meshLabel = src.meshLabel;
        mesh.visBone = src.visBone;
        mesh.sourceIndex = src.sourceIndex;
        static_assert(castlemist::model::kFarCopyByName == castlemist::extract::kMeshFlagLodByName);
        mesh.meshFlags = src.flags;
        mesh.fvf = src.fvf;
        mesh.vertexCount = src.vertexCount;
        mesh.hasTangents = src.hasTangents;
        mesh.hasColor = src.hasColor;
        // Smooth-skin only if the mesh has per-vertex blend data AND its bindings
        // resolved to bones.
        int resolved = 0;
        for (int bi : src.boneBindingSkelIndex) if (bi >= 0) ++resolved;
        const auto& bmap = src.boneBindingSkelIndex;
        bool smoothSkin = src.hasSkin && !bmap.empty() && resolved > 0;
        // Rigid single-bone attach: weapon blades / rigid props carry no per-vertex
        // weights (hasSkin=false), but the whole sub-mesh binds to ONE bone via its
        // single boneBinding. Without this they get pinned to bone 0 (root) and drift
        // off / separate from the hand as the rig animates. Bind every vertex to that
        // bone so the piece follows its attach bone (assembling into the pose).
        int rigidBone = -1;
        if (!smoothSkin && resolved > 0)
            for (int bi : bmap) if (bi >= 0) { rigidBone = bi; break; }
        mesh.hasSkin = smoothSkin || (rigidBone >= 0);
        castlemist::model::describeFvf(src.fvf, &mesh.stride);
        mesh.vertices.reserve(src.vertices.size());
        for (const auto& v : src.vertices) {
            GVertex g{v.px, v.py, v.pz, v.nx, v.ny, v.nz, v.tx, v.ty, v.tz, v.bx, v.by, v.bz, v.u, v.v};
            for (int c = 0; c < 7; ++c) { g.uv1[c][0] = v.uv[c][0]; g.uv1[c][1] = v.uv[c][1]; }
            for (int c = 0; c < 4; ++c) g.col[c] = v.color[c];
            if (smoothSkin) {
                for (int c = 0; c < 4; ++c) {
                    int raw = v.boneIdx[c];
                    int sk = (raw >= 0 && raw < static_cast<int>(bmap.size())) ? bmap[raw] : -1;
                    g.bidx[c] = static_cast<uint32_t>(sk >= 0 ? sk : 0);
                    g.bwt[c] = (sk >= 0) ? v.boneWt[c] : 0.0f;
                }
                float s = g.bwt[0] + g.bwt[1] + g.bwt[2] + g.bwt[3];
                if (s > 1e-6f) { for (int c = 0; c < 4; ++c) g.bwt[c] /= s; }
                else { g.bwt[0] = 1; g.bwt[1] = g.bwt[2] = g.bwt[3] = 0; }
            } else if (rigidBone >= 0) {
                g.bidx[0] = static_cast<uint32_t>(rigidBone);
                g.bidx[1] = g.bidx[2] = g.bidx[3] = 0;
                g.bwt[0] = 1.0f; g.bwt[1] = g.bwt[2] = g.bwt[3] = 0.0f;
            }
            mesh.vertices.push_back(g);
            lo[0] = std::min(lo[0], v.px); lo[1] = std::min(lo[1], v.py); lo[2] = std::min(lo[2], v.pz);
            hi[0] = std::max(hi[0], v.px); hi[1] = std::max(hi[1], v.py); hi[2] = std::max(hi[2], v.pz);
        }
        if (opts.blendShapes) mesh.morphs = game_blend_shapes(src);
        if (opts.clipShapes) mesh.fileShapes = file_shapes(src);
        mesh.indices = src.indices;
        mesh.lodIndices = src.lods;   // extra LOD index buffers (same verts)
        out->totalVerts += static_cast<uint32_t>(mesh.vertices.size());
        out->totalTris += static_cast<uint32_t>(mesh.indices.size() / 3);
        out->meshes.push_back(std::move(mesh));
    }
    // Authored cloth pieces (ModelFileData.clothData): each has its own mesh, constraints and pins.
    // Game 1:1 counts them by the same rule (gw2bgfx_view.cpp), so a part number means one piece.
    for (const auto& cp : model.clothPieces) {
        if (cp.verts.empty()) continue;
        ClothPieceCPU d = cloth_piece(cp, cp.boneBindingSkelIndex);
        d.materialIndex = materialPos(cp.materialIndex);
        for (const auto& m : model.materials)
            if (m.index == cp.materialIndex) { d.materialToken = m.token; break; }
        out->clothPieces.push_back(std::move(d));
    }
    if (opts.clothMeshes) append_rest_cloth(*out);
    if (opts.clothMeshes || (out->totalVerts == 0 && skel->bones.empty()))
        for (const ClothPieceCPU& cp : out->clothPieces)
            for (const GVertex& v : cp.vertices) {
                lo[0] = std::min(lo[0], v.px); lo[1] = std::min(lo[1], v.py); lo[2] = std::min(lo[2], v.pz);
                hi[0] = std::max(hi[0], v.px); hi[1] = std::max(hi[1], v.py); hi[2] = std::max(hi[2], v.pz);
            }

    // Bail only when there is truly nothing to show: no mesh, no cloth
    // AND no skeleton.
    // An anim-only MODL has the latter but not the former (see the comment at
    // the top of this function) and is still worth a skeleton-only preview.
    if (out->totalVerts == 0 && skel->bones.empty() && out->clothPieces.empty()) {
        return nullptr;
    }
    if (out->totalVerts == 0) {
        // No mesh to bound -- fall back to the skeleton's own bind-pose extents
        // so the camera frames the rig instead of inheriting the +-1e30
        // sentinel bounds above (which would put the "model" astronomically
        // far from the orbit camera; see geometry.cpp's set_model()).
        for (const auto& b : skel->bones) {
            lo[0] = std::min(lo[0], b.worldPos[0]); lo[1] = std::min(lo[1], b.worldPos[1]);
            lo[2] = std::min(lo[2], b.worldPos[2]);
            hi[0] = std::max(hi[0], b.worldPos[0]); hi[1] = std::max(hi[1], b.worldPos[1]);
            hi[2] = std::max(hi[2], b.worldPos[2]);
        }
    }

    // Skeleton (bind pose) + embedded-animation metadata. `skel` is the inline rig,
    // or the external rig resolved up front (see the fileReference block above).
    out->skeletonVersion = skel->fileVersion;
    out->skeletonType = skel->skelDataType;
    out->externalSkeletonRef = model.skeleton.externalRef;
    out->joints.reserve(skel->bones.size());
    for (const auto& b : skel->bones) {
        ModelJoint j;
        j.pos[0] = b.worldPos[0]; j.pos[1] = b.worldPos[1]; j.pos[2] = b.worldPos[2];
        j.parent = b.parent;
        j.name = b.name;
        for (int k = 0; k < 3; ++k) j.localPos[k] = b.localPos[k];
        for (int k = 0; k < 4; ++k) j.localQuat[k] = b.localQuat[k];
        for (int k = 0; k < 9; ++k) j.localScale[k] = b.scaleShear[k];
        for (int k = 0; k < 16; ++k) j.invWorld[k] = b.invWorld[k];
        j.billboard = castlemist::extract::billboard_kind(b.flags);
        j.spring = b.spring;
        out->joints.push_back(std::move(j));
    }
    out->hasAnimation = model.anim.present;
    out->animationVersion = model.anim.present ? static_cast<int>(model.anim.chunkVersion) : -1;
    out->animationType = model.anim.typeKey;
    out->animationModelRef = model.anim.modelReference;
    for (const auto& imp : model.anim.imports) out->animationImports.push_back(imp.fileId);

    // Pull in the external animation banks before decoding. A geometry MODL
    // usually carries one static "zeropose" and names the files holding its real
    // locomotion in ModelFileAnimationBank.imports; without this the model looks
    // rigged but has nothing to play. Same shape as the external-rig resolution
    // above, one level over: reference by fileId, followed through the DAT.
    // Cheap when there is nothing to do -- the call returns immediately on an
    // empty import list.
    castlemist::model::EachIndex each;
    if (opts.parallel) each = [](size_t n, const std::function<void(size_t)>& fn) { parallel_for(n, fn); };
    if (opts.resolveAnimImports)
        castlemist::model::resolveAnimImports(model, tpl, [&](uint32_t fileId) {
            return load_modl_bytes_by_fileid(dat, fileId);
        }, 256, each);

    if (opts.parallel) {
        const auto& clips = model.anim.clips;
        std::vector<std::optional<castlemist::granny::Anim>> anims(clips.size());
        parallel_for(clips.size(), [&](size_t i) {
            try { anims[i] = castlemist::granny::decodeClip(clips[i]); } catch (const std::exception&) {}
        });
        append_decoded_clips(clips, *out, [&](const castlemist::model::AnimClip& c) {
            auto& a = anims[static_cast<size_t>(&c - clips.data())];
            return a ? std::move(*a) : castlemist::granny::decodeClip(c);
        });
    } else {
        append_decoded_clips(model.anim.clips, *out);
    }
    for (const castlemist::model::AnimClip& c : model.anim.clips)
        if (c.legChains >= 0) out->rigProps.clip_chains[c.token] = c.legChains != 0;
    if (opts.aimSettings) read_aim_settings(*out, dat);

    // Particle clouds + effect lights. Resolve each bone token64 to a joint index
    // via the same name->token hash the skeleton uses, so emitters/lights attach
    // to the right bone (bind-pose position).
    {
        const auto& fx = model.effects;
        std::unordered_map<uint64_t, int> tokToJoint;
        // `skel`: the model's own rig, or the external one it names (the joint list above is
        // built from the same bones, so these indices are indices into out->joints).
        for (size_t j = 0; j < skel->bones.size(); ++j)
            tokToJoint[castlemist::model::tokenizeBoneName(skel->bones[j].name)] = static_cast<int>(j);
        auto resolveBone = [&](uint64_t tok) -> int {
            if (!tok) return -1;
            auto it = tokToJoint.find(tok);
            return it == tokToJoint.end() ? -1 : it->second;
        };
        auto copy2 = [](const float s[2], float d[2]) { d[0]=s[0]; d[1]=s[1]; };
        for (const auto& c : fx.clouds) {
            ParticleCloudCPU pc;
            pc.materialIndex = materialPos(c.materialIndex); pc.flags = c.flags; pc.fvf = c.fvf; pc.drag = c.drag;
            for (int k = 0; k < 3; ++k) { pc.acceleration[k]=c.acceleration[k]; pc.velocity[k]=c.velocity[k]; }
            pc.emitterIndices = c.emitterIndices;
            pc.obstacleIndices = c.obstacleIndices;
            pc.boneJoint = resolveBone(c.bone);
            out->clouds.push_back(std::move(pc));
        }
        for (const auto& e : fx.emitters) {
            ParticleEmitterCPU em;
            em.spawnPeriod = e.spawnPeriod; em.spawnProbability = e.spawnProbability;
            copy2(e.spawnGroupSize, em.spawnGroupSize); copy2(e.spawnRadius, em.spawnRadius); copy2(e.lifetime, em.lifetime);
            em.spawnShape = e.spawnShape; em.drag = e.drag;
            for (int r=0;r<4;++r){ copy2(e.velocity[r],em.velocity[r]); copy2(e.acceleration[r],em.acceleration[r]); }
            for (int r=0;r<2;++r) for (int c=0;c<4;++c){ em.colorBegin[r][c]=e.colorBegin[r][c]; em.colorEnd[r][c]=e.colorEnd[r][c]; }
            em.colorPeriod = e.colorPeriod; copy2(e.colorFalloff, em.colorFalloff);
            em.offset = e.offset;
            copy2(e.spawnWindEmit, em.spawnWindEmit); copy2(e.spawnWindSpeed, em.spawnWindSpeed); em.windInfluence = e.windInfluence;
            em.opacityCurve = e.opacityCurve; em.scaleCurve = e.scaleCurve;
            em.opacityCurvePreset = e.opacityCurvePreset; em.scaleCurvePreset = e.scaleCurvePreset;
            em.emitterFlags = e.emitterFlags; em.flags = e.flags;
            for (int k=0;k<12;++k) em.transform[k]=e.transform[k]; em.hasTransform = e.hasTransform;
            em.hasPlane = e.hasPlane; em.alignmentType = e.alignmentType;
            for (int k=0;k<3;++k) em.alignmentDir[k]=e.alignmentDir[k];
            copy2(e.rotationInitial, em.rotationInitial); copy2(e.rotationChange, em.rotationChange); em.rotationDrag = e.rotationDrag;
            for (int r=0;r<2;++r){ copy2(e.scaleInitial[r],em.scaleInitial[r]); copy2(e.scaleChange[r],em.scaleChange[r]); }
            for (int k=0;k<4;++k) em.texCoordRect[k]=e.texCoordRect[k];
            em.flipbook.present = e.flipbook.present; em.flipbook.columns = e.flipbook.columns;
            em.flipbook.rows = e.flipbook.rows; em.flipbook.count = e.flipbook.count;
            em.flipbook.start = e.flipbook.start; em.flipbook.fps = e.flipbook.fps;
            em.hasMesh = e.hasMesh; em.meshFileId = e.meshFileId;
            em.extra.present = e.hasV70Extras;
            copy2(e.accelerationDistRange, em.extra.accelerationDistRange); copy2(e.accelerationDistSpeed, em.extra.accelerationDistSpeed);
            copy2(e.velocityDistRange, em.extra.velocityDistRange); copy2(e.velocityDistSpeed, em.extra.velocityDistSpeed);
            copy2(e.velocityInherit, em.extra.velocityInherit);
            em.extra.affinity = e.affinity;
            {
                const auto& m = e.mesh;
                auto& d = em.extra.mesh;
                d.present = m.present; d.fileId = m.fileId; d.alignment = m.alignment;
                d.bankThreshold = m.bankThreshold; d.bankScale = m.bankScale; d.obstacleRadius = m.obstacleRadius;
                for (int r = 0; r < 3; ++r) {
                    copy2(m.rotation[r], d.rotation[r]); copy2(m.scaleChange[r], d.scaleChange[r]);
                    copy2(m.scaleInitial[r], d.scaleInitial[r]); copy2(m.spin[r], d.spin[r]);
                    d.rotationDrag[r] = m.rotationDrag[r];
                }
            }
            em.boneJoint = resolveBone(e.bone); // -1: the emitter attaches by its owning cloud's bone
            out->emitters.push_back(std::move(em));
        }
        for (const auto& L : fx.lights) {
            EffectLightCPU lc;
            for (int k=0;k<3;++k) lc.color[k]=L.color[k];
            lc.intensity = L.intensity; lc.nearDistance = L.nearDistance; lc.farDistance = L.farDistance;
            lc.boneJoint = resolveBone(L.bone);
            if (lc.boneJoint >= 0 && lc.boneJoint < (int)out->joints.size())
                for (int k=0;k<3;++k) lc.pos[k] = out->joints[lc.boneJoint].pos[k];
            out->effectLights.push_back(std::move(lc));
        }
        for (const auto& sys : fx.lightningSystems)
            for (uint16_t bi : sys.bolts) {
                if (bi >= fx.lightningBolts.size()) continue;
                const auto& b = fx.lightningBolts[bi];
                LightningBoltCPU lb;
                lb.materialIndex = materialPos(sys.materialIndex);
                for (uint16_t ni : b.nodes) {
                    if (ni >= fx.lightningNodes.size()) continue;
                    for (uint16_t ci : fx.lightningNodes[ni].children)
                        if (ci < fx.lightningNodes.size())
                            lb.edges.emplace_back(resolveBone(fx.lightningNodes[ni].bone),
                                                  resolveBone(fx.lightningNodes[ci].bone));
                }
                for (int k = 0; k < 3; ++k) { lb.colorBegin[k] = b.colorBegin[k]; lb.colorEnd[k] = b.colorEnd[k]; }
                copy2(b.lifetime, lb.lifetime); copy2(b.opacity, lb.opacity); copy2(b.texRange, lb.texRange);
                copy2(b.thicknessRange, lb.thicknessRange);
                lb.texOffset = b.texOffset; lb.texScale = b.texScale; lb.texSpeed = b.texSpeed;
                lb.variance = b.variance; lb.noise = b.noise; lb.numSegments = b.numSegments; lb.type = b.type;
                lb.boneJoint = resolveBone(b.bone ? b.bone : sys.bone);
                lb.system = sys.bone;
                lb.flags = b.flags; lb.colorPeriod = b.colorPeriod; copy2(b.colorFalloff, lb.colorFalloff);
                lb.fps = b.fps; lb.frequency = b.frequency; lb.probability = b.probability;
                lb.groupMin = b.groupMin; lb.groupMax = b.groupMax;
                lb.opacityPreset = b.opacityPreset; lb.thicknessPreset = b.thicknessPreset; lb.variancePreset = b.variancePreset;
                lb.flipbook = {b.flipbook.present, b.flipbook.columns, b.flipbook.rows, b.flipbook.count, b.flipbook.start, b.flipbook.fps};
                // The nodes it names and those below them, numbered anew.
                std::vector<uint16_t> named;
                std::unordered_map<uint16_t, uint16_t> newIndex;
                const auto name_node = [&](uint16_t ni) {
                    if (ni < fx.lightningNodes.size() && newIndex.emplace(ni, static_cast<uint16_t>(named.size())).second) named.push_back(ni);
                };
                for (uint16_t ni : b.nodes) name_node(ni);
                for (size_t i = 0; i < named.size(); ++i)
                    for (uint16_t ci : fx.lightningNodes[named[i]].children) name_node(ci);
                for (uint16_t ni : named) {
                    const auto& n = fx.lightningNodes[ni];
                    LightningNodeCPU d;
                    d.joint = resolveBone(n.bone);
                    d.bone = n.bone;
                    d.flags = n.flags; d.probability = n.probability; copy2(n.radius, d.radius);
                    d.shape = n.shape; d.updatePos = n.updatePos;
                    for (uint16_t ci : n.children)
                        if (const auto it = newIndex.find(ci); it != newIndex.end()) d.children.push_back(it->second);
                    lb.nodes.push_back(std::move(d));
                }
                out->lightning.push_back(std::move(lb));
            }
        for (const auto& st : fx.streaks) {
            StreakCPU d;
            d.bone = st.bone; d.boneJoint = resolveBone(st.bone);
            for (int k = 0; k < 3; ++k) { d.acceleration[k] = st.acceleration[k]; d.velocity[k] = st.velocity[k]; }
            d.anchorIndices = st.anchorIndices; d.flags = st.flags; d.materialIndex = materialPos(st.materialIndex);
            d.jitter = st.jitter; d.noise = st.noise; d.spawnDist = st.spawnDist; d.texScale = st.texScale; d.wind = st.wind;
            out->streaks.push_back(std::move(d));
        }
        for (const auto& an : fx.streakAnchors) {
            StreakAnchorCPU d;
            d.bone = an.bone; d.boneJoint = resolveBone(an.bone);
            d.colorStart = an.colorStart; d.colorEnd = an.colorEnd;
            d.falloff = an.falloff; d.lifetime = an.lifetime; d.texV = an.texV; d.flags = an.flags;
            out->streakAnchors.push_back(d);
        }
        for (const auto& ob : fx.obstacles) {
            ObstacleCPU d;
            d.bone = ob.bone; d.boneJoint = resolveBone(ob.bone);
            d.affinity = ob.affinity; d.flags = ob.flags; d.type = ob.type; d.response = ob.response;
            d.dragCoef = ob.dragCoef; d.gravityCoef = ob.gravityCoef;
            d.length = ob.length; d.width = ob.width; d.height = ob.height; d.radius = ob.radius;
            for (int k = 0; k < 12; ++k) d.transform[k] = ob.transform[k];
            d.hasTransform = ob.hasTransform;
            out->obstacles.push_back(d);
        }
        for (const auto& w : fx.winds) {
            EffectWindCPU d;
            d.bone = w.bone; d.boneJoint = resolveBone(w.bone);
            d.farDistance = w.farDistance; d.intensity = w.intensity; d.nearDistance = w.nearDistance;
            out->effectWinds.push_back(d);
        }
        for (auto& clipTracks : out->animClipEffectTracks)
            for (auto& t : clipTracks) t.boneJoint = resolveBone(t.bone);
    }

    for (int i = 0; i < 3; ++i) out->center[i] = (lo[i] + hi[i]) * 0.5f;
    float ext[3] = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
    out->radius = 0.5f * std::sqrt(ext[0] * ext[0] + ext[1] * ext[1] + ext[2] * ext[2]);
    if (out->radius < 1e-3f) out->radius = 1.0f;
    if (out->totalVerts == 0 && !skel->bones.empty()) {  // a rig alone: frame its bones (the bounds above hold far-off camera points too)
        std::vector<RigNodeKind> kinds;
        std::vector<const float*> at;
        for (const auto& b : skel->bones) {
            kinds.push_back(rig_node_kind(b.name));
            at.push_back(b.worldPos);
        }
        rig_frame(kinds, at, out->center, out->radius);
    }
    if (want_game) {   // the materials that sprites and ribbons are drawn with
        const auto mean = [&](int texture) {
            if (texture < 0 || size_t(texture) >= out->textures.size()) return castlemist::extract::PictureMean{};
            const ModelTextureCPU& t = out->textures[size_t(texture)];
            CappedTexture small;
            if (t.rgba.size() < 4 && decode_texture_capped(dat, t.fileId, 32, small) && !small.mips.empty())
                return castlemist::extract::picture_mean(small.mips[0]);
            return castlemist::extract::picture_mean(t.rgba);
        };
        const auto read = [&](uint32_t i) {
            if (i >= out->materials.size() || i >= out->gameMaterials.size()) return;
            ModelMaterialCPU& m = out->materials[i];
            if (m.spriteLaw.known || m.sceneDistortion) return;
            m.spriteLaw = castlemist::extract::read_sprite_law(out->gameMaterials[i], m.diffuseTex, mean);
            if (m.spriteLaw.picture >= 0 && std::ranges::none_of(out->meshes, [&](const ModelMeshCPU& mesh) { return mesh.materialIndex == i; })) m.diffuseTex = m.spriteLaw.picture;
            if (castlemist::extract::SpriteLaw& law = m.spriteLaw; law.weak_colour || law.weak_solid)   // at rest many are at 0: as strong as a clip makes it
                for (size_t c = 0; c < out->animClipConsts.size() && c < out->animClips.size(); ++c)
                    if (const auto* moves = castlemist::extract::clip_constant(out->animClipConsts[c], m.materialId, "diffade"))
                        for (int step = 0; step <= 16; ++step) {
                            float v[4];
                            castlemist::extract::sample_clip_track(moves->hasTrack, moves->curve, moves->initial, out->animClips[c].duration * float(step) / 16, v);
                            if (std::isfinite(v[0])) law.weak = std::max(law.weak, v[0]);
                        }
        };
        for (const auto& c : out->clouds) read(c.materialIndex);
        for (const auto& c : out->lightning) read(c.materialIndex);
        for (const auto& c : out->streaks) read(c.materialIndex);
    }
    if (want_game && opts.decodeTextures && opts.bakeSurfaces) castlemist::extract::bake_surfaces(*out, nullptr, nullptr, opts.stop);   // not what reads the armor atlas yet
    return out;
}

// Text fallback for a MODL that build_model_preview() turned down (no mesh AND
// no skeleton -- inline or external). Verified against real anim-only MODLs
// (e.g. base_id 66 in a live gw2index): a "locomotion bank" file carries clips
// but literally no Skeleton chunk of its own, inline or by reference -- the
// character/mount model that IMPORTS it as an animation bank (see
// resolveAnimImports's caller comment) owns the actual rig, so there is no
// skeleton here to pose. Still worth describing: each clip's name/duration and
// the bone names its tracks drive (Granny keys tracks by name, not index).
std::wstring describe_animation_only_modl(const std::vector<uint8_t>& modl_bytes, const nlohmann::json& tpl) {
    castlemist::model::Model model;
    try {
        model = castlemist::model::Extractor(modl_bytes, tpl).extract();
    } catch (const std::exception&) {
        return {};
    }
    if (!model.anim.present || model.anim.clips.empty()) return {};

    std::wstring s = L"GW2 animation-only model (no mesh, no skeleton in this file)\r\n"
                      L"Its clip(s) drive bones by name in whichever character/mount model\r\n"
                      L"imports this file as an animation bank -- there is no rig here to pose.\r\n\r\n";
    wchar_t line[96];
    for (const auto& c : model.anim.clips) {
        if (c.rawGranny.empty()) continue;
        castlemist::granny::Anim clip = castlemist::granny::decodeClip(c);
        if (clip.status == castlemist::granny::Status::Malformed) {
            s += L"Clip -- MALFORMED Granny animation, not decoded: ";
            s += castlemist::core::from_ascii(clip.error);
            s += L"\r\n\r\n";
            continue;
        }
        if (!clip.valid) continue;
        // The name is appended as a string, not formatted into the fixed line: a
        // long one used to overflow it and leave it unterminated (R19 H2).
        s += L"Clip \"" + castlemist::core::utf8_label(clip.name, 256, L"(unnamed)") + L"\"";
        swprintf(line, 96, L" -- %.2fs, %zu bone track(s)\r\n", clip.duration, clip.tracks.size());
        s += line;
        s += L"  bones: ";
        for (size_t i = 0; i < clip.tracks.size() && i < 24; ++i) {
            if (i) s += L", ";
            s += castlemist::core::from_ascii(clip.tracks[i].name);
        }
        if (clip.tracks.size() > 24) s += L", ...";
        s += L"\r\n\r\n";
    }
    return s;
}

namespace {

/// The names of the model's sounds: its script's, then those of the scripts it shares.
/// A file that is missing or does not read adds nothing.
void read_sound_groups(ModelPreview& out, Gw2Dat& dat, const nlohmann::json& tpl) {
    if (!out.soundScript) return;
    const auto read = [&](uint32_t fileId) { return load_modl_bytes_by_fileid(dat, fileId); };
    const auto add = [&](const SoundScriptView& view, uint32_t fileId, const std::string& name) {
        ModelSoundGroup g;
        g.name = name;
        g.fileId = fileId;
        for (const ScriptSound& s : view.sounds) g.sounds.push_back(s.label);
        out.soundGroups.push_back(std::move(g));
    };
    const std::vector<uint8_t> bytes = read(out.soundScript);
    SoundScriptView own;
    try {
        own = read_sound_script(bytes, tpl);
    } catch (const std::exception&) {
        own.ok = false;
    }
    if (!own.ok) return;
    add(own, out.soundScript, {});
    for (const SharedSoundScript& s : read_shared_scripts(own, bytes, read, tpl)) add(s.view, s.from.fileId, s.from.label);
}

} // namespace

// Convenience overload for the single-model preview path, which (by design,
// see decompress_raw_entry) has no shared Gw2Dat to reuse -- it opens its own
// short-lived one. Not for a loop over many models: that one opens it once.
std::shared_ptr<ModelPreview> build_model_preview(const std::vector<uint8_t>& modl_bytes, const std::string& dat_path,
                                                   const nlohmann::json& tpl, bool want_game,
                                                   const std::function<bool()>& stop, uint64_t materials) {
    Gw2Dat dat;
    try {
        load_dat_file(dat, dat_path);
    } catch (const std::exception&) {
        // Leave `dat` at its empty default state: get_by_base_id/decode_texture_by_fileid
        // simply fail to resolve any texture against empty tables, so the model still
        // builds (untextured) instead of the whole preview failing.
    }
    ModelLoadOptions opts;
    opts.wantGame = want_game;
    opts.blendShapes = true;
    opts.clipShapes = true;
    opts.clothMeshes = true;
    opts.aimSettings = true;
    opts.parallel = true;
    opts.stop = stop;
    opts.permutation = materials;
    auto out = build_model_preview(modl_bytes, dat, tpl, opts);
    if (out) read_sound_groups(*out, dat, tpl);
    return out;
}

std::shared_ptr<ModelPreview> build_anim_entry_preview(const std::vector<uint8_t>& modl_bytes, const std::string& dat_path,
                                                       const nlohmann::json& tpl) {
    Gw2Dat dat;
    try {
        load_dat_file(dat, dat_path);
    } catch (const std::exception&) {
        // As the overload above: an empty archive resolves nothing, and the rig still builds.
    }
    ModelLoadOptions opts;
    opts.resolveAnimImports = !animation_entries_light();
    opts.clothMeshes = true;
    opts.aimSettings = true;
    opts.parallel = true;
    auto out = build_model_preview(modl_bytes, dat, tpl, opts);
    if (out) read_sound_groups(*out, dat, tpl);
    return out;
}

// Decompress a MODL entry addressed by fileId (mirrors decode_texture_by_fileid
// but returns the raw decompressed packfile bytes).
std::vector<uint8_t> load_modl_bytes_by_fileid(Gw2Dat& dat, uint32_t fileId) {
    uint32_t base = get_by_base_id(dat, fileId);
    if (base == 0 || base - 1 >= dat.mft_data_list.size()) return {};
    const MftData& e = dat.mft_data_list[base - 1];
    try {
        std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
        if (e.compression_flag != 0 && raw.size() < 12) return {};
        return castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
    } catch (const std::exception&) {
        return {};
    }
}

// Builds a lit grey ground surface from the terrain height-map grid. Vertices
// are placed in the same world space as the props (GW2 is Z-up: X/Y horizontal,
// Z = height), so the terrain lines up under the placed models. Normals come
// from height central-differences for shading. No terrain textures yet.
// hasWaterZ/waterZ: the real water plane, parsed from PackMapCollideV16::

} // namespace castlemist::extract

// Public (entry_extractor.h, global namespace).
MaterialBlendWords::Word MaterialBlendWords::get(Gw2Dat& dat, uint32_t amatFile, uint64_t materialToken) {
    const std::pair<uint32_t, uint64_t> key{amatFile, materialToken};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (const auto it = words_.find(key); it != words_.end()) return it->second;
    }
    // Read outside the lock: two threads may read the same file once each.
    Word word;
    try {
        const auto tpl = castlemist::tpl::get_or_auto_load();
        const uint32_t base = get_by_base_id(dat, amatFile);
        if (tpl && base) {
            const std::vector<uint8_t> amat = castlemist::extract::decompress_by_index(dat, base - 1);
            if (!amat.empty()) {
                const auto set = castlemist::model::Extractor(amat, *tpl).extractAmat(materialToken);
                if (set.vsIndex >= 0 && set.psIndex >= 0) word.state = set.renderState;
                if (word.state && static_cast<size_t>(set.psIndex) < set.shaders.size())
                    word.neverCut = !set.prepassTextureCutout && !set.shaders[static_cast<size_t>(set.psIndex)].hasTextureDiscard;
                static constexpr std::string_view kName = "ModelColor";   // in the shader blob's uniform table
                for (int i : {set.vsIndex, set.psIndex, set.transVsIndex, set.transPsIndex})
                    if (i >= 0 && static_cast<size_t>(i) < set.shaders.size()) {
                        const std::vector<uint8_t>& x = set.shaders[static_cast<size_t>(i)].dxbc;
                        word.modelColor = word.modelColor || std::search(x.begin(), x.end(), kName.begin(), kName.end()) != x.end();
                    }
                if (set.vsIndex >= 0 && static_cast<size_t>(set.vsIndex) < set.shaders.size())
                    word.plant = castlemist::extract::plant_kind(set.shaders[static_cast<size_t>(set.vsIndex)].dxbc);
                word.layers = std::make_shared<const castlemist::extract::ColorLayerRules>(
                    castlemist::extract::find_color_layers(set, set.psIndex));
                word.modelColorAll = word.modelColor && castlemist::extract::placement_colours_all(set, set.vsIndex, set.psIndex);
            }
        }
    } catch (const std::exception&) {
        word = {};
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return words_.emplace(key, word).first->second;
}

// Public (entry_extractor.h, global namespace): a model against the open dat.
std::shared_ptr<ModelPreview> load_model_by_fileid(Gw2Dat& dat, uint32_t file_id, bool want_game) {
    return load_model_by_fileid(dat, file_id, ModelLoadOptions{want_game, true});
}

std::shared_ptr<ModelPreview> load_model_by_fileid(Gw2Dat& dat, uint32_t file_id, const ModelLoadOptions& opts) {
    auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) return nullptr;
    std::vector<uint8_t> bytes = castlemist::extract::load_modl_bytes_by_fileid(dat, file_id);
    if (bytes.empty()) return nullptr;
    auto model = castlemist::extract::build_model_preview(bytes, dat, *tpl, opts);
    if (model) model->sourceFileId = file_id;
    return model;
}

std::shared_ptr<const GameMaterial> trace_terrain_game_material(Gw2Dat& dat, uint32_t amatFileId, size_t positions) {
    if (amatFileId == 0 || positions == 0 || positions > 255) return nullptr;
    auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) return nullptr;
    // A stand-in MODL material: texture j has the made-up fileId j + 1, which
    // the callback maps back to position j (the chunk's own fileIds are
    // resolved by the caller, per chunk).
    castlemist::model::Material m;
    m.materialFile = amatFileId;
    m.textures.resize(positions);
    for (size_t j = 0; j < positions; ++j) m.textures[j].fileId = static_cast<uint32_t>(j + 1);
    try {
        GameMaterial g = castlemist::extract::extract_game_material(
            dat, *tpl, m, [](uint32_t fid) { return static_cast<int>(fid) - 1; }, false);
        if (!g.ok) return nullptr;
        g.source.reset();   // the stand-in material means nothing to a reader
        return std::make_shared<const GameMaterial>(std::move(g));
    } catch (const std::exception&) {
        return nullptr;
    }
}

std::shared_ptr<const GameMaterial> trace_water_game_material(Gw2Dat& dat, uint32_t amatFileId, size_t positions,
                                                              const std::vector<uint32_t>& constantTokens,
                                                              const std::vector<std::array<float, 4>>& constantValues) {
    if (amatFileId == 0 || positions > 255) return nullptr;
    auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) return nullptr;
    // As trace_terrain_game_material: texture j is the made-up fileId j + 1.
    castlemist::model::Material m;
    m.materialFile = amatFileId;
    m.textures.resize(positions);
    for (size_t j = 0; j < positions; ++j) m.textures[j].fileId = static_cast<uint32_t>(j + 1);
    for (size_t k = 0; k < constantTokens.size() && k < constantValues.size(); ++k) {
        castlemist::model::MatConstant c;
        c.name = constantTokens[k];
        for (int i = 0; i < 4; ++i) c.value[i] = constantValues[k][static_cast<size_t>(i)];
        m.constants.push_back(c);
    }
    try {
        GameMaterial g = castlemist::extract::extract_game_material(
            dat, *tpl, m, [](uint32_t fid) { return static_cast<int>(fid) - 1; }, false);
        if (!g.ok) return nullptr;
        // The preset's shore and specular constants (`spclr`, `shrclr`, ...) do not
        // spell their uniforms' names (`SpecularCp`, `ShoreColor`, ...): they pair
        // through the picked shaders' own constant tokens.
        const uint32_t base = get_by_base_id(dat, amatFileId);
        if (base != 0) {
            const std::vector<uint8_t> amat = castlemist::extract::decompress_by_index(dat, base - 1);
            const castlemist::model::AmatSet set = castlemist::model::Extractor(amat, *tpl).extractAmat(0);
            auto tokens = [&](int idx) -> const std::vector<uint32_t>* {
                return idx >= 0 && static_cast<size_t>(idx) < set.shaders.size()
                           ? &set.shaders[static_cast<size_t>(idx)].constantTokens : nullptr;
            };
            if (const auto* t = tokens(set.vsIndex))
                castlemist::extract::bind_constants_by_shader_tokens(m.constants, g.vsUniforms, *t, g.vsConsts);
            if (const auto* t = tokens(set.psIndex))
                castlemist::extract::bind_constants_by_shader_tokens(m.constants, g.psUniforms, *t, g.psConsts);
        }
        g.source.reset();
        return std::make_shared<const GameMaterial>(std::move(g));
    } catch (const std::exception&) {
        return nullptr;
    }
}
