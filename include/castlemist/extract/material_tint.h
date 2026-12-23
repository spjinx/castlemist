/// @file
/// @brief What a material's one constant makes of its flat colour (ModelMaterialCPU::tint, which
///        a glTF writes as `baseColorFactor`).

#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"

#include <algorithm>
#include <array>
#include <string>

namespace castlemist::extract {

/// @brief Whether a constant of this name fades the material: the shader multiplies by its x.
///        Read in AMAT 23497 and 19116 (`diffade`), 185120 and 54544 (`fadedif`), 958072 and
///        1761637 (`opacity`), 2351649 (`firefad`).
inline bool is_fade_constant(const std::string& name) {
    return name == "diffade" || name == "fadedif" || name == "opacity" || name == "firefad";
}

/// @brief The pixel shader's uniform @p name in a recipe that was read, or null. Whether the
///        recipe calls it bound does not matter: it lists `fadedif` as kind "fade", unbound.
inline const RecipeUniform* pixel_uniform(const ShaderRecipe* r, const std::string& name) {
    if (!r || !r->decoded) return nullptr;
    for (const RecipeUniform& u : r->uniforms)
        if (u.stage == 1 && u.name == name) return &u;
    return nullptr;
}
inline bool uniform_feeds(const RecipeUniform& u, const char* what) {
    return std::find(u.feeds.begin(), u.feeds.end(), what) != u.feeds.end();
}

/// @brief The flat colour of a material whose one constant is @p name = @p v. White, alpha 1,
///        where the constant is neither a colour nor a fade.
///
/// - A colour (is_tint_constant): its RGB. Alpha 1, but for `watcol`, whose shader (AMAT 54122)
///   reads the fourth value as opacity, and for a `ghotint` of four zeros: such a ghost has no
///   colour at all until a clip gives it one (2854891).
/// - A fade: alpha = x. Where the shader was read: only if it uses the constant; a solid
///   material keeps alpha 1; and a `fadedif` or `diffade` which multiplies the colour alone
///   (AMAT 54544) multiplies the RGB. At 0 that one's alpha is 0 too: a viewer that does not
///   know its subtractive blend would draw black.
/// @param isEffect  The material is drawn blended.
inline std::array<float, 4> lone_constant_tint(const std::string& name, const float v[4], const ShaderRecipe* recipe,
                                               bool isEffect) {
    std::array<float, 4> t{1, 1, 1, 1};
    const auto unit = [](float x) { return x >= 0 && x <= 1; };
    if (is_tint_constant(name)) {
        if (!unit(v[0]) || !unit(v[1]) || !unit(v[2])) return t;
        std::copy_n(v, 3, t.begin());
        if (name == "watcol" && unit(v[3])) t[3] = v[3];
        if (name == "ghotint" && v[0] == 0 && v[1] == 0 && v[2] == 0 && v[3] == 0) t[3] = 0;
        return t;
    }
    if (!is_fade_constant(name) || !(v[0] == v[0])) return t;
    const float x = std::clamp(v[0], 0.0f, 1.0f);
    if (recipe && recipe->decoded) {
        const RecipeUniform* u = pixel_uniform(recipe, name);
        if (!u || !isEffect) return t;
        if (name != "opacity" && !uniform_feeds(*u, "opacity")) {
            for (int k = 0; k < 3; ++k) t[k] = x;
            t[3] = x == 0 ? 0.0f : 1.0f;
            return t;
        }
    }
    t[3] = x;
    return t;
}

}  // namespace castlemist::extract
