/// @file
/// @brief The views' own HLSL, compiled once per process and ahead of time (detail/shader_compile.h).

#include "detail/shader_compile.h"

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
std::vector<Shader> g_shaders;  // some sixty: looked through one by one
size_t g_late = 0;              // those that compile_shader() was the first to ask for

Compiled compile(const ShaderText& t) {
    Compiled c;
    Microsoft::WRL::ComPtr<ID3DBlob> error;
    c.result = D3DCompile(t.source.data(), t.source.size(), nullptr, nullptr, nullptr, t.entry, t.target, 0, 0, &c.code, &error);
    if (FAILED(c.result) && error) OutputDebugStringA(static_cast<const char*>(error->GetBufferPointer()));
    return c;
}

/// The shader's result, now or later. @p ahead: on a thread of its own, else by whoever asks first.
std::shared_future<Compiled> shader(ShaderText text, bool ahead) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Shader& s : g_shaders)
        if (std::strcmp(s.text.entry, text.entry) == 0 && std::strcmp(s.text.target, text.target) == 0 &&
            s.text.source == text.source)
            return s.compiled;
    if (!ahead) ++g_late;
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

size_t shaders_made_late() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_late;
}

void compile_ahead(std::vector<ShaderText> texts) {
    for (ShaderText& t : texts) shader(std::move(t), true);
}

} // namespace castlemist::render
