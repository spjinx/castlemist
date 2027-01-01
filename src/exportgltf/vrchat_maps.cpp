/// @file
/// @brief build_material_maps: GW2 material layers -> Poiyomi maps (BaseColor,
///        Normal, Packed, emission, distortion, decal, raw extras), per shader profile.

#include "internal.h"

#include "castlemist/exportgltf/vrchat_maps.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::exportgltf {

namespace {

/// Unity wants OpenGL-style (Y+) normal maps; the atlas bake already flips GW2's
/// green and was checked in Blender. Spec "Open questions": one switch.
const bool kFlipNormalGreen = true;

using Rgba = std::array<uint8_t, 4>;

std::string channel_name(Channel c) {
    static const char* const kNames[] = {"R", "G", "B", "A"};
    return kNames[static_cast<int>(c)];
}

std::array<float, 3> rgb(const std::array<float, 4>& v) { return {v[0], v[1], v[2]}; }

/// A tint constant read as its .x only: grey (x, x, x). The prop-metalmask lit core reads
/// envcr.x as a scalar (gw2-material-channels.md: lerp(envcr.x, 0.6*albedo+0.2, ...)), and a
/// constant stored as (x, 0, 0) is a scalar too; as RGB it made the reflections red (envcr
/// (0.5, 0, 0) on the Mists vault's 3576632).
std::array<float, 3> grey(const std::array<float, 4>& v) { return {v[0], v[0], v[0]}; }

/// A source texture as the builder sees it. A 4x4 uniform texture is a
/// placeholder (13368 white, 529633 flat normal, ...): it stands for its
/// colour and is never written as a map.
struct Layer {
    const ModelTextureCPU* tex = nullptr;
    uint8_t uv = 0;
    uint32_t fileId = 0;
    std::string role;
    bool placeholder = false;
    Rgba constant{};

    bool usable() const { return tex != nullptr; }
    bool real() const { return tex != nullptr && !placeholder; }

    /// Channel `c` at (x, y) of a `w` x `h` output, nearest-sampled.
    uint8_t at(int x, int y, int w, int h, int c) const {
        if (placeholder) return constant[static_cast<size_t>(c)];
        int sx = std::min(tex->width - 1, x * tex->width / w);
        int sy = std::min(tex->height - 1, y * tex->height / h);
        return tex->rgba[(static_cast<size_t>(sy) * static_cast<size_t>(tex->width) +
                          static_cast<size_t>(sx)) * 4 + static_cast<size_t>(c)];
    }
};

bool decoded(const ModelTextureCPU& t) {
    return t.width > 0 && t.height > 0 &&
           t.rgba.size() >= static_cast<size_t>(t.width) * static_cast<size_t>(t.height) * 4;
}

bool is_placeholder(const ModelTextureCPU& t) {
    if (t.width != 4 || t.height != 4) return false;
    size_t n = static_cast<size_t>(t.width) * static_cast<size_t>(t.height) * 4;
    for (size_t i = 4; i < n; ++i)
        if (t.rgba[i] != t.rgba[i % 4]) return false;
    return true;
}

uint8_t to_byte(double v) {
    return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
}

/// Shine from a diffuse alpha: `saturate(2a - 1)`.
uint8_t shine(uint8_t a) { return to_byte(2.0 * a / 255.0 - 1.0); }

/// Unity's smoothness for a Blinn-Phong power: its highlight has the width of the game's pow(N.H, power).
/// Unity's own rule (PerceptualRoughnessToSpecPower): power = 2 / roughness^4 - 2, smoothness = 1 - roughness.
double power_smoothness(double power) { return 1.0 - std::pow(2.0 / (std::max(power, 1.0) + 2.0), 0.25); }

ModelTextureCPU blank(int w, int h, uint32_t fileId) {
    ModelTextureCPU t;
    t.fileId = fileId;
    t.width = w;
    t.height = h;
    t.rgba.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4, 0);
    return t;
}

MapSlot slot_of(ModelTextureCPU tex, uint8_t uv, uint32_t fileId, std::string source) {
    MapSlot s;
    s.tex = std::move(tex);
    s.uv = uv;
    s.fileId = fileId;
    s.source = std::move(source);
    s.present = true;
    return s;
}

/// A raw copy of a layer as a map.
MapSlot raw_slot(const Layer& l, std::string source) {
    return slot_of(*l.tex, l.uv, l.fileId, std::move(source));
}

std::array<double, 3> average_colour(const ModelTextureCPU& t) {
    double sum[3] = {0, 0, 0};
    for (size_t i = 0; i + 3 < t.rgba.size(); i += 4)
        for (int c = 0; c < 3; ++c) sum[c] += t.rgba[i + static_cast<size_t>(c)];
    double peak = std::max({sum[0], sum[1], sum[2]});
    if (peak <= 0) return {1.0, 1.0, 1.0};
    return {sum[0] / peak, sum[1] / peak, sum[2] / peak};
}

std::array<float, 3> average_rgb(const ModelTextureCPU& t) {
    const auto c = average_colour(t);
    return {static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2])};
}

const char* extra_use(const std::string& role, const ShaderProfile& profile) {
    if (role == "mod") return "detail-multiply2x";
    if (!profile.interiorRole.empty() && role == profile.interiorRole) return "interior-parallax";
    if (role == "decal") return "lerp-by-decal-alpha";
    if (role == "perturb") return "uv-offset";
    if (role == "height") return "parallax";
    if (role == "specular") return "specular-color";
    // 842652: offsets the opacity mask's UV. Only where an opacity layer is read.
    if (role == "mskptrb" && !profile.opacityRole.empty()) return "uv-offset";
    if (!profile.rimRampRole.empty() && role == profile.rimRampRole) return "rim-ramp";
    if (role == profile.maskRole && profile.maskSheen != Channel::None) return "sheen-in-B";
    return "";
}

class Builder {
public:
    Builder(const ModelPreview& model, const ModelMaterialCPU& mat, const BlendInfo& blend,
            const ShaderProfile& profile)
        : model_(model), mat_(mat), blend_(blend), profile_(profile) {}

