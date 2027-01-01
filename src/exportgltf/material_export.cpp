/// @file
/// @brief ModelMaterialCPU -> glTF PBR metallic-roughness material.
///
/// glTF's material fields (baseColorTexture, normalTexture, emissiveTexture,
/// alphaMode, alphaCutoff) are native, well-specified concepts every tool in
/// the glTF -> Blender -> FBX -> Unity chain already carries through via
/// shared property names (`_MainTex`, `_BumpMap`, `_EmissionMap`) -- so a
/// material dropped into Unity and switched to Poiyomi picks these up with no
/// companion script and no manual texture-dragging.

#include "internal.h"

#include "castlemist/exportgltf/vrchat_maps.h"
#include "castlemist/extract/material_tint.h"
#include "castlemist/extract/shader_recipe.h"

#include <algorithm>

namespace castlemist::exportgltf {

using nlohmann::json;

namespace {

json glow_colour_json(const ModelPreview& model, int texIndex) {
    const std::array<double, 3> c = glow_colour(model, texIndex);
    return {c[0], c[1], c[2]};
}

/// The profile's baseColorRole. Empty for a baked picture (its id has the high bit, bake_model_atlas):
/// that one is the colour itself, and the layers it was made of are gone.
std::string colour_role(const ModelPreview& model, const ModelMaterialCPU& mat, const ShaderProfile& profile) {
    const bool baked = mat.diffuseTex >= 0 && mat.diffuseTex < static_cast<int>(model.textures.size()) &&
                       (model.textures[static_cast<size_t>(mat.diffuseTex)].fileId & 0x80000000u);
    return baked ? std::string() : profile.baseColorRole;
}

/// The layer a profile's base colour is (ShaderProfile::baseColorRole), or null.
const ModelMaterialCPU::ExtraTexture* colour_layer(const ModelMaterialCPU& mat, const std::string& role) {
    if (!role.empty())
        for (const auto& ex : mat.extraTextures)
            if (ex.role == role) return &ex;
    return nullptr;
}

/// The texture a glow or a multiply is baked from (-1: none).
/// With a baseColorRole the colour is that layer (on its own UV); the diffuse
/// is not colour (842652: a UV-offset map) and is never baked as glow.
struct BakeSource {
    int tex = -1;
    uint8_t uv = 0;
};
BakeSource bake_source(const ModelMaterialCPU& mat, const std::string& colourRole, bool surface) {
    if (surface) return {mat.recipe && !mat.recipe->lighting.lit ? mat.surfaceTex : -1, mat.surfaceUv};
    if (const auto* layer = colour_layer(mat, colourRole)) return {layer->texIndex, layer->uvIndex};
    return {colourRole.empty() ? mat.diffuseTex : -1, 0};
}

/// A see-through material's baked surface (extract/see_through.h) is its colour and its opacity:
/// nothing else has a say in the base colour, the blend or a generated glow.
bool has_surface(const ModelMaterialCPU& mat, const std::vector<int>& texIndices) {
    return mat.surfaceTex >= 0 && mat.surfaceTex < static_cast<int>(texIndices.size()) &&
           texIndices[static_cast<size_t>(mat.surfaceTex)] >= 0;
}

/// The PNGs a material's glTF side needs beside the model's own textures.
struct MaterialImages {
    PngBytes metalRough, multiply, glow, blended;
    uint8_t metalRoughUv = 0;
};

} // namespace

std::vector<uint8_t> metal_rough_pixels(const ModelTextureCPU& packed) {
    std::vector<uint8_t> mr = packed.rgba;
    for (size_t i = 0; i + 3 < mr.size(); i += 4) {
        const uint8_t metal = packed.rgba[i];
        const uint8_t smooth = packed.rgba[i + 1];
        mr[i] = 255;
        mr[i + 1] = static_cast<uint8_t>(255 - smooth);
        mr[i + 2] = metal;
        mr[i + 3] = 255;
    }
    return mr;
}

// The best name the game's file has for a material. Its mesh record carries one the
// artist wrote (field materialName, e.g. "MetalBladeMat" in 1768614). Many meshes leave
// it empty: then the material's file number, which is the same in every model that uses
// it. Without either, its place in this model.
std::string material_name(const ModelMaterialCPU& mat) {
    return !mat.materialName.empty() ? mat.materialName
           : mat.materialFile != 0   ? "Mat_" + std::to_string(mat.materialFile)
                                     : "Mat_" + std::to_string(mat.index);
}

MaterialShading material_shading(const ModelMaterialCPU& mat) {
    MaterialShading s;
    s.profile = &profile_for(mat, mat.renderState);
    s.blend = decode_blend(mat.renderState, mat.hasRenderState, mat.isEffect,
                           alpha_tested(*s.profile));
    if (s.profile->assumeAdditive && s.blend.preset == BlendPreset::Opaque) {
        // One / One, as Poiyomi's Additive preset draws it (shader_profiles.h).
        s.blend.preset = s.blend.nearest = BlendPreset::Additive;
        s.blend.srcRgb = s.blend.dstRgb = s.blend.srcA = s.blend.dstA = 2;
        s.blend.exact = true;
    }
    return s;
}

uint8_t doubled_alpha(uint8_t a) { return static_cast<uint8_t>(a >= 128 ? 255 : 2 * a); }

bool diffuse_alpha_blends(const ModelPreview& model, const ModelMaterialCPU& mat, const BlendInfo& blend,
                          const ShaderProfile& profile) {
    if (profile.name == "default" || !profile.baseColorRole.empty() ||
        blend.preset != BlendPreset::TransClipping || !mat.recipe || mat.diffuseTex < 0 ||
        mat.diffuseTex >= static_cast<int>(model.textures.size()))
        return false;
    const auto& r = *mat.recipe;
    if (!r.decoded || r.alpha.output != "opacity" || r.effect.depthWrite) return false;
    auto has = [](const std::vector<std::string>& v, const char* s) { return std::find(v.begin(), v.end(), s) != v.end(); };
    // The profile's opacity texture must be the one this shader reads: 1261260 reads another, on its own UV.
    const int mask = profile.opacityTexture;
    if (mask >= 0 && static_cast<size_t>(mask) < mat.textureFileIds.size() &&
        std::none_of(r.samplers.begin(), r.samplers.end(), [&](const auto& s) {
            return s.global.empty() && s.textureIndex == mask && has(s.channels[0].uses, "opacity");
        }))
        return false;
    const uint32_t diffuse = model.textures[static_cast<size_t>(mat.diffuseTex)].fileId;
    for (const auto& s : r.samplers) {
        if (!s.global.empty() || s.textureIndex < 0) continue;
        const auto idx = static_cast<size_t>(s.textureIndex);
        // By role where the model names it, else by file: the untagged paint has no roles.
        const bool isDiffuse = !s.role.empty() ? s.role == "diffuse"
                                               : diffuse != 0 && idx < mat.textureFileIds.size() &&
                                                     mat.textureFileIds[idx] == diffuse;
        if (!isDiffuse) continue;
        const auto& a = s.channels[3];
        return has(a.uses, "opacity") && has(a.curves, "sat(2a)");
    }
    return false;
}

std::vector<int> write_materials(GltfWriter& w, const ModelPreview& model, const std::vector<int>& texIndices,
                                 std::vector<std::map<std::string, std::string>>* slotSources,
                                 const ExportPngs* pngs, PngCache* cache, const std::atomic<bool>* cancel) {
    std::vector<int> out;
    out.reserve(model.materials.size());
    if (slotSources) slotSources->assign(model.materials.size(), {});

    // The generated maps' PNGs first, on all cores with a cache; else each at its turn below.
    std::vector<MaterialImages> images(model.materials.size());
    auto has_metal_rough = [&](const ModelMaterialCPU& mat) {
        return mat.metalRoughTex >= 0 && mat.metalRoughTex < static_cast<int>(texIndices.size()) &&
               texIndices[static_cast<size_t>(mat.metalRoughTex)] >= 0;
    };
    auto make_images = [&](size_t first, size_t last) {
        encode_built_images(
            cache, first, last, [&](size_t i) { return maps_bytes(model, model.materials[i]); },
            [&](size_t i, std::vector<ImageJob>& jobs) {
                const ModelMaterialCPU& mat = model.materials[i];
                MaterialImages& im = images[i];
                const MaterialShading shading = material_shading(mat);
                const bool surface = has_surface(mat, texIndices);
                const int bakeTex = bake_source(mat, colour_role(model, mat, *shading.profile), surface).tex;
                if (bakeTex >= 0 && bakeTex < static_cast<int>(model.textures.size())) {
                    const ModelTextureCPU& t = model.textures[static_cast<size_t>(bakeTex)];
                    if (!surface && multiplies(shading.blend))
                        jobs.push_back({t.width, t.height, multiply_pixels(t, shading.blend, mat.tint), &im.multiply});
                    else if (mat.isEffect)
                        jobs.push_back({t.width, t.height, effect_emissive_pixels(t), &im.glow});
                }
                if (!surface && diffuse_alpha_blends(model, mat, shading.blend, *shading.profile)) {
                    // The Unity side's BaseColor: its alpha is the game's opacity, with the opacity layer in it.
                    MaterialMaps maps = build_material_maps(model, mat, shading.blend, *shading.profile);
                    if (maps.baseColor.present)
                        jobs.push_back({maps.baseColor.tex.width, maps.baseColor.tex.height,
                                        std::move(maps.baseColor.tex.rgba), &im.blended});
                }
                if (!mat.hasRenderState || has_metal_rough(mat)) return;
                if (pngs && i < pngs->metalRough.size() && pngs->metalRough[i].ready) {
                    im.metalRough = pngs->metalRough[i].png;
                    im.metalRoughUv = pngs->metalRough[i].uv;
                    return;
                }
                const MaterialMaps maps = build_material_maps(model, mat, shading.blend, *shading.profile);
                if (!maps.packed.present) return;
                im.metalRoughUv = maps.packed.uv;
                jobs.push_back({maps.packed.tex.width, maps.packed.tex.height, metal_rough_pixels(maps.packed.tex),
                                &im.metalRough});
            },
            cancel);
    };
    if (cache) make_images(0, images.size());
    if (cancel && cancel->load()) return out;

    for (const ModelMaterialCPU& mat : model.materials) {
        const size_t matIndex = out.size();
        if (!cache) make_images(matIndex, matIndex + 1);
        const MaterialImages ready = std::move(images[matIndex]);
        // Which model map each glTF slot ends up with (research metadata only).
        std::map<std::string, std::string> from;
        auto extra = [&](const ModelMaterialCPU::ExtraTexture* ex) {
            return "extra" + std::to_string(ex - mat.extraTextures.data());
        };
        json pbr{
            {"baseColorFactor", {mat.tint[0], mat.tint[1], mat.tint[2], mat.tint[3]}},
            // Real per-material values when the MODL declared them (see
            // model_preview.cpp's `mtlness`/`specstr` decoding) -- 0.0
            // metallic is still the fallback (right for the large majority of
            // GW2 materials with no metalness constant at all).
            {"metallicFactor", mat.metallic},
            // kind 2 == water in castlemist's ModelMaterialCPU: nudge toward a
            // glossier look rather than leaving it fully matte like painted
            // stone. Only applied when the material didn't already give us a
            // real (if approximate) roughness of its own.
            {"roughnessFactor", mat.roughness >= 0.0f ? mat.roughness : (mat.kind == 2 ? 0.1 : 1.0)},
        };
        const MaterialShading shading = material_shading(mat);
        const bool surface = has_surface(mat, texIndices);
        if (surface) pbr["baseColorFactor"] = {1.0, 1.0, 1.0, 1.0};
        // A profile whose colour is another layer (842652: "parallax"; the diffuse
        // there is a UV-offset map) points baseColorTexture at that layer instead.
        const std::string colourRole = colour_role(model, mat, *shading.profile);
        const ModelMaterialCPU::ExtraTexture* colourLayer = colour_layer(mat, colourRole);
        if (surface) {
            json baseColorTex{{"index", texIndices[static_cast<size_t>(mat.surfaceTex)]}};
            if (const uint8_t set = vertex_uv_set(mat.surfaceUv)) baseColorTex["texCoord"] = set;
            pbr["baseColorTexture"] = std::move(baseColorTex);
            from["baseColor"] = "surface";
        } else if (colourLayer) {
            if (colourLayer->texIndex >= 0 &&
                colourLayer->texIndex < static_cast<int>(texIndices.size()) &&
                texIndices[static_cast<size_t>(colourLayer->texIndex)] >= 0) {
                json baseColorTex{{"index", texIndices[static_cast<size_t>(colourLayer->texIndex)]}};
                if (const uint8_t set = vertex_uv_set(colourLayer->uvIndex)) baseColorTex["texCoord"] = set;
                pbr["baseColorTexture"] = std::move(baseColorTex);
                from["baseColor"] = extra(colourLayer);
            }
        } else if (colourRole.empty() && mat.diffuseTex >= 0 &&
                   mat.diffuseTex < static_cast<int>(texIndices.size()) &&
                   texIndices[static_cast<size_t>(mat.diffuseTex)] >= 0) {
            json baseColorTex{{"index", texIndices[static_cast<size_t>(mat.diffuseTex)]}};
            // texCoord defaults to 0 in the glTF spec, so it's only worth
            // writing when this texture actually samples a different UV set
            // (see ModelMaterialCPU::diffuseUv) -- an accessor for that set
            // must exist too; write_meshes() emits it for exactly this case.
            if (const uint8_t set = vertex_uv_set(mat.diffuseUv)) baseColorTex["texCoord"] = set;
            pbr["baseColorTexture"] = std::move(baseColorTex);
            from["baseColor"] = "diffuse";
        }
        if (has_metal_rough(mat)) {
            pbr["metallicRoughnessTexture"] = {{"index", texIndices[static_cast<size_t>(mat.metalRoughTex)]}};
            from["metallicRoughness"] = "metalRough";
            pbr["metallicFactor"] = 1.0;
            pbr["roughnessFactor"] = 1.0;
        }

        const std::string name = material_name(mat);
        json material{{"name", name}, {"pbrMetallicRoughness", pbr}};

        if (mat.normalTex >= 0 && mat.normalTex < static_cast<int>(texIndices.size()) &&
            texIndices[static_cast<size_t>(mat.normalTex)] >= 0) {
            json normalTex{{"index", texIndices[static_cast<size_t>(mat.normalTex)]}};
            if (const uint8_t set = vertex_uv_set(mat.normalUv)) normalTex["texCoord"] = set;
            material["normalTexture"] = std::move(normalTex);
            from["normal"] = "normal";
        }

        // Decal/detail/mask textures the material references beyond
        // diffuse/normal (see ModelMaterialCPU::extraTextures's own doc
        // comment) -- castlemist can't reconstruct whatever blend the real
        // shader applies, so the first one is wired into occlusionTexture. A
        // repurposed slot, not real ambient occlusion, but a REAL, UV-correct
        // glTF texture reference: Blender's importer creates an actual
        // texture node for it, wired to the right UV map, instead of leaving
        // the image an unreachable orphan datablock. Anything beyond the
        // first is still embedded in the .glb regardless (write_model_textures()
        // doesn't care whether any material references a texture), just not
        // pre-wired to anything -- listed in extras below so its real
        // fileId/UV set are at least visible for manual wiring.
        auto texRef = [&](const ModelMaterialCPU::ExtraTexture& ex) -> json {
            if (ex.texIndex < 0 || ex.texIndex >= static_cast<int>(texIndices.size()) ||
                texIndices[static_cast<size_t>(ex.texIndex)] < 0)
                return json();
            json ref{{"index", texIndices[static_cast<size_t>(ex.texIndex)]}};
            if (const uint8_t set = vertex_uv_set(ex.uvIndex)) ref["texCoord"] = set;
            return ref;
        };
        // GW2 draws a material's glow as its "glow" texture (a tiling colour
        // pattern, e.g. the Forged Dagger's fire) times its "glowmask" (where
        // that shows). glTF has one emissive texture, so the mask is the map
        // and the glow's average colour its factor; a glow alone is the map.
        // The occlusion slot below takes the first other layer.
        const ModelMaterialCPU::ExtraTexture* glowLayer = nullptr;
        const ModelMaterialCPU::ExtraTexture* glowMask = nullptr;
        for (const auto& ex : mat.extraTextures) {
            if (ex.role == "glow" && !glowLayer) glowLayer = &ex;
            if (ex.role == "glowmask" && !glowMask) glowMask = &ex;
        }
        const ModelMaterialCPU::ExtraTexture* occLayer = nullptr;
        for (const auto& ex : mat.extraTextures)
            if (ex.role.rfind("glow", 0) != 0) { occLayer = &ex; break; }
        if (occLayer) {
            const auto& ex0 = *occLayer;
            if (ex0.texIndex >= 0 && ex0.texIndex < static_cast<int>(texIndices.size()) &&
                texIndices[static_cast<size_t>(ex0.texIndex)] >= 0) {
                json occTex{{"index", texIndices[static_cast<size_t>(ex0.texIndex)]}};
                if (const uint8_t set = vertex_uv_set(ex0.uvIndex)) occTex["texCoord"] = set;
                material["occlusionTexture"] = std::move(occTex);
                from["occlusion"] = extra(occLayer);
            }
        }

        // The decoded blend and the shader profile decide, not the texture: a
        // dark shine map reads as holes to ModelTextureCPU::hasCutout, and
        // only clipping shaders discard (spec section 1). Without a game
        // shader (character pieces, map props, baked atlases) the diffuse
        // alpha is real coverage -- hair cards, foliage -- so hasCutout still
        // clips there, as it did before the profiles.
        GltfAlphaMode alphaMode = gltf_alpha_mode(shading.blend);
        const bool hasCutout = mat.diffuseTex >= 0 &&
                               mat.diffuseTex < static_cast<int>(model.textures.size()) &&
                               model.textures[static_cast<size_t>(mat.diffuseTex)].hasCutout;
        if (!mat.hasRenderState)  // the previous order exactly: cutout first, then effect
            alphaMode = hasCutout     ? GltfAlphaMode::Mask
                        : mat.isEffect ? GltfAlphaMode::Blend
                                       : GltfAlphaMode::Opaque;
        // A faded material needs a real blend: MASK would cut it away or show it whole, and
        // OPAQUE ignores the alpha. Fades only: a solid `watcol` material stays as it is.
        if (mat.tint[3] < 1.0f && (mat.isEffect || !mat.hasRenderState) && mat.namedConstantVectors.size() == 1 &&
            castlemist::extract::is_fade_constant(mat.namedConstantVectors[0].first))
            alphaMode = GltfAlphaMode::Blend;
        if (surface || mat.paintsNothing) alphaMode = GltfAlphaMode::Blend;
        if (ready.blended && !ready.blended->empty()) {   // paint: the game's opacity, not a cut
            // fileId 0: generated per material, never shared.
            json ref{{"index", w.add_or_reuse_texture(0, *ready.blended, name + "_opacity")}};
            if (const uint8_t set = vertex_uv_set(mat.diffuseUv)) ref["texCoord"] = set;
            material["pbrMetallicRoughness"]["baseColorTexture"] = std::move(ref);
            from["baseColor"] = "generated";
            alphaMode = GltfAlphaMode::Blend;
        }
        switch (alphaMode) {
            case GltfAlphaMode::Opaque: material["alphaMode"] = "OPAQUE"; break;
            case GltfAlphaMode::Mask:
                material["alphaMode"] = "MASK";
                material["alphaCutoff"] = kAlphaCutoff;
                break;
            case GltfAlphaMode::Blend: material["alphaMode"] = "BLEND"; break;
        }
        material["doubleSided"] = mat.isEffect || (surface && !mat.overlay); // effect quads (foliage/particle-like) are commonly single-sided planes

        // Additive/glow effect materials get a real emissive texture baked
        // from the diffuse texture's own bright regions -- see
        // effect_emissive_pixels()'s comment for why this (not a
        // Blender node script) is what actually survives into Poiyomi.
        // Of a surface, only where its shader has no lighting (a hologram, a flame): gauze does not glow.
        const auto [bakeTex, bakeUv] = bake_source(mat, colourRole, surface);
        const bool hasBakeTex = bakeTex >= 0 && bakeTex < static_cast<int>(model.textures.size());
        // A multiply only darkens what is behind it: a base colour of its own, and no glow.
        const bool multiply = !surface && multiplies(shading.blend);
        if (multiply && hasBakeTex) {
            const int card = add_multiply_texture(w, model.textures[static_cast<size_t>(bakeTex)], shading.blend,
                                                  mat.tint, *ready.multiply);
            if (card >= 0) {
                json ref{{"index", card}};
                if (const uint8_t set = vertex_uv_set(bakeUv)) ref["texCoord"] = set;
                material["pbrMetallicRoughness"]["baseColorTexture"] = std::move(ref);
                material["pbrMetallicRoughness"]["baseColorFactor"] = {1.0, 1.0, 1.0, 1.0};
                from["baseColor"] = "generated";
            }
        }
        if (mat.isEffect && !multiply && hasBakeTex) {
            int emissiveTexIdx = add_effect_emissive_texture(w, model.textures[static_cast<size_t>(bakeTex)], *ready.glow);
            if (emissiveTexIdx >= 0) {
                json ref{{"index", emissiveTexIdx}};
                if (const uint8_t set = vertex_uv_set(bakeUv)) ref["texCoord"] = set;
                material["emissiveTexture"] = std::move(ref);
                material["emissiveFactor"] = {1.0, 1.0, 1.0};
                from["emissive"] = "generated";
            }
        }

        json maskRef = glowMask ? texRef(*glowMask) : json();
        if (multiply) {
            // no glow
        } else if (!maskRef.is_null()) {
            material["emissiveTexture"] = std::move(maskRef);
            from["emissive"] = extra(glowMask);
            material["emissiveFactor"] = glowLayer ? glow_colour_json(model, glowLayer->texIndex) : json{1.0, 1.0, 1.0};
        } else if (glowLayer) {
            json ref = texRef(*glowLayer);
            if (!ref.is_null()) {
                material["emissiveTexture"] = std::move(ref);
                material["emissiveFactor"] = {1.0, 1.0, 1.0};
                from["emissive"] = extra(glowLayer);
            }
        }

        // A baked glow (e.g. a sylvari's pattern glow) rides on its own texture.
        if (!multiply && mat.emissiveTex >= 0 && mat.emissiveTex < static_cast<int>(texIndices.size()) &&
            texIndices[static_cast<size_t>(mat.emissiveTex)] >= 0) {
            material["emissiveTexture"] = {{"index", texIndices[static_cast<size_t>(mat.emissiveTex)]}};
            material["emissiveFactor"] = {1.0, 1.0, 1.0};
            from["emissive"] = "emissive";
        }

        // The Poiyomi packed map (R metal, G smooth) as glTF's metallicRoughness
        // (B metal, G roughness = 1 - smooth). A ready-made metalRoughTex wins.
        // Only for game-shader materials: without one (character pieces, map
        // props, baked atlases) the diffuse alpha is coverage, not shine.
        // Added after the emissive bake so earlier image indices stay put.
        if (ready.metalRough && !ready.metalRough->empty()) {
            // fileId 0: generated per material, never shared.
            json ref{{"index", w.add_or_reuse_texture(0, *ready.metalRough, name + "_metalRough")}};
            if (const uint8_t set = vertex_uv_set(ready.metalRoughUv)) ref["texCoord"] = set;
            material["pbrMetallicRoughness"]["metallicRoughnessTexture"] = std::move(ref);
            from["metallicRoughness"] = "generated";
            material["pbrMetallicRoughness"]["metallicFactor"] = 1.0;
            material["pbrMetallicRoughness"]["roughnessFactor"] = 1.0;
        }

        // Every named MODL material constant this codebase doesn't already
        // map to a real glTF property (glow, sss, scroll speed, the raw
        // specpwr/specstr behind the roughness approximation above, ...),
        // preserved as custom properties rather than silently dropped. Shows
        // up in Blender's Object/Material "Custom Properties" panel.
        json extras = json::object();
        for (const auto& [name, value] : mat.namedConstants) extras["gw2_" + name] = value;
        for (size_t i = 0; i < mat.extraTextures.size(); ++i) {
            const auto& ex = mat.extraTextures[i];
            extras["gw2_extraTex" + std::to_string(i) + "_fileId"] = ex.fileId;
            extras["gw2_extraTex" + std::to_string(i) + "_uvIndex"] = ex.uvIndex;
            if (!ex.role.empty()) extras["gw2_extraTex" + std::to_string(i) + "_role"] = ex.role;
        }
        if (!extras.empty()) material["extras"] = std::move(extras);

        if (slotSources) (*slotSources)[out.size()] = std::move(from);
        out.push_back(w.add_material(std::move(material)));
    }
    return out;
}

} // namespace castlemist::exportgltf
