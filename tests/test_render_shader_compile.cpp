/// @file
/// @brief The views' shaders compiled ahead of time are the ones compiled in place.

#include "test_framework.h"
#include "render_view_device.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/world_view.h"
#include "detail/shader_compile.h"
#include "detail/shaders.h"

#include <cstring>
#include <d3d11.h>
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

// A shader nobody made ahead stops the window while it compiles: 0.1 to 0.5 seconds each.
CM_TEST(shader_compile, a_new_view_of_a_map_finds_all_its_shaders_made_ahead) {
    Microsoft::WRL::ComPtr<ID3D11Device> dev;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (!dev) SKIP_NO_DEVICE("no WARP device");
    const size_t before = r::shaders_made_late();
    r::WorldView v;
    CHECK(v.create_offscreen(dev.Get(), ctx.Get(), 64, 64));   // with the pass for who walks on the map
    CHECK_EQ(r::shaders_made_late(), before);
}
