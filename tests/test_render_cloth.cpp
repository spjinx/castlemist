/// @file
/// @brief The "Cloth" toggle of the model view (render/cloth_bridge.cpp): a model's cloth is drawn at
///        rest from the start, moves when the toggle is on, takes nothing else with it, and is back
///        where it was when it is off.

#include "test_framework.h"

#include "castlemist/extract/cloth_mesh.h"
#include "castlemist/render/model_renderer.h"

#include <d3d11.h>
#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace r = castlemist::render;
namespace ex = castlemist::extract;

namespace {

constexpr int kSide = 96;

bool have_device() {
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        ID3D11Device* dev = nullptr;
        if (SUCCEEDED(D3D11CreateDevice(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr))) {
            dev->Release();
            return true;
        }
    }
    return false;
}

struct Renderer {
    HWND wnd = nullptr;
    bool up = false;
    ~Renderer() {
        r::set_mode(r::RenderMode::Full);
        r::set_show_grid(true);
        r::set_lod_side_by_side(false);
        if (up) r::shutdown();
        if (wnd) DestroyWindow(wnd);
    }
    void start() {
        if (!have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_render_cloth";
        RegisterClassA(&wc);   // fails harmlessly when already registered
        wnd = CreateWindowExA(0, wc.lpszClassName, "cloth test", WS_POPUP, 0, 0, kSide, kSide, nullptr, nullptr, wc.hInstance, nullptr);
        CHECK(wnd != nullptr);
        up = r::initialize(wnd);
        CHECK(up);
        r::set_mode(r::RenderMode::Plain);
        r::set_show_grid(false);
        r::set_gizmo_mode(r::GizmoMode::None);
    }
};

/// One frame's pixels.
std::string picture() {
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() / ("cm_test_render_cloth_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    r::save_screenshot(file.string().c_str());
    std::ifstream in(file, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    std::filesystem::remove(file);
    CHECK(bytes.size() > size_t(kSide) * kSide * 3);
    return bytes;
}

size_t different(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return a.size() + b.size();
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i) n += a[i] != b[i];
    return n;
}

/// A slanted sheet of @p n x @p n squares from x @p x0, one unit wide: the view opens looking along z,
/// which is down.
void sheet(float x0, float z0, int n, std::vector<GVertex>& v, std::vector<uint32_t>& idx) {
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            GVertex g{};
            g.px = x0 + float(i) / float(n);
            g.py = g.pz = z0 + float(j) / float(n);
            g.nz = -1.0f;
            v.push_back(g);
        }
    const uint32_t w = static_cast<uint32_t>(n) + 1;
    for (uint32_t j = 0; j + 1 < w; ++j)
        for (uint32_t i = 0; i + 1 < w; ++i) {
            const uint32_t a = j * w + i;
            idx.insert(idx.end(), {a, a + 1, a + w, a + 1, a + w + 1, a + w});
        }
}

/// A body and, beside it, cloth on the same material, pinned along its top edge. The body has few
/// vertices for its material and the cloth many: what the toggle once took for "the cloth replaces it".
ModelPreview body_and_cloth() {
    ModelPreview m;
    ModelMeshCPU body;
    sheet(-1.2f, -0.5f, 1, body.vertices, body.indices);
    body.vertexCount = 4;
    body.sourceIndex = 0;
    m.meshes.push_back(body);
    ClothPieceCPU p;
    sheet(0.2f, -0.5f, 6, p.vertices, p.indices);
    p.lockCount = 7;
    const auto link = [&](int a, int b, float rest) {
        ClothEdgeCPU e;
        e.a = static_cast<uint16_t>(a), e.b = static_cast<uint16_t>(b), e.rest = rest;
        p.edges.push_back(e);
    };
    for (int j = 0; j < 7; ++j)
        for (int i = 0; i < 7; ++i) {
            if (i < 6) link(j * 7 + i, j * 7 + i + 1, 1.0f / 6.0f);
            if (j < 6) link(j * 7 + i, j * 7 + i + 7, 1.41421356f / 6.0f);
        }
    m.clothPieces.push_back(p);
    ex::append_rest_cloth(m);
    m.radius = 1.4f;
    return m;
}

} // namespace

CM_TEST(render_cloth, it_moves_alone_and_comes_back) {
    Renderer view;
    view.start();
    const ModelPreview m = body_and_cloth();
    CHECK_EQ(m.meshes.size(), size_t(2));
    ModelPreview body = m;
    body.meshes.pop_back();
    body.clothPieces.clear();
    r::set_model(body);
    const std::string bodyOnly = picture();

    r::set_model(m);
    CHECK_EQ(r::submesh_count(), 2);
    CHECK_EQ(r::part_slot(1), uint32_t(ex::kClothPart));
    const std::string rest = picture();
    const size_t cloth = different(rest, bodyOnly);
    std::printf("    the cloth is %zu of %zu bytes\n", cloth, rest.size());
    CHECK(cloth > 500);   // there from the start

    r::set_cloth_wind(0.0f, 0.0f, 0.0f);
    r::set_cloth_enabled(true);
    CHECK(r::cloth_enabled());
    int verts = 0, locked = 0;
    float most = 0, mean = 0;
    r::cloth_stats(verts, locked, most, mean);
    CHECK_EQ(verts, 49);   // the piece, not the body
    CHECK_EQ(locked, 7);
    r::set_cloth_wind(400.0f, 0.0f, 0.0f);
    for (int i = 0; i < 90; ++i) r::render();
    r::cloth_stats(verts, locked, most, mean);
    std::printf("    moved by %.3f at most\n", most);
    CHECK(most > 0.01f);
    const std::string moving = picture();
    CHECK(different(moving, rest) > 100);

    // The part goes and comes while it moves; the body stays, though they share a material.
    r::set_part_shown(1, false);
    CHECK_EQ(different(picture(), bodyOnly), size_t(0));
    r::set_part_shown(1, true);
    r::set_part_shown(0, false);
    CHECK(different(picture(), bodyOnly) > 500);
    r::set_part_shown(0, true);

    r::set_cloth_enabled(false);
    r::set_cloth_wind(0.0f, 0.0f, 0.0f);
    CHECK_EQ(different(picture(), rest), size_t(0));
}

// A few models hold a piece's very surface as a plain mesh too: it would stay behind at rest.
CM_TEST(render_cloth, a_plain_copy_of_the_piece_is_not_left_behind) {
    Renderer view;
    view.start();
    ModelPreview m = body_and_cloth();
    r::set_model(m);
    const std::string rest = picture();
    ModelMeshCPU twin = m.meshes[1];
    twin.sourceIndex = 1;
    m.meshes.insert(m.meshes.begin() + 1, twin);
    r::set_model(m);
    CHECK_EQ(different(picture(), rest), size_t(0));
    r::set_cloth_enabled(true);
    r::set_part_shown(2, false);   // the cloth: with its copy gone too, only the body is left
    m.meshes.resize(1);
    const std::string hidden = picture();
    r::set_model(m);
    CHECK_EQ(different(hidden, picture()), size_t(0));
}
