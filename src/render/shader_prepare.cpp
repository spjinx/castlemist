/// @file
/// @brief The model view's shaders, compiled ahead of time (castlemist/render/model_renderer.h).

#include "castlemist/render/model_renderer.h"

#include "detail/shader_compile.h"
#include "detail/shaders.h"

#include <string>
#include <utility>
#include <vector>

namespace castlemist::render {

void prepare_shaders() {
    const std::string glass = std::string(shaders::kModel) + shaders::kGlass;
    std::vector<ShaderText> texts = {
        {shaders::kModel, "VSMain", "vs_5_0"},         {shaders::kModel, "PSMain", "ps_5_0"},
        {shaders::kPost, "VSPost", "vs_5_0"},          {shaders::kPost, "PSPost", "ps_5_0"},
        {shaders::kPost, "PSBehind", "ps_5_0"},        {shaders::kPost, "PSDepth", "ps_5_0"},
        {shaders::kPost, "PSStands", "ps_5_0"},
        {shaders::kLine, "VSLine", "vs_5_0"},
        {shaders::kLine, "PSLine", "ps_5_0"},          {shaders::kHighlight, "VSHighlight", "vs_5_0"},
        {shaders::kHighlight, "PSHighlight", "ps_5_0"}, {shaders::kGizmo, "VSGiz", "vs_5_0"},
        {shaders::kGizmo, "PSGiz", "ps_5_0"},          {glass, "VSGlass", "vs_5_0"},
        {glass, "PSGlass", "ps_5_0"},                  {shaders::kNormalGBuffer, "VSNrm", "vs_5_0"},
        {shaders::kNormalGBuffer, "PSNrm", "ps_5_0"},  {shaders::kLightAccum, "VSFS", "vs_5_0"},
        {shaders::kLightAccum, "PSLight", "ps_5_0"},   {shaders::kParticle, "VSPart", "vs_5_0"},
        {shaders::kParticle, "PSPart", "ps_5_0"},      {shaders::kParticle, "PSPartStraight", "ps_5_0"},
    };
    for (ShaderText& t : gfx::shader_texts()) texts.push_back(std::move(t));
    compile_ahead(std::move(texts));
}

} // namespace castlemist::render