    MaterialMaps run() {
        out_.metalSource = out_.smoothSource = out_.reflectionSource = out_.specularSource = "none";
        if (isDefault_)
            out_.warnings.push_back("default profile used: shader " +
                                    std::to_string(mat_.materialFile) +
                                    " is not in the shader table, channels read generically; " +
                                    (profile_.clips ? std::string("its shaders discard: alpha-tested on the diffuse alpha")
                                                    : std::string("clip unknown: treated as not alpha-tested")));
        collect_layers();
        classify_default_alpha();
        // (x, 0, 0) is a scalar: grey, not red.
        const auto tint = [&](const std::array<float, 4>& v, bool scalar) {
            return scalar || (v[1] == 0.0f && v[2] == 0.0f) ? grey(v) : rgb(v);
        };
        if (const auto v = vec("speccp")) out_.specularTint = tint(*v, false);
        // prop-metalmask reads envcr.x; so do 3576632, 3576633 and 3121869, its lit core by their
        // uniforms (gw2-material-channels.md section 8.3 table), though the table matches them only
        // as the default profile.
        const bool envScalar = profile_.maskTintsReflection != Channel::None || mat_.materialFile == 3576632 ||
                               mat_.materialFile == 3576633 || mat_.materialFile == 3121869 ||
                               derived_env_scalar();
        if (const auto v = vec("envcr"))
            out_.reflectionTint = tint(*v, envScalar);
        else if (const auto w = vec("envcp"))
            out_.reflectionTint = tint(*w, false);

        if (!profile_.supported) {
            out_.warnings.push_back("profile '" + profile_.name +
                                    "' is not mapped (needs its own pass): diffuse, normal and "
                                    "every layer exported raw, channels not interpreted");
            if (diffuse_.real()) out_.baseColor = raw_slot(diffuse_, "diffuse");
            if (normal_.real()) out_.normal = raw_slot(normal_, "normal");
            for (const Layer& l : layers_)
                if (l.real()) out_.extras.push_back({l.role, "", raw_slot(l, l.role)});
            warn_uvs();
            return std::move(out_);
        }

        if (profile_.unlit)
            out_.warnings.push_back("profile '" + profile_.name +
                                    "' is unlit (the game applies no lighting, fog only): "
                                    "not mapped, use an unlit Poiyomi lighting mode");
        build_base_color();
        build_alpha_mask();
        build_normal();
        build_packed();
        build_decal();
        build_emission();
        build_alpha_glow();
        build_decal_glow();
        bake_emission();
        build_distortion();
        build_rim();
        build_projector();
        build_extras();
        warn_animated_glow();
        warn_uvs();
        return std::move(out_);
    }

private:
    // ------------------------------------------------------------ sources --

    /// Resolve a texture index into a Layer; a failed decode or a placeholder warns.
    Layer resolve(const std::string& what, int texIndex, uint8_t uv, uint32_t fileId) {
        Layer l;
        l.uv = uv;
        l.role = what;
        const ModelTextureCPU* t =
            texIndex >= 0 && texIndex < static_cast<int>(model_.textures.size())
                ? &model_.textures[static_cast<size_t>(texIndex)]
                : nullptr;
        if (t && fileId == 0) fileId = t->fileId;
        l.fileId = fileId;
        if (!t || !decoded(*t)) {
            out_.warnings.push_back(what + " layer (fileId " + std::to_string(fileId) +
                                    ") failed to decode: map skipped");
            return l;
        }
        l.tex = t;
        if (is_placeholder(*t)) {
            l.placeholder = true;
            for (size_t c = 0; c < 4; ++c) l.constant[c] = t->rgba[c];
            out_.warnings.push_back(
                what + " layer (fileId " + std::to_string(fileId) + ") is a " +
                std::to_string(t->width) + "x" + std::to_string(t->height) +
                " placeholder for the constant (" + std::to_string(l.constant[0]) + ", " +
                std::to_string(l.constant[1]) + ", " + std::to_string(l.constant[2]) + ", " +
                std::to_string(l.constant[3]) + "): used as a value, not written as a map");
        }
        return l;
    }

    void collect_layers() {
        if (mat_.diffuseTex >= 0)
            diffuse_ = resolve("diffuse", mat_.diffuseTex, mat_.diffuseUv, 0);
        else if (profile_.supported && profile_.baseColorRole.empty())
            out_.warnings.push_back("no diffuse texture: BaseColor left out");
        if (mat_.normalTex >= 0) normal_ = resolve("normal", mat_.normalTex, mat_.normalUv, 0);
        for (const auto& x : mat_.extraTextures) {
            Layer l = resolve(x.role.empty() ? std::string("unnamed") : x.role, x.texIndex,
                              x.uvIndex, x.fileId);
            if (l.usable())
                layers_.push_back(std::move(l));
            else
                failedRoles_.push_back(l.role);
        }
        // A baked glow (e.g. a sylvari's pattern) stands in for a glow layer.
        if (mat_.emissiveTex >= 0) {
            Layer l = resolve("emissive", mat_.emissiveTex, mat_.diffuseUv, 0);
            if (l.usable())
                layers_.push_back(std::move(l));
            else
                failedRoles_.push_back(l.role);
        }
        if (mat_.metalRoughTex >= 0) {
            Layer l = resolve("metalRough", mat_.metalRoughTex, mat_.diffuseUv, 0);
            if (l.usable()) layers_.push_back(std::move(l));
        }
    }

    bool failed(const char* role) const {
        return std::find(failedRoles_.begin(), failedRoles_.end(), role) != failedRoles_.end();
    }

    /// First usable layer with one of the roles, or nullptr.
    const Layer* find(std::initializer_list<const char*> roles) const {
        for (const Layer& l : layers_)
            for (const char* r : roles)
                if (l.role == r) return &l;
        return nullptr;
    }

    std::optional<float> constant(const char* name) const {
        for (const auto& [n, v] : mat_.namedConstants)
            if (n == name) return v;
        for (const auto& [n, v] : mat_.namedConstantVectors)
            if (n == name) return v[0];
        return std::nullopt;
    }

    std::optional<std::array<float, 4>> vec(const char* name) const {
        for (const auto& [n, v] : mat_.namedConstantVectors)
            if (n == name) return v;
        return std::nullopt;
    }

    /// The default profile reads the diffuse alpha as shine only when that can
    /// be right: on a blended preset it is opacity (I4), and a uniform alpha
    /// carries no shine data at all (ruling R8). Profiled shaders are left alone.
    void classify_default_alpha() {
        if (!isDefault_ || !diffuse_.usable()) return;
        const bool blended = blend_.nearest != BlendPreset::Opaque &&
                             blend_.nearest != BlendPreset::Cutout;
        if (blended) {
            alphaIsOpacity_ = true;
            out_.warnings.push_back(
                "default profile on a blended preset: diffuse alpha kept as opacity, not shine");
            return;
        }
        // 2026-11-02: no game shader and Cutout (vrchat_export: the texture's alpha cuts, as the glTF's MASK): a
        // baked character atlas, whose alpha is coverage (hair strands, cut-out armour), not shine.
        if (!mat_.hasRenderState && blend_.preset == BlendPreset::Cutout) {
            alphaIsOpacity_ = true;
            out_.warnings.push_back("no game shader, Cutout: diffuse alpha kept as coverage, not shine");
            return;
        }
        uint8_t a = 0;
        if (uniform_alpha(diffuse_, a)) {
            alphaUnused_ = true;
            out_.warnings.push_back("diffuse alpha is uniform (" + std::to_string(a) +
                                    "): read as unused, not shine (default profile)");
        }
    }

    /// WP04 gated use (opt-in, set_use_derived_profiles): a default-profile material whose own PS reads
    /// envcr.x only, when the audit gate lets envScalar through.
    bool derived_env_scalar() const {
        if (!isDefault_ || !use_derived_profiles() || !mat_.recipe) return false;
        const auto& g = derived_gate_fields();
        if (std::find(g.begin(), g.end(), "envScalar") == g.end()) return false;
        const DerivedProfile d = derive_profile(mat_);
        return d.is_known("envScalar") && d.envScalar;
    }

    /// True when every texel of the layer has the same alpha (a placeholder always does).
    static bool uniform_alpha(const Layer& l, uint8_t& value) {
        if (l.placeholder) {
            value = l.constant[3];
            return true;
        }
        const auto& px = l.tex->rgba;
        value = px[3];
        for (size_t i = 7; i < px.size(); i += 4)
            if (px[i] != value) return false;
        return true;
    }

