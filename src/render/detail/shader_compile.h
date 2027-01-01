/// @file
/// @brief The views' own HLSL, compiled once per process and, at the start, ahead of time.
///
/// Compiling the model view's shaders takes about half a second in all, and the view is made
/// on the window's thread. prepare_shaders() (model_renderer.h) starts them on other threads
/// before the window exists; compile_shader() then only takes what is ready, and a second
/// view of the same kind compiles nothing. The map view starts its own while it makes its device.

#pragma once

#include <d3dcommon.h>

#include <string>
#include <string_view>
#include <vector>

namespace castlemist::render {

struct ShaderText {
    std::string source;
    const char* entry;
    const char* target;
};

/// How many shaders compile_shader() was the first to ask for so far: nobody had them made ahead.
size_t shaders_made_late();

/// D3DCompile of @p source without defines, includes or flags. Any thread.
HRESULT compile_shader(std::string_view source, const char* entry, const char* target, ID3DBlob** code);

/// Starts compiling @p texts on other threads. Those already known are left alone.
void compile_ahead(std::vector<ShaderText> texts);

} // namespace castlemist::render

namespace castlemist::gfx {
/// The picture view's shaders, for prepare_shaders().
std::vector<render::ShaderText> shader_texts();
} // namespace castlemist::gfx
