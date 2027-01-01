/// @file
/// @brief How the Direct3D 11 view's effect pass takes a blended material's alpha. No device here.

#pragma once

#include "castlemist/extract/material_tint.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::render {

/// The bgfx source colour factor of @p m's blend (2 = One, 5 = SrcAlpha); 0 with no render state.
inline int blend_source(const ModelMaterialCPU& m) { return m.hasRenderState ? int((m.renderState >> 12) & 0xf) : 0; }

/// The shader names no diffuse, and reads green but neither red nor alpha of the texture in slot 0.
inline bool first_texture_is_a_green_shape(const castlemist::extract::ShaderRecipe& r) {
    const castlemist::extract::RecipeSampler* first = nullptr;
    for (const castlemist::extract::RecipeSampler& s : r.samplers) {
        if (s.role == "diffuse") return false;
        if (s.slot == 0) first = &s;
    }
    return first && !first->channels[1].uses.empty() && first->channels[0].uses.empty() && first->channels[3].uses.empty();
}

/// The AMAT of holographic armor trims.
inline constexpr uint32_t kHolographicTrims = 1709900;

/// The effect pass's alpha rule for @p m, as the pixel shader's uIsEffect (shaders.h, kModel):
///  1  the old guess: alpha = max(brightness, diffuse alpha), colour as it is;
///  2  the material's own shader takes its opacity from the diffuse alpha and writes the colour
///     as it is: alpha = diffuse alpha;
///  3  the same, and the shader writes colour x alpha (a One source blend): so does the pass;
///  4, 5  as 2 and 3 for a shader with no lighting in it: the texture's colour as it is, not
///     lit and not brightened;
///  6  the shader has no diffuse: its first texture is a shape read by its green alone, and the
///     colour is colorl to colorh (the fire AMAT 2351649, 2752518's cloth): alpha = green,
///     colour = the tint x alpha. Rule 1 drew the shape map itself, black and solid.
/// 2 to 6 only where the shader was read (ModelMaterialCPU::recipe). The warclaw 3376226's
/// flames (AMAT 2329258) are 5: their texture is white where its alpha is 0, and rule 1 drew
/// that white solid.
/// kHolographicTrims are 4: no light in their shader, and their opacity is not the diffuse's, so
/// rule 1 lit and brightened them: gold came out nearly white.
inline float effect_alpha_mode(const ModelMaterialCPU& m) {
    if (m.materialFile == kHolographicTrims) return 4.0f;
    if (!m.recipe || !m.recipe->decoded) return 1.0f;
    const castlemist::extract::RecipeAlpha& a = m.recipe->alpha;
    if (a.diffuseAlpha == "unknown" && blend_source(m) == 2 && first_texture_is_a_green_shape(*m.recipe)) return 6.0f;
    if (a.diffuseAlpha != "opacity" && a.diffuseAlpha != "opacityAndGlow") return 1.0f;
    const float unlit = m.recipe->lighting.lit ? 0.0f : 2.0f;
    if (a.output == "premultiplied") return 3.0f + unlit;
    if (a.output == "opacity") return 2.0f + unlit;
    return 1.0f;
}

/// @p m has a baked see-through surface (extract/see_through.h): colour, with its opacity as alpha.
inline bool has_surface(const ModelMaterialCPU& m, const std::vector<ModelTextureCPU>& textures) {
    return m.surfaceTex >= 0 && size_t(m.surfaceTex) < textures.size() && !textures[size_t(m.surfaceTex)].rgba.empty();
}

/// The pixel shader's rule for that surface: 7 lit and nothing else, 4 as it is (a shader with no
/// light in it); 8 and 5 the same times the alpha, where the blend's source factor is One.
inline float surface_mode(const ModelMaterialCPU& m) {
    const bool lit = m.recipe && m.recipe->lighting.lit;
    return (lit ? 7.0f : 4.0f) + (blend_source(m) == 2 ? 1.0f : 0.0f);
}

/// AMAT 45571's pixel shader (ShaderRecipe::psNormHash): the energy planes of the haunted door
/// 499261. rgb = d.r x sat(collow x sat(1 - d) + colhi x d), d = texmult x ramp - diffuse.
inline constexpr uint64_t kGateShader = 0x0a9bc7b2399c8c61ull;

/// The normalized hash of AMAT 221571's pixel shader (the blades of Sunrise, Twilight and Eternity): all it shows is a
/// cube texture of its own, as through a window; its "diffuse" only bends the look a little.
inline constexpr uint64_t kCubeWindowShader = 0xeab013a853d6e6ddull;