    bool diffuse_has_shine() const {
        if (alphaIsOpacity_ || alphaUnused_) return false;
        if (!profile_.baseColorRole.empty()) return false;  // the diffuse is not colour
        return diffuse_.usable() && (profile_.diffuseAlpha == AlphaUse::HolesAndShine ||
                                     profile_.diffuseAlpha == AlphaUse::Shine);
    }

    bool reads_mask() const {
        return profile_.maskMetal != Channel::None || profile_.maskGloss != Channel::None ||
               profile_.maskSheen != Channel::None || profile_.maskGlow != Channel::None ||
               profile_.maskGlowGate != Channel::None;
    }

    // ------------------------------------------------------------- outputs --

    /// The layer the BaseColor comes from: the diffuse, or the profile's
    /// baseColorRole layer (nullptr, with a warning, when that is missing or a
    /// placeholder). With a baseColorRole the diffuse is not colour: say so.
    const Layer* base_color_layer() {
        if (profile_.baseColorRole.empty()) return diffuse_.real() ? &diffuse_ : nullptr;
        const std::string& role = profile_.baseColorRole;
        if (diffuse_.usable()) {
            std::string w = "the diffuse layer (fileId " + std::to_string(diffuse_.fileId) +
                            ", UV" + std::to_string(diffuse_.uv) + ") is not colour here (" +
                            (profile_.diffuseUse.empty() ? std::string("unknown use")
                                                         : profile_.diffuseUse) +
                            (diffuse_.real() ? "): exported raw as an extra"
                                             : "): a placeholder, not exported") +
                            "; BaseColor is the " + role + " layer";
            if (profile_.diffuseUse == "uv-offset") {
                w += ", sampled at its plain UV: the offset";
                if (const auto k = constant("paraper")) w += " (paraper " + std::to_string(*k) + ")";
                w += " and the view parallax";
                if (const auto k = constant("pardist")) w += " (pardist " + std::to_string(*k) + ")";
                else w += " (pardist)";
                w += " are not mapped";
            }
            out_.warnings.push_back(std::move(w));
        }
        const Layer* l = find({role.c_str()});
        colourLayer_ = l;
        if (!l) {
            // A failed decode already warned in resolve(); say what is lost either way.
            out_.warnings.push_back((failed(role.c_str()) ? role + " layer failed to decode"
                                                          : "no " + role + " layer") +
                                    ": BaseColor left out (the diffuse is not colour)");
            return nullptr;
        }
        mapped_.push_back(l);
        if (l->placeholder) {
            out_.warnings.push_back(
                "BaseColor is the " + role + " constant (" + std::to_string(l->constant[0]) +
                ", " + std::to_string(l->constant[1]) + ", " + std::to_string(l->constant[2]) +
                ", " + std::to_string(l->constant[3]) + "): no BaseColor map");
            return nullptr;
        }
        return l;
    }

