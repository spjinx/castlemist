#include "castlemist/ripper/shader_dye.h"

#include "castlemist/extract/see_through.h"

#include <algorithm>
#include <cstring>
#include <tuple>

namespace castlemist::ripper {
namespace {

bool is_dye_uniform(const std::string& name) {
    for (const auto& ch : kDyeUniforms)
        for (const char* n : ch)
            if (name == n) return true;
    return false;
}

bool declares_dyes(const ModelMaterialCPU& m) {
    for (const auto& [name, v] : m.namedConstantVectors)
        if (is_dye_uniform(name)) return true;
    return false;
}

const ModelMaterialCPU::ExtraTexture* dye_mask(const ModelMaterialCPU& m) {
    for (const auto& e : m.extraTextures)
        if (e.role == "dyemask") return &e;
    return nullptr;
}

bool identity(const ShaderUniforms& u) {
    for (int ch = 0; ch < 4; ++ch)
        for (int row = 0; row < 3; ++row) {
            auto it = u.find(kDyeUniforms[ch][row]);
            if (it == u.end()) continue;
            for (int k = 0; k < 4; ++k)
                if (it->second[static_cast<size_t>(k)] != (k == row ? 1.0f : 0.0f)) return false;
        }
    return true;
}

// The game has two pixel shader forms, and the order of the uniforms tells them apart: channel by
// channel (a b c, d e f, ...) dyes one after the other, row by row (a d g l, b e h m, ...) averages.
// Every dyed shader of the archive follows this (docs/research/gw2-proofs-materials.md).
bool averaged(const GameMaterial& g) {
    int a = -1, b = -1, d = -1;
    for (const GameShaderUniform& u : g.psUniforms) {
        if (u.name == kDyeUniforms[0][0]) a = u.byteOff;
        if (u.name == kDyeUniforms[0][1]) b = u.byteOff;
        if (u.name == kDyeUniforms[1][0]) d = u.byteOff;
    }
    return a >= 0 && b >= 0 && d >= 0 && d < b;
}

// The diffuse with the dyes applied through the mask, as the material's pixel shader does it.
// Channels 1 and 2 dye the texel, 3 and 4 what those two made of it; or (@p average) all four dye
// the texel and the mask weighs them. The mask is sampled nearest at the same UV (it can be
// smaller than the diffuse).
ModelTextureCPU bake(const ModelTextureCPU& diffuse, const ModelTextureCPU& mask, const ShaderUniforms& u, bool average) {
    ModelTextureCPU out = diffuse;
    std::array<DyeRows, 4> rows{};
    for (size_t ch = 0; ch < 4; ++ch)
        for (size_t row = 0; row < 3; ++row) {
            auto it = u.find(kDyeUniforms[ch][row]);
            std::array<float, 4> v{};
            v[row] = 1;
            rows[ch][row] = it == u.end() ? v : it->second;
        }
    const int w = diffuse.width, h = diffuse.height;
    for (int y = 0; y < h; ++y) {
        const int my = y * mask.height / h;
        for (int x = 0; x < w; ++x) {
            const int mx = x * mask.width / w;
            const uint8_t* mk = mask.rgba.data() + (static_cast<size_t>(my) * mask.width + mx) * 4;
            uint8_t* px = out.rgba.data() + (static_cast<size_t>(y) * w + x) * 4;
            const float base[3] = {px[0] / 255.0f, px[1] / 255.0f, px[2] / 255.0f};
            float c[3] = {base[0], base[1], base[2]}, from[3] = {base[0], base[1], base[2]};
            const float sum = (mk[0] + mk[1] + mk[2] + mk[3]) / 255.0f;
            const float share = average && sum > 1 ? 1 / sum : 1;
            for (size_t ch = 0; ch < 4; ++ch) {
                if (ch == 2 && !average) std::copy(c, c + 3, from);
                const float wgt = mk[ch] / 255.0f * share;
                if (wgt <= 0) continue;
                for (size_t i = 0; i < 3; ++i) {
                    const auto& r = rows[ch][i];
                    const float d = r[0] * from[0] + r[1] * from[1] + r[2] * from[2] + r[3];
                    c[i] += (d - (average ? base[i] : c[i])) * wgt;
                }
            }
            for (int i = 0; i < 3; ++i)
                px[i] = static_cast<uint8_t>(std::clamp(c[i] * 255.0f + 0.5f, 0.0f, 255.0f));
        }
    }
    return out;
}

} // namespace

DyeRows dye_shader_rows(const ColorMatrix& m) {
    // m maps (b, g, r, 1) in 0..255 to (b', g', r'). Output row i (RGB) is m's
    // row 2-i; input column j (RGB) is m's column 2-j.
    DyeRows r{};
    for (int i = 0; i < 3; ++i) {
        const auto& src = m[static_cast<size_t>(2 - i)];
        for (int j = 0; j < 3; ++j) r[static_cast<size_t>(i)][static_cast<size_t>(j)] = static_cast<float>(src[static_cast<size_t>(2 - j)]);
        r[static_cast<size_t>(i)][3] = static_cast<float>(src[3] / 255.0);
    }
    return r;
}

bool has_shader_dyes(const ModelPreview& model) {
    return std::any_of(model.materials.begin(), model.materials.end(), declares_dyes);
}

std::array<bool, 4> shader_dye_channels(const ModelPreview& model) {
    std::array<bool, 4> used{};
    for (const ModelMaterialCPU& m : model.materials) {
        const auto* e = declares_dyes(m) ? dye_mask(m) : nullptr;
        if (!e || e->texIndex < 0 || e->texIndex >= static_cast<int>(model.textures.size())) continue;
        const auto& px = model.textures[static_cast<size_t>(e->texIndex)].rgba;
        for (size_t i = 0; i + 3 < px.size(); i += 4)
            for (size_t ch = 0; ch < 4; ++ch)
                if (px[i + ch] > 8) used[ch] = true;
    }
    return used;
}

ShaderUniforms shader_dye_uniforms(const std::array<std::optional<ColorMatrix>, 4>& dyes) {
    ShaderUniforms u;
    for (size_t ch = 0; ch < 4; ++ch) {
        DyeRows rows{};
        if (dyes[ch]) rows = dye_shader_rows(*dyes[ch]);
        else
            for (size_t row = 0; row < 3; ++row) rows[row][row] = 1;
        for (size_t row = 0; row < 3; ++row) u[kDyeUniforms[ch][row]] = rows[row];
    }
    return u;
}

int set_shader_dyes(ModelPreview& model, const ModelPreview& pristine, const ShaderUniforms& uniforms,
                    std::vector<uint32_t>* later) {
    if (later) later->clear();
    model.textures = pristine.textures;
    model.materials = pristine.materials;
    model.gameMaterials = pristine.gameMaterials;

    // Shader mode: rewrite (or add) the constant at each dye uniform's offset.
    const auto dye = [&uniforms](GameMaterial& g) {
        bool any = false;
        for (const GameShaderUniform& un : g.psUniforms) {
            auto it = uniforms.find(un.name);
            if (it == uniforms.end()) continue;
            any = true;
            auto c = std::find_if(g.psConsts.begin(), g.psConsts.end(),
                                  [&](const GameConstOverride& o) { return o.byteOff == un.byteOff; });
            if (c == g.psConsts.end()) c = g.psConsts.insert(g.psConsts.end(), GameConstOverride{un.byteOff, {}});
            std::memcpy(c->value, it->second.data(), sizeof c->value);
        }
        return any;
    };
    for (GameMaterial& g : model.gameMaterials) dye(g);

    // Full mode: a dyed copy of each (diffuse, dyemask) pair, shared by the
    // materials that use the same pair the same way. As authored needs no copy.
    const bool authored = identity(uniforms);
    std::map<std::tuple<int, int, bool>, int> baked;
    int changed = 0;
    for (size_t at = 0; at < model.materials.size(); ++at) {
        ModelMaterialCPU& m = model.materials[at];
        if (!declares_dyes(m)) continue;
        ++changed;
        const auto* e = dye_mask(m);
        const int n = static_cast<int>(model.textures.size());
        if (authored || !e || m.diffuseTex < 0 || m.diffuseTex >= n || e->texIndex < 0 || e->texIndex >= n ||
            e->uvIndex != m.diffuseUv)
            continue;
        const bool average = at < model.gameMaterials.size() && averaged(model.gameMaterials[at]);   // parallel lists
        const auto key = std::make_tuple(m.diffuseTex, e->texIndex, average);
        auto it = baked.find(key);
        if (it == baked.end()) {
            const ModelTextureCPU& d = model.textures[static_cast<size_t>(m.diffuseTex)];
            const ModelTextureCPU& k = model.textures[static_cast<size_t>(e->texIndex)];
            if (d.rgba.size() < static_cast<size_t>(d.width) * d.height * 4 ||
                k.rgba.size() < static_cast<size_t>(k.width) * k.height * 4 || k.width <= 0 || k.height <= 0)
                continue;
            ModelTextureCPU dyed = bake(d, k, uniforms, average);
            dyed.fileId = 0;   // no longer the file: exporters share textures by fileId
            model.textures.push_back(std::move(dyed));
            it = baked.emplace(key, static_cast<int>(model.textures.size()) - 1).first;
        }
        m.diffuseTex = it->second;
        m.namedConstants.emplace_back("dyebaked", 1.0f);
    }
    // A see-through surface is a picture of what those shaders draw: made again with the dyes.
    if (!authored)
        for (size_t i = 0; i < model.materials.size(); ++i) {
            ModelMaterialCPU& m = model.materials[i];
            if (m.surfaceTex < 0 || !m.seeThrough) continue;
            auto dyed = std::make_shared<GameMaterial>(*m.seeThrough);
            if (!dye(*dyed)) continue;
            m.seeThrough = std::move(dyed);
            if (later) later->push_back(static_cast<uint32_t>(i));
            else castlemist::extract::bake_surface(model, i);
        }
    return changed;
}

ShaderUniforms manifest_dye_uniforms(const std::vector<character::ManifestDye>& dyes) {
    std::array<std::optional<ColorMatrix>, 4> channels;
    for (const character::ManifestDye& d : dyes)
        if (d.slot >= 0 && d.slot < 4 && d.shift) channels[static_cast<size_t>(d.slot)] = dye_matrix(*d.shift);
    return shader_dye_uniforms(channels);
}

void apply_manifest_dyes(ModelPreview& model, const std::vector<character::ManifestDye>& dyes) {
    if (dyes.empty() || !has_shader_dyes(model)) return;
    ModelPreview pristine;   // what set_shader_dyes starts from; not the meshes and clips
    pristine.textures = model.textures;
    pristine.materials = model.materials;
    pristine.gameMaterials = model.gameMaterials;
    set_shader_dyes(model, pristine, manifest_dye_uniforms(dyes));
}

} // namespace castlemist::ripper
