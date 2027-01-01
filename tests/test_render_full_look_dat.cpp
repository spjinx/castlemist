/// @file
/// @brief A hologram of the game shows in the Full look as it does in the game's own shader. Needs GW2_TEST_DAT.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/photo.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace r = castlemist::render;

namespace {

constexpr int kSide = 300;

/// How many points of the picture are not the backdrop.
size_t shown(r::RenderMode mode) {
    r::set_mode(mode);
    std::string error;
    auto shot = r::PhotoShot::begin(kSide, kSide, false, 1, error);
    CHECK(shot != nullptr);
    while (!shot->done()) CHECK(shot->step());
    const r::PhotoPixels p = r::resolve_photo(shot->take());
    size_t n = 0;
    for (size_t i = 0; i + 3 < p.rgba.size(); i += 4) {
        int apart = 0;
        for (size_t k = 0; k < 3; ++k) apart = std::max(apart, std::abs(int(p.rgba[i + k]) - int(p.rgba[k])));   // the corner is empty
        n += apart > 9;
    }
    return n;
}

}  // namespace

CM_TEST(full_look, a_hologram_shows_as_much_as_in_the_shader_look) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !*path || ::castlemist::test::gate_data_free()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!::castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    HWND wnd = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, kSide, kSide, nullptr, nullptr, nullptr, nullptr);
    if (!r::initialize(wnd)) SKIP_NO_DEVICE("no D3D11 device");
    r::on_resize(kSide, kSide);
    r::set_time_pin(1.0f);
    for (uint32_t file : {2163020u, 64904u}) {   // Holographic Dawn, and a staff of light with the same shader
        const auto m = load_model_by_fileid(dat, file, ModelLoadOptions{});
        CHECK(m != nullptr);
        r::set_model(*m);
        r::set_show_effects(false);
        const size_t full = shown(r::RenderMode::Full), shader = shown(r::RenderMode::GameShader);
        std::printf("    %u: %zu points in Full, %zu in Shader\n", file, full, shader);
        CHECK(shader > 500);
        CHECK(full * 10 > shader * 9);
        CHECK(full * 10 < shader * 11);
    }
    r::set_time_pin(-1.0f);
    r::set_mode(r::RenderMode::Full);
    r::set_show_effects(true);
    r::shutdown();
    DestroyWindow(wnd);
}