    void build_base_color() {
        const Layer* src = base_color_layer();
        if (!src) return;
        const ModelTextureCPU& d = *src->tex;
        const int w = d.width, h = d.height;

        Layer opacity;
        if (profile_.opacityTexture >= 0) {
            const auto idx = static_cast<size_t>(profile_.opacityTexture);
            const std::string what = "opacity (texture " + std::to_string(idx) + ")";
            int texIndex = -1;
            uint32_t fid = idx < mat_.textureFileIds.size() ? mat_.textureFileIds[idx] : 0;
            for (size_t i = 0; fid != 0 && i < model_.textures.size(); ++i)
                if (model_.textures[i].fileId == fid) { texIndex = static_cast<int>(i); break; }
            // resolve warns when it is missing; the alpha then stays 255.
            opacity = resolve(what, texIndex, src->uv, fid);
        }

        // The shader itself says so (AMAT 188773, 58246, 189639): the alpha is how thick the paint is.
        const bool blends = src == &diffuse_ && diffuse_alpha_blends(model_, mat_, blend_, profile_);
        ModelTextureCPU t = blank(w, h, d.fileId);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(w) +
                                  static_cast<size_t>(x)) * 4;
                const uint8_t a = d.rgba[i + 3];
                for (size_t c = 0; c < 3; ++c)
                    t.rgba[i + c] = profile_.premultiplyRgbByAlpha
                                        ? static_cast<uint8_t>((d.rgba[i + c] * a + 127) / 255)
                                        : d.rgba[i + c];
                uint8_t outA = 255;
                if (blends) {
                    outA = doubled_alpha(a);   // x the opacity layer where there is one (187842)
                    if (opacity.usable()) outA = static_cast<uint8_t>((outA * opacity.at(x, y, w, h, 0) + 127) / 255);
                } else if (profile_.opacityTexture >= 0) {
                    if (opacity.usable()) outA = opacity.at(x, y, w, h, 0);
                } else if (alphaIsOpacity_ || profile_.diffuseAlpha == AlphaUse::Intensity ||
                           profile_.diffuseAlpha == AlphaUse::Opacity) {
                    outA = a;
                } else if (profile_.diffuseAlpha == AlphaUse::OpacityAndGlow) {
                    outA = to_byte(2.0 * a / 255.0);
                } else if (profile_.clips) {
                    outA = a < 64 ? 0 : 255;
                }
                t.rgba[i + 3] = outA;
            }
        out_.baseColor = slot_of(std::move(t), src->uv, src->fileId, src->role);
    }

    /// The profile's cutout layer (511663, 53858) on its own UV: the clip value
    /// as a greyscale alphaMask, cutoff 0.5. A placeholder is a constant: it
    /// either never cuts (no map) or cuts the whole material (BaseColor A = 0).
    void build_alpha_mask() {
        build_cutout_mask();
        if (profile_.opacityRole.empty() || profile_.opacityChannel == Channel::None) return;
        // A cutout that is missing, failed or a placeholder leaves the slot to the opacity.
        if (out_.alphaMask.present)
            // Review Focus 3: the cutout (a discard) outranks an opacity factor.
            out_.warnings.push_back("opacity (" + profile_.opacityRole + "." +
                                    channel_name(profile_.opacityChannel) +
                                    ") not mapped: the alphaMask slot is taken by the cutout "
                                    "layer (" + profile_.cutoutRole + ")");
        else
            build_opacity_mask();
    }

    void build_cutout_mask() {
        if (profile_.cutoutRole.empty()) return;
        const std::string& role = profile_.cutoutRole;
        const bool rxa = profile_.cutoutChannels == CutoutChannels::RxA;
        const std::string source = rxa ? role + ".R x " + role + ".A" : role + ".R";
        const Layer* cut = find({role.c_str()});
        if (!cut) {
            // A failed decode already warned in resolve(); say what is lost either way.
            out_.warnings.push_back((failed(role.c_str()) ? role + " layer failed to decode"
                                                          : "no " + role + " layer") +
                                    ": alpha mask not built (the " + source +
                                    " < 0.5 clip is dropped)");
            return;
        }
        mapped_.push_back(cut);
        const auto value = [rxa](uint8_t r, uint8_t a) {
            return rxa ? static_cast<uint8_t>((r * a + 127) / 255) : r;
        };

        if (cut->placeholder) {
            const uint8_t v = value(cut->constant[0], cut->constant[3]);
            if (v >= 128) return;  // never cuts: nothing to map
            if (out_.baseColor.present)
                for (size_t i = 3; i < out_.baseColor.tex.rgba.size(); i += 4)
                    out_.baseColor.tex.rgba[i] = 0;
            out_.warnings.push_back(role + " layer is a placeholder with " + source + " = " +
                                    std::to_string(v) + "/255 < 0.5: it cuts the whole "
                                    "material" +
                                    (out_.baseColor.present
                                         ? " (BaseColor alpha 0)"
                                         : " (no BaseColor to carry it: the cut is lost)"));
            return;
        }

        const ModelTextureCPU& s = *cut->tex;
        ModelTextureCPU t = blank(s.width, s.height, s.fileId);
        bool neverCuts = true;
        for (size_t i = 0; i + 3 < t.rgba.size(); i += 4) {
            const uint8_t v = value(s.rgba[i], s.rgba[i + 3]);
            t.rgba[i] = t.rgba[i + 1] = t.rgba[i + 2] = v;
            t.rgba[i + 3] = 255;
            if (v < 128) neverCuts = false;
        }
        out_.alphaMask = slot_of(std::move(t), cut->uv, cut->fileId, source);
        out_.alphaMaskCutoff = 0.5f;

        const auto fade = constant("cutfade");
        // Only R x A (511663) or a cutfade constant make it a dissolve; 53858 is not one.
        if (neverCuts)
            out_.warnings.push_back(
                source + " >= 0.5 on every texel: the cutout never cuts at rest" +
                (rxa || fade ? ", it is a dissolve" +
                                   (fade ? " driven by cutfade (" + std::to_string(*fade) + ")"
                                         : std::string())
                             : std::string()));
        if (fade && *fade != 1.0f)
            out_.warnings.push_back("cutfade (" + std::to_string(*fade) +
                                    ") not baked into the alphaMask");
        if (const auto p = constant("cutptrb"); p && *p != 0.0f)
            out_.warnings.push_back("cutout UV perturbation (cutptrb " + std::to_string(*p) +
                                    ") not mapped: the alphaMask is sampled unperturbed");
        if (profile_.clips)
            out_.warnings.push_back(
                "the game discards on " + source + " x saturate(2a) < 0.5; exported as "
                "BaseColor holes (saturate(2a) < 0.5) and the alphaMask (" + source +
                " < 0.5) tested apart, so texels where both are >= 0.5 but the product "
                "is < 0.5 are kept");
    }

    /// The profile's opacity layer (842652 mask.R) on its own UV: one channel as a
    /// greyscale alphaMask, cutoff -1 (the shader multiplies the BaseColor alpha
    /// by it). A placeholder is a constant: multiplied into the BaseColor alpha.
    void build_opacity_mask() {
        const std::string& role = profile_.opacityRole;
        const Channel c = profile_.opacityChannel;
        const std::string source = role + "." + channel_name(c);
        const Layer* l = find({role.c_str()});
        if (!l) {
            // A failed decode already warned in resolve(); say what is lost either way.
            out_.warnings.push_back((failed(role.c_str()) ? role + " layer failed to decode"
                                                          : "no " + role + " layer") +
                                    ": opacity (" + source + ") not built");
            return;
        }
        mapped_.push_back(l);
        if (l->placeholder) {
            const uint8_t v = l->constant[static_cast<size_t>(c)];
            if (v == 255) return;  // opacity x 1: nothing to map
            if (out_.baseColor.present)
                for (size_t i = 3; i < out_.baseColor.tex.rgba.size(); i += 4)
                    out_.baseColor.tex.rgba[i] =
                        static_cast<uint8_t>((out_.baseColor.tex.rgba[i] * v + 127) / 255);
            out_.warnings.push_back(
                role + " layer is a placeholder with " + source + " = " + std::to_string(v) +
                (out_.baseColor.present
                     ? "/255: the opacity is multiplied into the BaseColor alpha"
                     : "/255: no BaseColor to multiply it into, the opacity is lost"));
            return;
        }
        out_.alphaMask = grey_slot(*l, c);
        out_.alphaMaskCutoff = -1.0f;
        const auto p = constant("cutptrb");
        const Layer* ptrb = find({"mskptrb"});
        if ((p && *p != 0.0f) || ptrb)
            out_.warnings.push_back(
                "opacity UV perturbation (" +
                (ptrb ? "mskptrb layer UV" + std::to_string(ptrb->uv) : std::string("mskptrb")) +
                (p ? " x cutptrb " + std::to_string(*p) : std::string()) +
                ") not mapped: the alphaMask is sampled unperturbed");
        if (const auto f = constant("diffade"); f && *f != 1.0f)
            out_.warnings.push_back("diffade (" + std::to_string(*f) +
                                    ") not baked into the opacity");
    }

    void build_normal() {
        if (!normal_.real()) return;
        const ModelTextureCPU& n = *normal_.tex;
        ModelTextureCPU t = blank(n.width, n.height, n.fileId);
        for (size_t i = 0; i + 3 < t.rgba.size(); i += 4) {
            const double x = n.rgba[i] / 255.0 * 2.0 - 1.0;
            const double y = n.rgba[i + 1] / 255.0 * 2.0 - 1.0;
            const double z = std::sqrt(std::max(0.0, 1.0 - x * x - y * y));
            t.rgba[i] = n.rgba[i];
            t.rgba[i + 1] =
                kFlipNormalGreen ? static_cast<uint8_t>(255 - n.rgba[i + 1]) : n.rgba[i + 1];
            t.rgba[i + 2] = to_byte(z * 0.5 + 0.5);
            t.rgba[i + 3] = 255;
        }
        out_.normal = slot_of(std::move(t), normal_.uv, n.fileId, "normal");
    }

    /// R metal, G smooth, B reflection mask, A specular mask.
    void build_packed() {
        const Layer* mask = reads_mask() ? find({profile_.maskRole.c_str()}) : nullptr;
        // The specular layer's alpha: gloss (weapon-spec), or the highlight's power / 128 (legacy-spec).
        const Layer* spec = profile_.specLayer != SpecLayer::None ? find({"specular"}) : nullptr;
        const bool shineGA = diffuse_has_shine();
        const bool shineB = diffuse_.usable() && profile_.diffuseAlpha == AlphaUse::ReflectionOnly;

        // Each channel: a per-texel source, or a constant.
        enum class Src { Const, Mask, SpecA, Shine, MrMetal, MrSmooth, SpecPower };
        // 2026-11-02: the ripper's baked surface (glTF metallic-roughness: G roughness, B metal) on a character
        // atlas: per texel, where no mask, specular layer or constant says otherwise.
        const Layer* mr = find({"metalRough"});
        struct Ch { Src src = Src::Const; int channel = 0; uint8_t value = 0; };
        Ch ch[4];

        if (mask && profile_.maskMetal != Channel::None) {
            ch[0] = {Src::Mask, static_cast<int>(profile_.maskMetal), 0};
            out_.metalSource = profile_.maskRole + "." + channel_name(profile_.maskMetal);
        } else if (const auto m = constant("mtlness")) {
            ch[0].value = to_byte(*m);
            out_.metalSource = "mtlness";
        } else if (mr) {
            ch[0] = {Src::MrMetal, 2, 0};
            out_.metalSource = "metalRough.B";
        }
        // `conduct` is not metal (2026-11-10): it only tints the specular and reflection toward the albedo
        // (0.5 + conduct (0.6 albedo - 0.3); gw2-material-channels.md, 561567) and never the diffuse, so as
        // PBR metal it blacked lit props with nothing to reflect (the Mists vault; Comosus Isle's Magical
        // Nature Grove rocks 3429816, 510615 conduct 1.5). Packed R stays 0 for it.

        if (mask && profile_.maskGloss != Channel::None) {
            ch[1] = {Src::Mask, static_cast<int>(profile_.maskGloss), 0};
            out_.smoothSource = profile_.maskRole + "." + channel_name(profile_.maskGloss);
        } else if (const auto power = profile_.specLayer == SpecLayer::ExponentConstant ? vec("speccp") : std::nullopt) {
            ch[1].value = to_byte(power_smoothness((*power)[3]));
            out_.smoothSource = "Blinn power speccp.w";
        } else if (spec && profile_.specLayer != SpecLayer::ExponentConstant) {
            const bool is_power = profile_.specLayer == SpecLayer::ExponentInAlpha;
            ch[1] = {is_power ? Src::SpecPower : Src::SpecA, 3, 0};
            out_.smoothSource = is_power ? "Blinn power 128 x specular.A" : "specular.A";
        } else if (shineGA) {
            ch[1].src = Src::Shine;
            out_.smoothSource = "diffuseAlpha";
        } else if (mr) {
            ch[1] = {Src::MrSmooth, 1, 0};
            out_.smoothSource = "1 - metalRough.G";
        } else if (const auto s = constant("specstr")) {
            ch[1].value = to_byte(*s);
            out_.smoothSource = "specstr";
        } else {
            ch[1].value = 128;
            out_.smoothSource = "default";
        }

        if (shineB) {
            ch[2].src = Src::Shine;
            out_.reflectionSource = "diffuseAlpha";
        } else {
            for (const char* name : {"envcr", "envcp", "envstr"})
                if (constant(name)) {
                    ch[2].value = 255;
                    out_.reflectionSource = name;
                    break;
                }
        }

        if (shineGA) {
            ch[3].src = Src::Shine;
            out_.specularSource = "diffuseAlpha";
        } else {
            ch[3].value = 255;
            out_.specularSource = "default";
        }

        // The profile reads the mask but there is none (a failed decode already
        // warned in resolve()): say which Packed channels fell back to what.
        if (reads_mask() && !mask && !failed(profile_.maskRole.c_str())) {
            const auto from = [](const std::string& s) {
                return s == "none" || s == "default" ? std::string(" left at the default")
                                                     : " from " + s;
            };
            std::string lost;
            if (profile_.maskMetal != Channel::None)
                lost += "metal (" + profile_.maskRole + "." + channel_name(profile_.maskMetal) +
                        ")" + from(out_.metalSource);
            if (profile_.maskGloss != Channel::None)
                lost += (lost.empty() ? "" : ", ") + std::string("smoothness (") +
                        profile_.maskRole + "." + channel_name(profile_.maskGloss) + ")" +
                        from(out_.smoothSource);
            if (!lost.empty())
                out_.warnings.push_back("no " + profile_.maskRole + " layer: " + lost);
        }
        // 3121953: spec/reflection tint = lerp(envcr.x, 0.6*albedo+0.2, metalmask.G).
        if (profile_.maskTintsReflection != Channel::None) {
            const std::string c =
                profile_.maskRole + "." + channel_name(profile_.maskTintsReflection);
            const bool inPackedR =
                ch[0].src == Src::Mask && profile_.maskMetal == profile_.maskTintsReflection;
            out_.warnings.push_back("specular/reflection tint lerp(envcr, 0.6*albedo+0.2, " + c +
                                    ") not mapped" +
                                    (inPackedR ? " (Packed.R holds " + c + ")" : std::string()));
        }

        // Nothing read: Poiyomi's slider defaults do as well -- unless the
        // default profile set the shine aside on purpose (R8 / blended), where
        // the constants are the answer and the map records them.
        const auto unread = [](const std::string& s) { return s == "none" || s == "default"; };
        if (unread(out_.metalSource) && unread(out_.smoothSource) &&
            unread(out_.reflectionSource) && unread(out_.specularSource) &&
            !(alphaUnused_ || alphaIsOpacity_))
            return;

        // Packed follows the base colour's UV (the diffuse, or the baseColorRole layer):
        // a mask / specular layer on another one is misplaced.
        const Layer* base = !profile_.baseColorRole.empty() ? colourLayer_
                            : diffuse_.usable()             ? &diffuse_
                                                            : nullptr;
        if (base) {
            const bool maskUsed = std::any_of(std::begin(ch), std::end(ch),
                                              [](const Ch& k) { return k.src == Src::Mask; });
            for (const Layer* l : {maskUsed ? mask : nullptr, spec})
                if (l && l->uv != base->uv)
                    out_.warnings.push_back(l->role + " layer uses UV" + std::to_string(l->uv) +
                                            ", the " + base->role + " UV" +
                                            std::to_string(base->uv) + ": Packed follows the " +
                                            base->role + " UV, its " + l->role +
                                            " channels may be misplaced");
        }

        // Packed takes the base colour's size; mask/specular channels are nearest-sampled.
        int w = 4, h = 4;
        for (const Layer* l : std::initializer_list<const Layer*>{base, mask, spec})
            if (l && l->real()) { w = l->tex->width; h = l->tex->height; break; }

        std::array<uint8_t, 256> smooth{};   // of 128 x alpha
        for (int a = 0; a < 256; ++a) smooth[static_cast<size_t>(a)] = to_byte(power_smoothness(128.0 * a / 255.0));
        ModelTextureCPU t = blank(w, h, 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(w) +
                                  static_cast<size_t>(x)) * 4;
                for (size_t c = 0; c < 4; ++c) {
                    const Ch& k = ch[c];
                    switch (k.src) {
                        case Src::Const: t.rgba[i + c] = k.value; break;
                        case Src::Mask: t.rgba[i + c] = mask->at(x, y, w, h, k.channel); break;
                        case Src::SpecA: t.rgba[i + c] = spec->at(x, y, w, h, 3); break;
                        case Src::SpecPower: t.rgba[i + c] = smooth[spec->at(x, y, w, h, 3)]; break;
                        case Src::Shine: t.rgba[i + c] = shine(diffuse_.at(x, y, w, h, 3)); break;
                        case Src::MrMetal: t.rgba[i + c] = mr->at(x, y, w, h, 2); break;
                        case Src::MrSmooth: t.rgba[i + c] = static_cast<uint8_t>(255 - mr->at(x, y, w, h, 1)); break;
                    }
                }
            }
        const uint8_t uv = base ? base->uv : mask ? mask->uv : spec ? spec->uv : 0;
        out_.packed = slot_of(std::move(t), uv, 0, "packed");
        if (mask) consumed_.push_back(mask);
    }

    /// One channel of a layer as a greyscale map.
    MapSlot grey_slot(const Layer& l, Channel c) {
        const ModelTextureCPU& s = *l.tex;
        ModelTextureCPU t = blank(s.width, s.height, s.fileId);
        for (size_t i = 0; i + 3 < t.rgba.size(); i += 4) {
            const uint8_t v = s.rgba[i + static_cast<size_t>(c)];
            t.rgba[i] = t.rgba[i + 1] = t.rgba[i + 2] = v;
            t.rgba[i + 3] = 255;
        }
        return slot_of(std::move(t), l.uv, l.fileId, l.role + "." + channel_name(c));
    }

    void build_emission() {
        const Layer* glow = find({"glow"});
        if (!glow) glow = find({"emissive"});
        // A glow layer that failed to decode is still a glow layer: never substitute.
        const bool glowFailed = !glow && (failed("glow") || failed("emissive"));
        const Layer* glowmask = find({"glowmask"});
        const Layer* mask = find({profile_.maskRole.c_str()});

        if (profile_.glowOnUv2MaskOnUv0 && glow && glowmask && (glow->uv != 2 || glowmask->uv != 0))
            out_.warnings.push_back("profile '" + profile_.name +
                                    "' expects glow on UV2 and glowmask on UV0, material has "
                                    "glow UV" +
                                    std::to_string(glow->uv) + " and glowmask UV" +
                                    std::to_string(glowmask->uv) + ": kept the material's own");

        // Any glow source (even a failed or placeholder one) owns the emission:
        // a decal glow never replaces it.
        emissionTaken_ = glow || glowFailed || glowmask || failed("glowmask");

        // A uniform glowmask scales the whole emission; a black one switches it off.
        std::array<float, 3>& scale = emissionScale_;
        if (glowmask && glowmask->placeholder) {
            consumed_.push_back(glowmask);
            if (glowmask->constant[0] == 0 && glowmask->constant[1] == 0 &&
                glowmask->constant[2] == 0) {
                out_.warnings.push_back("glowmask layer (fileId " +
                                        std::to_string(glowmask->fileId) +
                                        ") is a black placeholder: no emission");
                if (glow) consumed_.push_back(glow);
                return;
            }
            for (size_t c = 0; c < 3; ++c) scale[c] = glowmask->constant[c] / 255.0f;
        }

        bool maskFromMaskGlow = false;
        if (glowmask && glowmask->real()) {
            out_.emissionMask = raw_slot(*glowmask, "glowmask");
            consumed_.push_back(glowmask);
        } else if (mask && mask->real() && profile_.maskGlow != Channel::None) {
            out_.emissionMask = grey_slot(*mask, profile_.maskGlow);
            maskFromMaskGlow = true;
        } else if (mask && mask->real() && profile_.maskGlowGate != Channel::None) {
            out_.emissionMask = grey_slot(*mask, profile_.maskGlowGate);
        }

        const bool additive = blend_.nearest == BlendPreset::Additive ||
                              blend_.nearest == BlendPreset::SoftAdditive;
        if (glow && glow->real()) {
            out_.emissionMap = raw_slot(*glow, glow->role);
            out_.emissionColor = average_rgb(out_.emissionMap.tex);
            consumed_.push_back(glow);
        } else if (glow) {  // placeholder: its colour, no map
            out_.emissionColor = {glow->constant[0] / 255.0f, glow->constant[1] / 255.0f,
                                  glow->constant[2] / 255.0f};
            consumed_.push_back(glow);
        } else if (!glowFailed && (maskFromMaskGlow || additive) && out_.baseColor.present) {
            // The base colour stands in only when there is no glow layer at all.
            out_.emissionMap = out_.baseColor;
            out_.emissionMap.source = "baseColor";
            out_.emissionColor = average_rgb(out_.emissionMap.tex);
        }
        for (size_t c = 0; c < 3; ++c) out_.emissionColor[c] *= scale[c];
        if (out_.emissionMap.present || out_.emissionMask.present) emissionTaken_ = true;
    }

    /// The decal on its own UV: RGB = decal.rgb, A = its coverage of the diffuse.
    /// Not baked into BaseColor (another UV) and its shine not into Packed.
    void build_decal() {
        if (profile_.decalMode == DecalMode::None) return;
        const Layer* decal = find({"decal"});
        // Missing or failed: resolve already warned. A placeholder: no map either.
        if (!decal || !decal->real()) return;
        const bool over = profile_.decalMode == DecalMode::DecalOverDiffuse;

        const Layer* mask = nullptr;
        const Layer* otherUvMask = nullptr;
        if (over && !profile_.decalMaskRole.empty() &&
            profile_.decalMaskChannel != Channel::None) {
            const std::string& role = profile_.decalMaskRole;
            mask = find({role.c_str()});
            // A placeholder is a constant: UV-independent, always multiplied in.
            if (mask && mask->real() && mask->uv != decal->uv) {
                // The shader samples it on its own UV (19910: TEXCOORD2, the decal
                // TEXCOORD1), so it cannot go into the decal's alpha: its own map.
                otherUvMask = mask;
                mask = nullptr;
            } else if (!mask && !failed(role.c_str())) {
                out_.warnings.push_back("no " + role + " layer: decal coverage not masked");
            }
        }

        const ModelTextureCPU& d = *decal->tex;
        const int w = d.width, h = d.height;
        ModelTextureCPU t = blank(w, h, d.fileId);
        const int mc = static_cast<int>(profile_.decalMaskChannel);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(w) +
                                  static_cast<size_t>(x)) * 4;
                for (size_t c = 0; c < 3; ++c) t.rgba[i + c] = d.rgba[i + c];
                const uint8_t a = d.rgba[i + 3];
                uint8_t cov = over ? to_byte(2.0 * a / 255.0) : static_cast<uint8_t>(255 - a);
                if (mask) cov = static_cast<uint8_t>((cov * mask->at(x, y, w, h, mc) + 127) / 255);
                t.rgba[i + 3] = cov;
            }
        std::string source = over ? "decal saturate(2a)" : "decal 1-a";
        if (mask) source += " x " + mask->role + "." + channel_name(profile_.decalMaskChannel);
        if (otherUvMask) {
            source += " (x decalMask on UV" + std::to_string(otherUvMask->uv) + ")";
            out_.decalMask = grey_slot(*otherUvMask, profile_.decalMaskChannel);
            out_.decalMaskChannel = channel_name(profile_.decalMaskChannel);
            mapped_.push_back(otherUvMask);
            out_.warnings.push_back("decal coverage must be multiplied by maps.decalMask (UV" +
                                    std::to_string(otherUvMask->uv) + ")");
        }
        out_.decal = slot_of(std::move(t), decal->uv, decal->fileId, std::move(source));
        out_.decalMode = over ? "decal-over-diffuse" : "diffuse-over-decal";
        mapped_.push_back(decal);
        if (mask) mapped_.push_back(mask);
        if (over)
            out_.warnings.push_back("decal shine not mapped (decal is on UV" +
                                    std::to_string(decal->uv) + ")");
        if (profile_.decalParallax)
            out_.warnings.push_back("decal parallax not mapped (pardist): the decal is "
                                    "sampled without its view-dependent UV offset");
        if (profile_.maskSpecular != Channel::None && find({"mask"}))
            out_.warnings.push_back("specular x mask." + channel_name(profile_.maskSpecular) +
                                    " not mapped");
    }

    /// 44709: the upper half of the diffuse alpha is unlit self-illumination,
    /// `rgb * saturate(2a-1) * 2`. A real glow source keeps the emission slots.
    void build_alpha_glow() {
        if (profile_.diffuseAlpha != AlphaUse::OpacityAndGlow && profile_.diffuseAlpha != AlphaUse::Glow) return;
        if (profile_.diffuseAlpha == AlphaUse::OpacityAndGlow)
            out_.warnings.push_back("opacity ramp and diffade not mapped (opacity = saturate(2a) only)");
        if (!diffuse_.real()) return;
        if (emissionTaken_) {
            out_.warnings.push_back(
                "self-illumination (diffuse alpha above 0.5) not mapped: emission slot in use");
            return;
        }
        const ModelTextureCPU& d = *diffuse_.tex;
        bool glows = false;
        for (size_t i = 3; i < d.rgba.size(); i += 4)
            if (d.rgba[i] > 128) { glows = true; break; }
        if (!glows) {
            out_.warnings.push_back("no self-illumination texels (diffuse alpha never above "
                                    "0.5): no emission maps");
            return;
        }
        ModelTextureCPU m = blank(d.width, d.height, d.fileId);
        for (size_t i = 0; i + 3 < m.rgba.size(); i += 4) {
            m.rgba[i] = m.rgba[i + 1] = m.rgba[i + 2] = shine(d.rgba[i + 3]);
            m.rgba[i + 3] = 255;
        }
        out_.emissionMask = slot_of(std::move(m), diffuse_.uv, d.fileId, "diffuse saturate(2a-1)");
        out_.emissionMap = out_.baseColor;
        out_.emissionMap.source = "baseColor";
        out_.emissionColor = {1, 1, 1};
        out_.emissionStrength = 2.0f;  // rgb * saturate(2a-1) * 2
        if (profile_.diffuseAlpha == AlphaUse::Glow)
            if (const auto g = constant("glofade")) out_.emissionStrength = 2.0f * *g;   // 43833
        emissionTaken_ = true;
        decalGlowBake_ = true;  // bake map x mask x colour
    }

    /// A decal that glows (57131 below half its alpha, 57806 above), when no
    /// other source owns the emission.
    void build_decal_glow() {
        if (profile_.decalGlow == DecalGlow::None) return;
        const Layer* decal = find({"decal"});
        if (!decal || !decal->real()) return;
        if (emissionTaken_) {
            out_.warnings.push_back("decal glow not mapped: emission slot in use");
            return;
        }
        const bool below = profile_.decalGlow == DecalGlow::BelowHalf;
        out_.emissionMap = raw_slot(*decal, "decal");
        const ModelTextureCPU& d = *decal->tex;
        ModelTextureCPU m = blank(d.width, d.height, d.fileId);
        for (size_t i = 0; i + 3 < m.rgba.size(); i += 4) {
            const uint8_t a = d.rgba[i + 3];
            m.rgba[i] = m.rgba[i + 1] = m.rgba[i + 2] =
                below ? static_cast<uint8_t>(255 - a) : shine(a);
            m.rgba[i + 3] = 255;
        }
        out_.emissionMask = slot_of(std::move(m), decal->uv, decal->fileId,
                                    below ? "decal 1-a" : "decal saturate(2a-1)");
        out_.emissionColor = {1, 1, 1};
        out_.emissionStrength = 1.0f;
        if (below) {
            // decal.rgb * glowcol * 2: the colour at peak 1, the peak as strength.
            std::array<float, 3> c = {2, 2, 2};
            if (const auto g = vec("glowcol"))
                c = {2 * (*g)[0], 2 * (*g)[1], 2 * (*g)[2]};
            else
                out_.warnings.push_back("decal glow: no glowcol constant, white used");
            const float peak = std::max({c[0], c[1], c[2]});
            if (peak > 0) {
                out_.emissionColor = {c[0] / peak, c[1] / peak, c[2] / peak};
                out_.emissionStrength = peak;
            } else {
                out_.emissionColor = {0, 0, 0};
            }
        }
        emissionTaken_ = true;
        decalGlowBake_ = true;
    }

    void bake_emission() {
        const std::array<float, 3>& scale = emissionScale_;
        // The .glb's emissiveTexture: mask x emissionColor, else the map x the
        // uniform glowmask's scale.
        const MapSlot* src = out_.emissionMask.present  ? &out_.emissionMask
                             : out_.emissionMap.present ? &out_.emissionMap
                                                        : nullptr;
        if (!src) return;
        const bool fromMask = src == &out_.emissionMask;
        // A decal glow's map and mask are the same decal texture on one UV:
        // the bake carries the decal colour too.
        const ModelTextureCPU* map = decalGlowBake_ ? &out_.emissionMap.tex : nullptr;
        ModelTextureCPU t = src->tex;
        for (size_t i = 0; i + 3 < t.rgba.size(); i += 4) {
            for (size_t c = 0; c < 3; ++c)
                t.rgba[i + c] = to_byte(t.rgba[i + c] / 255.0 *
                                        (fromMask ? out_.emissionColor[c] : scale[c]) *
                                        (map ? map->rgba[i + c] / 255.0 : 1.0));
            t.rgba[i + 3] = 255;
        }
        out_.emissionBaked = slot_of(std::move(t), src->uv, fromMask ? 0 : src->fileId,
                                     map        ? "emissionMap x emissionMask x emissionColor"
                                     : fromMask ? "emissionMask x emissionColor"
                                                : src->source);
    }

    void build_distortion() {
        const Layer* p = find({"glowperturb", "perturb"});
        if (!p) return;
        consumed_.push_back(p);
        if (p->real()) out_.distortion = raw_slot(*p, p->role);
    }

    /// 1465623: ramp(N.V, mask.R + voffset) x mask.R x sun colour. A view-angle
    /// lookup, so it is recorded (colour, gate, scroll) and the ramp ships raw as an
    /// extra; it is not emission. A missing/failed ramp skips the rim only.
    void build_rim() {
        const std::string& role = profile_.rimRampRole;
        if (role.empty()) return;
        const Layer* ramp = find({role.c_str()});
        if (!ramp) {
            out_.warnings.push_back((failed(role.c_str()) ? role + " layer failed to decode"
                                                          : "no " + role + " layer") +
                                    ": rim not built");
            return;
        }
        if (ramp->placeholder) {
            out_.rim.color = {ramp->constant[0] / 255.0f, ramp->constant[1] / 255.0f,
                              ramp->constant[2] / 255.0f};
        } else {
            // Average of the brighter half of the texels (by channel sum).
            const ModelTextureCPU& t = *ramp->tex;
            const size_t n = static_cast<size_t>(t.width) * static_cast<size_t>(t.height);
            std::vector<std::pair<int, size_t>> order;
            for (size_t i = 0; i < n; ++i)
                order.push_back({t.rgba[i * 4] + t.rgba[i * 4 + 1] + t.rgba[i * 4 + 2], i});
            std::stable_sort(order.begin(), order.end(),
                             [](const auto& a, const auto& b) { return a.first > b.first; });
            const size_t keep = std::max<size_t>(1, n / 2);
            double sum[3] = {0, 0, 0};
            for (size_t k = 0; k < keep; ++k)
                for (size_t c = 0; c < 3; ++c) sum[c] += t.rgba[order[k].second * 4 + c];
            for (size_t c = 0; c < 3; ++c)
                out_.rim.color[c] = static_cast<float>(sum[c] / static_cast<double>(keep) / 255.0);
        }
        out_.rim.present = true;
        out_.rim.scroll = constant("voffset");

        const Channel ch = profile_.rimMaskChannel;
        if (ch != Channel::None) {
            out_.rim.maskSource = profile_.maskRole + "." + channel_name(ch);
            const Layer* mask = find({profile_.maskRole.c_str()});
            if (!mask) {
                out_.warnings.push_back((failed(profile_.maskRole.c_str())
                                             ? profile_.maskRole + " layer failed to decode"
                                             : "no " + profile_.maskRole + " layer") +
                                        ": rim gate (" + out_.rim.maskSource +
                                        ") unknown, the rim is ungated");
            } else if (mask->placeholder) {
                out_.rim.maskConstant = mask->constant[static_cast<size_t>(ch)] / 255.0f;
                mapped_.push_back(mask);
            } else {
                out_.rim.mask = grey_slot(*mask, ch);
                mapped_.push_back(mask);
            }
        }
        const std::string& gate = out_.rim.maskSource;
        std::string w = "rim ramp is a view-angle lookup, " +
                        (gate.empty() ? std::string("ramp(N.V, voffset)")
                                      : "ramp(N.V, " + gate + " + voffset) x " + gate) +
                        ": described in materials.json (rim), not mapped as emission";
        if (out_.rim.scroll) w += " (voffset " + std::to_string(*out_.rim.scroll) + ")";
        out_.warnings.push_back(std::move(w));
    }

    /// 77238: albedo = lerp(diffuse*mod*2, projector.rgb, w), w = smoothstep(prjfall.x,
    /// prjfall.y, f(N)) x saturate(2 * projector.a). The weight depends on the world
    /// normal, so the layer ships as its own map and the rest is described.
    void build_projector() {
        const std::string& role = profile_.projectorRole;
        if (role.empty()) return;
        const Layer* p = find({role.c_str()});
        if (!p) {
            out_.warnings.push_back((failed(role.c_str()) ? role + " layer failed to decode"
                                                          : "no " + role + " layer") +
                                    ": projector not built");
            return;
        }
        consumed_.push_back(p);
        if (p->placeholder)
            out_.projectorConstant = p->constant;
        else
            out_.projector = raw_slot(*p, role);
        // The note spells it `prjfall`; the MODL constant decodes as `prkfall` (2141433 mat 7).
        // Both stay: vec() compares the stored (decoded) names exactly, not through
        // castlemist::model::canonicalTokenName23, so real data only ever has `prkfall`;
        // `prjfall` is read for a material built by hand (the tests).
        auto fall = vec("prjfall");
        if (!fall) fall = vec("prkfall");
        if (fall) out_.projectorFalloff = std::array<float, 2>{(*fall)[0], (*fall)[1]};
        out_.warnings.push_back(
            "projector blends by world-up facing: not baked (described in materials.json "
            "(projector): weight = smoothstep(falloff constant (prjfall/prkfall)) x saturate(2a) "
            "of the projector layer)");
    }

    void build_extras() {
        // With a baseColorRole the diffuse is not colour (842652: a UV-offset map).
        if (!profile_.baseColorRole.empty() && diffuse_.real())
            out_.extras.push_back({"diffuse", profile_.diffuseUse, raw_slot(diffuse_, "diffuse")});
        for (const Layer& l : layers_) {
            if (std::find(mapped_.begin(), mapped_.end(), &l) != mapped_.end()) continue;
            const bool used = std::find(consumed_.begin(), consumed_.end(), &l) != consumed_.end();
            const std::string use = extra_use(l.role, profile_);
            if (l.usable() && l.placeholder && !used)
                out_.layerConstants.push_back({l.role, l.uv, {l.constant[0], l.constant[1], l.constant[2], l.constant[3]}});
            if (!l.real() || (used && use.empty())) continue;
            out_.extras.push_back({l.role, use, raw_slot(l, l.role)});
        }
    }

    /// Legendary weapons replace the glow with an animated effect castlemist
    /// cannot express as maps; its layers are already raw extras, so say so.
    void warn_animated_glow() {
        if (!profile_.animatedGlowLayers) return;
        std::string roles;
        for (const auto& x : out_.extras) roles += (roles.empty() ? "" : ", ") + x.role;
        out_.warnings.push_back("animated legendary glow is not mapped (profile '" +
                                profile_.name + "'): its layers are exported raw as extras" +
                                (roles.empty() ? std::string() : " (" + roles + ")"));
    }

    void warn_uvs() {
        auto check = [&](const char* name, const MapSlot& s) {
            if (!s.present) return;
            const std::string what =
                std::string(name) + " (" + s.source + ") uses UV" + std::to_string(s.uv);
            if (s.uv > 3)
                out_.warnings.push_back(what + ": Poiyomi textures read UV0-UV3 only");
            else if (s.uv >= 2)
                out_.warnings.push_back(what + ": check Poiyomi's UV choice");
        };
        check("baseColor", out_.baseColor);
        check("normal", out_.normal);
        check("packed", out_.packed);
        check("emissionMap", out_.emissionMap);
        check("emissionMask", out_.emissionMask);
        check("distortion", out_.distortion);
        check("decal", out_.decal);
        check("decalMask", out_.decalMask);
        check("alphaMask", out_.alphaMask);
        check("projector", out_.projector);
        check("rimMask", out_.rim.mask);
        for (const auto& x : out_.extras) check("extra", x.slot);
    }

    const ModelPreview& model_;
    const ModelMaterialCPU& mat_;
    const BlendInfo& blend_;
    const ShaderProfile& profile_;
    MaterialMaps out_;
    Layer diffuse_, normal_;
    const Layer* colourLayer_ = nullptr;  ///< the baseColorRole layer (may be a placeholder)
    std::vector<Layer> layers_;
    std::vector<const Layer*> consumed_;
    std::vector<const Layer*> mapped_;      ///< fully mapped layers: never an extra
    std::array<float, 3> emissionScale_ = {1, 1, 1};  ///< a uniform glowmask's scale
    bool emissionTaken_ = false;            ///< a glow source owns the emission slots
    bool decalGlowBake_ = false;            ///< emission is a decal glow: bake map x mask x colour
    std::vector<std::string> failedRoles_;  ///< roles of layers that failed to decode
    // By name (WP04): with set_use_derived_profiles a default match is an interned copy still named "default".
    const bool isDefault_ = profile_.name == "default";
    bool alphaIsOpacity_ = false;  ///< default profile, blended preset: alpha is opacity (I4)
    bool alphaUnused_ = false;     ///< default profile, uniform alpha: no shine data (R8)
};

}  // namespace

std::array<double, 3> glow_colour(const ModelPreview& model, int texIndex) {
    if (texIndex < 0 || texIndex >= static_cast<int>(model.textures.size())) return {1.0, 1.0, 1.0};
    return average_colour(model.textures[static_cast<size_t>(texIndex)]);
}

MaterialMaps build_material_maps(const ModelPreview& model, const ModelMaterialCPU& mat,
                                 const BlendInfo& blend, const ShaderProfile& profile) {
    return Builder(model, mat, blend, profile).run();
}

}  // namespace castlemist::exportgltf
