/// @file
/// @brief A decal's colour, opacity and blend from its material's shader (decal_look.h).

#include "castlemist/world/decal_look.h"

#include "castlemist/extract/shader_recipe.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/decal_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>

namespace castlemist::world {
namespace {

using castlemist::extract::RecipeChannelUse;
using castlemist::extract::RecipeSampler;
using castlemist::extract::ShaderRecipe;

bool has(const std::vector<std::string>& v, const char* s) { return std::find(v.begin(), v.end(), s) != v.end(); }

/// Its red, green and blue are a colour in the output, not a normal or a distortion (2a - 1).
bool is_colour(const RecipeSampler& s) {
    for (int k = 0; k < 3; ++k) {
        const RecipeChannelUse& c = s.channels[k];
        if (!(has(c.uses, "lit") || has(c.uses, "emission")) || has(c.uses, "uvOffset") || !c.curves.empty()) return false;
    }
    return true;
}

bool is_lit(const RecipeSampler& s) { return has(s.channels[0].uses, "lit"); }

/// The source and destination factor of a bgfx state word (BGFX_STATE_BLEND_*, colour).
int blend_pair(uint64_t state) { return static_cast<int>((state >> 12) & 0xff); }

const std::array<float, 4>* constant(const MapDecal& d, const std::string& name) {
    for (const auto& [token, v] : d.constants)
        if (castlemist::model::decodeToken23(token) == name) return &v;
    return nullptr;
}

/// The game hands the motion to the material, which moves only the pictures its vertex shader has a TexTransform for.
DecalMotion motion_of(const MapDecal& d, const RecipeSampler& colour, const RecipeSampler* mask) {
    DecalMotion m;
    if (!(d.flags & kDecalMoves)) return m;
    float sum = d.animRotation;
    for (int k = 0; k < 2; ++k) sum += d.animTranslation[k] + d.animScaleRangeX[k] + d.animScaleRangeY[k] + d.animScaleSpeed[k];
    if (!std::isfinite(sum)) return m;
    m.colour = !colour.uvTransforms.empty();
    m.mask = mask && !mask->uvTransforms.empty();
    if (!m.any()) return m;
    std::copy_n(d.animTranslation, 2, m.slide);
    std::copy_n(d.animScaleRangeX, 2, m.sizeU);
    std::copy_n(d.animScaleRangeY, 2, m.sizeV);
    std::copy_n(d.animScaleSpeed, 2, m.sizeSpeed);
    m.turn = d.animRotation;
    return m;
}

DecalLook no(std::string why) {
    DecalLook l;
    l.why = std::move(why);
    return l;
}

} // namespace

void DecalMotion::at(double seconds, float m[6]) const {
    const auto size = [seconds](const float range[2], float speed) {
        const double far = std::fabs(static_cast<double>(range[1]) - range[0]);
        return far > 0 ? std::sin(speed / far * seconds) * far + range[1] : 1.0;
    };
    const double su = size(sizeU, sizeSpeed[0]), sv = size(sizeV, sizeSpeed[1]), c = std::cos(turn * seconds), s = std::sin(turn * seconds);
    const double to[2] = {std::fmod(slide[0] * seconds, 1.0), std::fmod(slide[1] * seconds, 1.0)};
    m[0] = static_cast<float>(su * c);
    m[1] = static_cast<float>(-sv * s);
    m[2] = static_cast<float>(to[0] + 0.5 - (su * c - sv * s) * 0.5);
    m[3] = static_cast<float>(su * s);
    m[4] = static_cast<float>(sv * c);
    m[5] = static_cast<float>(to[1] + 0.5 - (su * s + sv * c) * 0.5);
}

DecalLook decal_look(const MapDecal& d, const ShaderRecipe& r, uint64_t renderState, uint8_t sortOrder) {
    if (!r.decoded) return no("the shader could not be read");
    DecalLook l;
    l.sortOrder = sortOrder;
    const auto texture = [&](const RecipeSampler& s) {
        return s.textureIndex >= 0 && static_cast<size_t>(s.textureIndex) < d.textures.size() ? d.textures[s.textureIndex] : 0u;
    };
    const auto uv_set = [](const RecipeSampler& s) { return static_cast<uint8_t>(s.uvSets.size() == 1 ? s.uvSets[0] : 0xff); };
    // bgfx: 2 one, 3 source colour, 5 source alpha, 6 one minus it, 9 destination colour.
    switch (blend_pair(renderState)) {
    case 0x00: l.blend = DecalBlend::Cut; break;
    case 0x65: l.blend = DecalBlend::Alpha; break;
    case 0x25: l.blend = DecalBlend::Additive; break;
    case 0x39: l.blend = DecalBlend::Relief; break;
    default: return no("a blend this does not know");
    }
    const RecipeSampler *colour = nullptr, *mask = nullptr;
    size_t own = 0;
    for (const RecipeSampler& s : r.samplers) {
        if (!s.global.empty()) continue;
        ++own;
        if (l.blend == DecalBlend::Relief) {
            if (!colour && has(s.channels[0].curves, "2a-1") && has(s.channels[1].curves, "2a-1")) colour = &s;
            continue;
        }
        // The lowest lit colour wins; one that is only added (a glow) serves when nothing is lit.
        if (is_colour(s) && (!colour || (is_lit(s) && !is_lit(*colour)))) colour = &s;
        else if (!mask && has(s.channels[0].uses, "opacity")) mask = &s;
    }
    if (!colour) return no("no texture of it is a plain colour");
    if (l.blend == DecalBlend::Relief && own != 1) return no("relief with more than its normal map");
    l.colour = texture(*colour);
    l.colourUv = uv_set(*colour);
    if (!l.colour) return no("its colour texture is not in the decal");
    if (l.colourUv > 2) return no("its colour's UV set is not known");
    if (mask) {
        l.mask = texture(*mask);
        l.maskUv = uv_set(*mask);
        if (!l.mask) return no("its mask texture is not in the decal");
        if (l.maskUv > 2) return no("its mask's UV set is not known");
    }
    l.lit = is_lit(*colour);
    l.motion = motion_of(d, *colour, mask);
    const RecipeChannelUse& a = colour->channels[3];
    if (l.blend != DecalBlend::Relief && (has(a.uses, "opacity") || (l.blend == DecalBlend::Cut && has(a.uses, "discard"))))
        l.alpha = has(a.curves, "sat(2a)") ? DecalAlpha::Twice : DecalAlpha::Raw;
    for (const auto& u : r.uniforms) {
        if (u.stage != 1) continue;
        const std::array<float, 4>* v = constant(d, u.name);
        if (!v || !std::isfinite((*v)[0])) continue;
        if (has(u.feeds, "opacity") || (l.blend == DecalBlend::Cut && has(u.feeds, "discard"))) {
            if (u.name == "stepfad") {
                l.alpha = DecalAlpha::Step;
                l.step = (*v)[0];
            } else {
                l.fade *= std::clamp((*v)[0], 0.0f, 1.0f);
            }
        } else if ((u.name == "modxcol" || u.name == "tinter") && has(u.feeds, "lit")) {
            for (int k = 0; k < 3; ++k) l.tint[k] = std::isfinite((*v)[k]) ? std::clamp(2 * (*v)[k], 0.0f, 2.0f) : 1.0f;
        }
    }
    l.ok = true;
    return l;
}

std::vector<DecalLook> read_decal_looks(Gw2Dat& dat, const nlohmann::json& tpl, const std::vector<MapDecal>& decals) {
    struct Material {
        std::shared_ptr<const ShaderRecipe> recipe;
        uint64_t state = 0;
        uint8_t sortOrder = 0;
        std::string why;
    };
    std::map<uint32_t, Material> materials;
    std::vector<DecalLook> out;
    out.reserve(decals.size());
    for (const MapDecal& d : decals) {
        auto [it, added] = materials.try_emplace(d.material);
        Material& m = it->second;
        if (added) {
            try {
                const auto bytes = d.material ? read_file_bytes(dat, d.material) : std::nullopt;
                if (!bytes) throw std::runtime_error("its material is not in the archive");
                castlemist::model::Extractor ex(*bytes, tpl);
                const auto set = ex.extractAmat(0);
                const bool trans = set.hasTrans;
                m.state = trans ? set.transRenderState : set.renderState;
                m.recipe = castlemist::extract::build_shader_recipe(
                    set, trans ? set.transVsIndex : set.vsIndex, trans ? set.transPsIndex : set.psIndex, {}, {}, m.state,
                    trans ? set.transPassFlags : set.passFlags, trans);
                m.sortOrder = ex.extractAmatHeader().sortOrder;
            } catch (const DatIoError&) {
                throw;
            } catch (const std::exception& e) {
                m.recipe.reset();
                m.why = e.what();
            }
        }
        out.push_back(m.recipe ? decal_look(d, *m.recipe, m.state, m.sortOrder) : no(m.why));
    }
    return out;
}

} // namespace castlemist::world