/// Solid materials with a second picture over the diffuse, which is often black below it, by the normalized hash of
/// their pixel shader. Read off each shader, line for line (docs/research/gw2-proofs-materials.md):
/// - kGlowShader (AMAT 511755): + 2 x glow x glofade.x.
/// - kMaskedGlowShader (561567): the same x glowmask.
/// - kDecalGlowShader (56852): the decal where its alpha is low, and there + 2 x decal x glowcol.
/// - kDecalShader (24474): the decal by sat(2 x its alpha).
/// - kMaskedDecalShader (1601802): the decal x 2 x mod where the green of the mask is low.
inline constexpr uint64_t kGlowShader = 0xb8b5858405674dbdull, kMaskedGlowShader = 0x4fa848887f0cd5b0ull,
                          kDecalGlowShader = 0x0d68f59aa67bc7f0ull, kDecalShader = 0x93a420e04b77ee3eull,
                          kMaskedDecalShader = 0xc22e2605bb1f7010ull;

/// Constants a clip sets now, over the file's own (update_clip_materials).
using LiveConstants = std::vector<std::pair<std::string, std::array<float, 4>>>;

/// A named constant of @p m: the clip's value, else the file's (namedConstantVectors), else null.
inline const std::array<float, 4>* material_constant(const ModelMaterialCPU& m, const char* name,
                                                     const LiveConstants* now = nullptr) {
    if (now)
        for (const auto& c : *now)
            if (c.first == name) return &c.second;
    for (const auto& c : m.namedConstantVectors)
        if (c.first == name) return &c.second;
    return nullptr;
}

/// What the material's fades and its `color` multiply the effect pass's colour and alpha by.
struct EffectFade { float rgb[3] = {1, 1, 1}, alpha = 1; };

/// The fades (extract::is_fade_constant) and `color` of a blended material whose shader was read
/// and uses them. One that feeds the opacity multiplies the alpha; one that feeds the colour
/// alone multiplies the colour (AMAT 54544: subtractive, colour x fadedif.x).
///
/// One that feeds both multiplies the colour too where the blend's source factor is One and the
/// rule does not write colour x alpha itself: there the alpha does not dim what is added. Read
/// in AMAT 19116: rgba = ramp x diffade.x x diffuse. The ring of 347780 (AMAT 23497) sets
/// diffade 0.0158 and is all but unseen; the warclaw's flames set 0.2.
///
/// `color` (AMAT 2591868, 2592265's outerbubble): rgb x color.rgb, and all of it x color.a. It
/// is (0,0,0,1) there, and the subtractive hull draws nothing.
inline EffectFade effect_fade(const ModelMaterialCPU& m, const LiveConstants* now = nullptr) {
    EffectFade f;
    if (!m.isEffect || !m.recipe || !m.recipe->decoded) return f;
    const float rule = effect_alpha_mode(m);
    const bool passMultiplies = rule == 3.0f || rule == 5.0f || rule == 6.0f;
    const int src = blend_source(m);
    const auto amount = [](float v) { return v == v ? std::clamp(v, 0.0f, 8.0f) : 1.0f; };
    const auto apply = [&](const castlemist::extract::RecipeUniform& u, float x) {
        const bool opacity = castlemist::extract::uniform_feeds(u, "opacity");
        const bool colour = castlemist::extract::uniform_feeds(u, "emission") || castlemist::extract::uniform_feeds(u, "lit");
        if (opacity) f.alpha *= x;
        // A multiply blend (source DstColor) is left alone: black is not "nothing" there.
        if (colour && ((opacity && src == 2 && !passMultiplies) || (!opacity && (src == 2 || src == 5))))
            for (float& c : f.rgb) c *= x;
    };
    for (const castlemist::extract::RecipeUniform& u : m.recipe->uniforms) {
        if (u.stage != 1) continue;
        const bool isColour = u.name == "color";
        if (!isColour && !castlemist::extract::is_fade_constant(u.name)) continue;
        const auto* c = material_constant(m, u.name.c_str(), now);
        if (!c) continue;
        if (!isColour) {
            apply(u, amount((*c)[0]));
            continue;
        }
        if (!castlemist::extract::uniform_feeds(u, "emission")) continue;
        for (int k = 0; k < 3; ++k) f.rgb[k] *= amount((*c)[size_t(k)]);
        if (u.components.find('w') != std::string::npos && castlemist::extract::uniform_feeds(u, "opacity")) apply(u, amount((*c)[3]));
    }
    return f;
}

/// The material draws nothing in the game: no effect of its shader file writes colour
/// (ModelMaterialCPU::paintsNothing), or no render state came back for it and its one say is
/// `opacity` 0. The aquarium shield 1601555's "AmatShaderInvis" hull, which the plain pass drew
/// as a black blob.
///
/// Also a blended material that only bends the picture behind it and has no diffuse of its own
/// (the haunted door 499261's distortion plane, AMAT 47396): heat haze as a mesh. Only the glass
/// pass can draw it; without one Full drew it white. Solid see-through materials (glass) are not
/// this: they keep their surface.
inline bool material_draws_nothing(const ModelMaterialCPU& m, const LiveConstants* now = nullptr) {
    if (m.isEffect && m.sceneDistortion && m.diffuseTex < 0) return true;
    if (m.hasRenderState) return false;
    if (m.paintsNothing) return true;
    const auto* c = material_constant(m, "opacity", now);
    return c && (*c)[0] == 0.0f;
}

