/// @file
/// @brief The views' own HLSL, compiled once per process and ahead of time (detail/shader_compile.h).

#include "detail/shader_compile.h"

#include "castlemist/render/model_renderer.h"
#include "detail/shaders.h"

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <chrono>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>
#include <system_error>

namespace castlemist::render {
namespace {

struct Compiled {
    HRESULT result = E_FAIL;
    Microsoft::WRL::ComPtr<ID3DBlob> code;
};

struct Shader {
    ShaderText text;
    std::shared_future<Compiled> compiled;
};

std::mutex g_mutex;             // guards g_shaders, not the compiling
std::vector<Shader> g_shaders;  // some twenty: looked through one by one

Compiled compile(const ShaderText& t) {
    Compiled c;
    Microsoft::WRL::ComPtr<ID3DBlob> error;
    c.result = D3DCompile(t.source.data(), t.source.size(), nullptr, nullptr, nullptr, t.entry, t.target, 0, 0, &c.code, &error);
    return c;
}

/// The shader's result, now or later. @p ahead: on a thread of its own, else by whoever asks first.
std::shared_future<Compiled> shader(ShaderText text, bool ahead) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Shader& s : g_shaders)
        if (std::strcmp(s.text.entry, text.entry) == 0 && std::strcmp(s.text.target, text.target) == 0 &&
            s.text.source == text.source)
            return s.compiled;
    const auto work = [text] { return compile(text); };
    std::shared_future<Compiled> f;
    try {
        f = std::async(ahead ? std::launch::async : std::launch::deferred, work).share();
    } catch (const std::system_error&) {   // no thread to be had
        f = std::async(std::launch::deferred, work).share();
    }
    g_shaders.push_back({std::move(text), f});
    return f;
}

} // namespace

HRESULT compile_shader(std::string_view source, const char* entry, const char* target, ID3DBlob** code) {
    const auto f = shader({std::string(source), entry, target}, false);
    const Compiled& c = f.get();
    if (FAILED(c.result)) {   // not kept: the next one to ask tries again
        std::lock_guard<std::mutex> lock(g_mutex);
        std::erase_if(g_shaders, [&](const Shader& s) {
            return std::strcmp(s.text.entry, entry) == 0 && std::strcmp(s.text.target, target) == 0 && s.text.source == source &&
                   s.compiled.wait_for(std::chrono::seconds(0)) == std::future_status::ready && FAILED(s.compiled.get().result);
        });
        return c.result;
    }
    return c.code.CopyTo(code);
}

void compile_ahead(std::vector<ShaderText> texts) {
    for (ShaderText& t : texts) shader(std::move(t), true);
}

void prepare_shaders() {
    const std::string glass = std::string(shaders::kModel) + shaders::kGlass;
    std::vector<ShaderText> texts = {
        {shaders::kModel, "VSMain", "vs_5_0"},         {shaders::kModel, "PSMain", "ps_5_0"},
        {shaders::kPost, "VSPost", "vs_5_0"},          {shaders::kPost, "PSPost", "ps_5_0"},
        {shaders::kPost, "PSBehind", "ps_5_0"},        {shaders::kLine, "VSLine", "vs_5_0"},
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
