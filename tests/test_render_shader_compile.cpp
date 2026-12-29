/// @file
/// @brief The views' shaders compiled ahead of time are the ones compiled in place.

#include "test_framework.h"

#include "castlemist/render/model_renderer.h"
#include "detail/shader_compile.h"
#include "detail/shaders.h"

#include <cstring>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace r = castlemist::render;
using Blob = Microsoft::WRL::ComPtr<ID3DBlob>;

namespace {

bool same(const Blob& a, const Blob& b) {
    return a && b && a->GetBufferSize() == b->GetBufferSize() &&
           std::memcmp(a->GetBufferPointer(), b->GetBufferPointer(), a->GetBufferSize()) == 0;
}

} // namespace

CM_TEST(shader_compile, ahead_of_time_gives_the_same_code) {
    r::prepare_shaders();
    r::prepare_shaders();   // a second call starts nothing
    for (const auto& [entry, target] : {std::pair{"VSMain", "vs_5_0"}, std::pair{"PSMain", "ps_5_0"}}) {
        Blob here, error, ahead, again;
        CHECK(SUCCEEDED(D3DCompile(r::shaders::kModel, std::strlen(r::shaders::kModel), nullptr, nullptr, nullptr, entry, target,
                                     0, 0, &here, &error)));
        CHECK(SUCCEEDED(r::compile_shader(r::shaders::kModel, entry, target, &ahead)));
        CHECK(same(here, ahead));
        CHECK(SUCCEEDED(r::compile_shader(r::shaders::kModel, entry, target, &again)));
        CHECK(again.Get() == ahead.Get());   // compiled once
    }
}

CM_TEST(shader_compile, a_shader_that_does_not_compile_says_so) {
    Blob code;
    CHECK(FAILED(r::compile_shader("nonsense", "VSMain", "vs_5_0", &code)));
    CHECK(FAILED(r::compile_shader("nonsense", "VSMain", "vs_5_0", &code)));
    CHECK_FALSE(static_cast<bool>(code));
}
