/// @file
/// @brief The textures of a model (detail/model_textures.h).

#include "detail/model_textures.h"

#include "detail/cinematic_scene.h"

#include "castlemist/render/stage_fx.h"

#include <algorithm>

namespace castlemist::ui {

std::vector<uint32_t> model_texture_files(const ModelPreview& m) {
    std::vector<uint32_t> out = shell::cine_diffuse_files(m);
    const auto add = [&](uint32_t id) {
        if (id && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    };
    for (const uint32_t id : castlemist::render::stage_effect_textures(m)) add(id);
    for (const GameMaterial& gm : m.gameMaterials)
        for (const GameSamplerCPU& s : gm.samplers)
            if (s.global == 0 && s.gameTex >= 0 && static_cast<size_t>(s.gameTex) < m.textures.size()) add(m.textures[static_cast<size_t>(s.gameTex)].fileId);
    return out;
}

ModelTextures own_model_textures(ModelPreview& m, uint32_t& next, int most) {
    ModelTextures out;
    for (ModelTextureCPU& t : m.textures) {
        if (t.rgba.empty() || t.width <= 0 || t.height <= 0) continue;
        auto made = std::make_shared<CappedTexture>();
        if (!cap_texture(std::move(t.rgba), t.width, t.height, most, *made)) continue;
        t.rgba.clear();
        t.fileId = made->fileId = next++;
        made->isNormal = t.isNormal;
        made->hasCutout = t.hasCutout;
        out.push_back(std::move(made));
    }
    return out;
}

}   // namespace castlemist::ui