/// Halfway between two colours a shader mixes by a value this preview does not compute: a
/// preview choice. Without it the material drew its white texture.
inline void halfway_tint(const std::array<float, 4>& a, const std::array<float, 4>& b, float tint[4]) {
    for (size_t k = 0; k < 3; ++k) {
        const float v = 0.5f * (a[k] + b[k]);
        tint[k] = v == v ? std::clamp(v, 0.0f, 1.0f) : 1.0f;
    }
}

/// How Full draws a material now: the tint its shader multiplies by, or not at all.
/// @c gateBlack: it is `colhi` and `collow` that hide it, which hides glass too.
struct EffectLook { float tint[4] = {1, 1, 1, 1}; bool hidden = false, gateBlack = false; };

/// @p m's look with the constants a clip sets (@p now), or at rest.
///
/// - The base is ModelMaterialCPU::tint, but a lone fade in it is taken out: effect_fade has it.
/// - `colhi` and `collow` (AMAT 45571, the haunted door 499261's energy planes): rgb =
///   x.r x sat(colhi x (1 - x) + collow x x). Both black: nothing is drawn until a clip sets
///   them. Open: halfway between the two, unless its shader is known (kGateShader).
/// - Rule 6: halfway between `colorl` and `colorh`.
inline EffectLook effect_look(const ModelMaterialCPU& m, const LiveConstants* now = nullptr) {
    EffectLook l;
    l.hidden = material_draws_nothing(m, now);
    std::copy_n(m.tint, 4, l.tint);
    if (!m.isEffect) return l;
    if (m.namedConstantVectors.size() == 1) {
        const std::string& name = m.namedConstantVectors[0].first;
        const bool decoded = m.recipe && m.recipe->decoded;
        if (decoded && castlemist::extract::is_fade_constant(name)) {
            std::fill_n(l.tint, 4, 1.0f);
        } else if (now) {
            const auto t = castlemist::extract::lone_constant_tint(name, material_constant(m, name.c_str(), now)->data(),
                                                                   m.recipe.get(), true);
            std::copy_n(t.data(), 4, l.tint);
        }
    }
    const auto *hi = material_constant(m, "colhi", now), *lo = material_constant(m, "collow", now);
    if (hi && lo) {
        halfway_tint(*hi, *lo, l.tint);
        l.gateBlack = true;
        for (size_t k = 0; k < 3; ++k) l.gateBlack = l.gateBlack && !((*hi)[k] > 0.0f) && !((*lo)[k] > 0.0f);
        l.hidden = l.hidden || l.gateBlack;
    }
    if (effect_alpha_mode(m) == 6.0f) {
        const auto *h = material_constant(m, "colorh", now), *w = material_constant(m, "colorl", now);
        if (h && w) halfway_tint(*h, *w, l.tint);
    }
    const EffectFade f = effect_fade(m, now);
    for (int k = 0; k < 3; ++k) l.tint[k] *= f.rgb[k];
    l.tint[3] *= f.alpha;
    return l;
}

/// The texture a solid material's base colour comes from: its diffuse, or its specular map
/// where the diffuse is black all over. The game lights such a surface by specular and
/// reflection alone (the warclaw 3376226's crystal, AMAT 2329259: diffuse 2202298 is black);
/// a preview with neither would draw it black. A preview choice, not the game's maths.
/// @return an index into ModelPreview::textures, or -1.
inline int material_base_texture(const ModelMaterialCPU& m, const std::vector<ModelTextureCPU>& textures) {
    const int n = static_cast<int>(textures.size());
    if (m.diffuseTex < 0 || m.diffuseTex >= n) return -1;
    if (m.isEffect) return m.diffuseTex;
    int spec = -1;
    for (const auto& x : m.extraTextures)
        if (x.role == "specular" && x.texIndex >= 0 && x.texIndex < n && !textures[size_t(x.texIndex)].rgba.empty()) spec = x.texIndex;
    if (spec < 0) return m.diffuseTex;
    const std::vector<uint8_t>& px = textures[size_t(m.diffuseTex)].rgba;
    if (px.empty()) return m.diffuseTex;
    for (size_t i = 0; i + 3 < px.size(); i += 4)
        if (px[i] > 8 || px[i + 1] > 8 || px[i + 2] > 8) return m.diffuseTex;
    return spec;
}

/// Whether the diffuse's alpha is holes in our own shading. The pixels alone cannot say: a dark shine map looks like
/// holes too (the wolf statue 74146: AMAT 73205 reads the alpha as shine, and all but dots of it were cut away). So
/// where the game's shader is known, it decides; without one (armor pieces, baked atlases) the pixels do.
inline bool diffuse_has_holes(const ModelMaterialCPU& m, const ModelTextureCPU& diffuse) {
    return diffuse.hasCutout && !m.neverCut && (!m.hasRenderState || m.shaderDiscards);
}

}  // namespace castlemist::render
