/// @file
/// @brief The single-model view's LOD levels and side-by-side row (render/lod_view.cpp) on a
///        synthetic model with both stand-in kinds: which submeshes each level draws, and what
///        reaches the screen alone and side by side; and the colour-by legend
///        (render/debug_view.cpp) for one level and for the row.
///
/// Public API only: in the DLL build the test executable has its own copies of the renderer's
/// inline state (detail/state.h), so it reads the frame through save_screenshot.

#include "test_framework.h"

#include "castlemist/extract/model_lod_view.h"
#include "castlemist/render/model_renderer.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <windows.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace r = castlemist::render;
namespace lv = castlemist::extract;

namespace {

GVertex vertex(float x, float y, float z, float nx, float ny, float nz) {
    GVertex v{};
    v.px = x; v.py = y; v.pz = z;
    v.nx = nx; v.ny = ny; v.nz = nz;
    return v;
}

/// A square facing the camera (-z), half-size @p half, centred on the origin, with @p lodSets
/// extra index sets: LOD 1 is its lower-right triangle (a different silhouette from LOD 0),
/// any further set the same triangle.
ModelMeshCPU square(float half, uint32_t flags, int lodSets) {
    ModelMeshCPU m;
    const float xy[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (const auto& p : xy) m.vertices.push_back(vertex(p[0] * half, p[1] * half, 0.0f, 0.0f, 0.0f, -1.0f));
    m.indices = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < lodSets; ++k) m.lodIndices.push_back({0, 1, 2});
    m.vertexCount = 4;
    m.meshFlags = flags;
    return m;
}

/// Two ordinary meshes (one with a LOD1 set), a flag-4 and a flag-1 stand-in, as 3132869 has.
/// Along the frame's centre row each level has its own width: LOD 0 the 1.0 square (2.0),
/// LOD 1 the triangle's right half plus the 0.2 square (1.2), the 0.4 far stand-in (0.8),
/// the 0.2 far stand-in 2 (0.4). LOD 1 drawn with LOD 0's range would be as wide as LOD 0.
ModelPreview model_with_stand_ins() {
    ModelPreview m;
    m.meshes.push_back(square(1.0f, 0, 1));
    m.meshes.push_back(square(0.2f, 0, 0));
    m.meshes.push_back(square(0.4f, lv::kMeshFlagLodProxy, 0));
    m.meshes.push_back(square(0.2f, lv::kMeshFlagLodProxy2, 0));
    m.radius = std::sqrt(2.0f);
    return m;
}

/// A box of half-extents @p h about the origin with a LOD 1 set equal to its LOD 0: two levels
/// that draw the same triangles.
ModelPreview box(const float h[3]) {
    ModelMeshCPU m;
    const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int f = 0; f < 6; ++f) {
        const int a = (f / 2 + 1) % 3, b = (f / 2 + 2) % 3, c = f / 2;
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (int k = 0; k < 4; ++k) {
            float p[3];
            p[c] = n[f][c] * h[c];
            p[a] = (k & 1) ? h[a] : -h[a];
            p[b] = (k & 2) ? h[b] : -h[b];
            m.vertices.push_back(vertex(p[0], p[1], p[2], n[f][0], n[f][1], n[f][2]));
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base + 1, base + 3, base + 2});
    }
    m.lodIndices.push_back(m.indices);
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    ModelPreview mp;
    mp.meshes.push_back(std::move(m));
    mp.radius = std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
    return mp;
}

/// A slender box along x (half-extents 1, 0.25, 0.25) with a LOD 1 set: two levels with depth.
ModelPreview slender_box() {
    const float h[3] = {1.0f, 0.25f, 0.25f};
    return box(h);
}

std::vector<uint8_t> compile(const char* src, const char* entry, const char* target) {
    Microsoft::WRL::ComPtr<ID3DBlob> b, err;
    if (FAILED(D3DCompile(src, std::strlen(src), "test", nullptr, nullptr, entry, target, 0, 0, &b, &err))) return {};
    const uint8_t* p = static_cast<const uint8_t*>(b->GetBufferPointer());
    return std::vector<uint8_t>(p, p + b->GetBufferSize());
}

// A usable "game" material: the VS takes WorldViewProjection (bgfx layout, see
// test_render_world_game.cpp); the PS reads the deferred light buffer at its own pixel and at
// pixel (1, 1), where nothing is drawn. Pure green where they differ -- the light pre-pass lit
// this pixel -- and pure red where they do not, which is every pixel without the pre-pass: the
// light slot then holds a 1 x 1 stand-in, and Load reads 0 past its one texel, at both places.
// Neither colour is anything the reconstruction shader draws an untextured mesh in.
const char* const kGameVS =
    "cbuffer U : register(b0) { float4x4 WorldViewProjection; };\n"
    "float4 VSMain(float3 p : POSITION) : SV_Position { return mul(float4(p, 1.0), WorldViewProjection); }\n";
const char* const kGamePS =
    "Texture2D gLight : register(t14);\n"
    "float4 PSMain(float4 pos : SV_Position) : SV_Target {\n"
    "    float4 l = gLight.Load(int3(int2(pos.xy), 0));\n"
    "    float4 b = gLight.Load(int3(1, 1, 0));\n"
    "    float d = any(abs(l - b) > 0.004) ? 1.0 : 0.0;\n"
    "    return float4(1.0 - d, d, 0.0, 1.0);\n"
    "}\n";

/// model_with_stand_ins with every mesh on one usable game material (kGameVS / kGamePS, the
/// light buffer at slot 14).
ModelPreview game_model_with_stand_ins() {
    ModelPreview m = model_with_stand_ins();
    GameMaterial g;
    g.index = 0;
    g.ok = true;
    g.vsDXBC = compile(kGameVS, "VSMain", "vs_5_0");
    g.psDXBC = compile(kGamePS, "PSMain", "ps_5_0");
    g.vsUniforms = {{"WorldViewProjection", 4, 0, 0, 4}};
    GameSamplerCPU s;
    s.slot = 14;
    s.global = 1;   // the deferred light buffer (gSs14)
    g.samplers = {s};
    m.gameMaterials.push_back(std::move(g));
    return m;
}

/// True when this machine has a D3D11 device, hardware or WARP (render::initialize tries both).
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

HWND hidden_window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_lod_view";
    RegisterClassA(&wc);   // fails harmlessly when already registered
    return CreateWindowExA(0, wc.lpszClassName, "lod_view test", WS_POPUP, 0, 0, w, h, nullptr, nullptr,
                           wc.hInstance, nullptr);
}

/// The model renderer on a hidden window. The device is probed first: only a machine without
/// one skips. With a device, a window or renderer that does not come up fails.
struct Renderer {
    HWND wnd = nullptr;
    bool up = false;
    int w, h;
    Renderer(int width, int height) : w(width), h(height) {}
    ~Renderer() {
        r::set_color_by(r::ColorBy::Off);
        r::set_lod_side_by_side(false);
        r::set_mode(r::RenderMode::Full);
        r::set_gizmo_mode(r::GizmoMode::Translate);
        r::set_show_grid(true);
        r::reset_view();
        r::reset_object_transform();
        if (up) r::shutdown();
        if (wnd) DestroyWindow(wnd);
    }
    void start() {
        if (!have_device()) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
        wnd = hidden_window(w, h);
        CHECK(wnd != nullptr);
        up = r::initialize(wnd);
        CHECK(up);
    }
};

std::vector<bool> visible() {
    std::vector<bool> v;
    for (int i = 0; i < r::submesh_count(); ++i) v.push_back(r::submesh_visible(i));
    return v;
}

/// A rendered frame (save_screenshot draws one), read back through this process's own
/// temporary folder so concurrent test processes never share a file.
struct Frame {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;   // top-down, 3 bytes per pixel
    const uint8_t* at(int x, int y) const { return rgb.data() + (size_t(y) * size_t(w) + size_t(x)) * 3; }
    /// Not the background, taken from the top-left pixel (nothing in these tests reaches it).
    bool covered(int x, int y) const {
        const uint8_t* p = at(x, y);
        const uint8_t* b = at(0, 0);
        return std::abs(p[0] - b[0]) > 3 || std::abs(p[1] - b[1]) > 3 || std::abs(p[2] - b[2]) > 3;
    }
    std::vector<bool> row(int y) const {
        std::vector<bool> out;
        for (int x = 0; x < w; ++x) out.push_back(covered(x, y));
        return out;
    }
    /// True per column where any pixel is covered.
    std::vector<bool> columns() const {
        std::vector<bool> out(size_t(w), false);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (covered(x, y)) out[size_t(x)] = true;
        return out;
    }
    bool border_touched() const {
        for (int x = 0; x < w; ++x)
            if (covered(x, 0) || covered(x, h - 1)) return true;
        for (int y = 0; y < h; ++y)
            if (covered(0, y) || covered(w - 1, y)) return true;
        return false;
    }
};

Frame grab() {
    Frame f;
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("cm_test_lod_view_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    static int n = 0;
    const std::filesystem::path path = dir / (std::to_string(n++) + ".bmp");
    r::save_screenshot(path.string().c_str());
    std::vector<uint8_t> bmp;
    if (FILE* fp = std::fopen(path.string().c_str(), "rb")) {
        uint8_t buf[4096];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof buf, fp)) > 0) bmp.insert(bmp.end(), buf, buf + got);
        std::fclose(fp);
    }
    std::filesystem::remove_all(dir, ec);
    if (bmp.size() < 54) return f;
    int32_t w = 0, h = 0;
    std::memcpy(&w, bmp.data() + 18, 4);
    std::memcpy(&h, bmp.data() + 22, 4);
    const size_t stride = (size_t(w) * 3 + 3) & ~size_t(3);
    if (w <= 0 || h <= 0 || bmp.size() < 54 + stride * size_t(h)) return f;
    f.w = w;
    f.h = h;
    f.rgb.resize(size_t(w) * size_t(h) * 3);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = bmp.data() + 54 + stride * size_t(h - 1 - y);   // bottom-up BGR
        for (int x = 0; x < w; ++x) {
            uint8_t* d = f.rgb.data() + (size_t(y) * size_t(w) + size_t(x)) * 3;
            d[0] = src[x * 3 + 2]; d[1] = src[x * 3 + 1]; d[2] = src[x * 3 + 0];
        }
    }
    return f;
}

/// The runs of covered pixels along @p row, left to right: {first, width}.
struct Run { int at, width; };
std::vector<Run> runs(const std::vector<bool>& row) {
    std::vector<Run> out;
    for (size_t i = 0; i < row.size(); ++i) {
        if (!row[i]) continue;
        if (i == 0 || !row[i - 1]) out.push_back({int(i), 0});
        ++out.back().width;
    }
    return out;
}

bool any_in(const std::vector<bool>& row, double from, double to) {
    for (size_t i = size_t(from * row.size()); i < size_t(to * row.size()) && i < row.size(); ++i)
        if (row[i]) return true;
    return false;
}

/// The four level copies along the centre row: strictly narrower left to right (LOD 0, LOD 1,
/// far stand-in, far stand-in 2), so a stale range or a level out of order fails.
void check_level_row(const std::vector<bool>& row) {
    const std::vector<Run> w = runs(row);
    CHECK_EQ(w.size(), size_t(4));
    CHECK(w[0].width > w[1].width + 4);   // LOD 1: its own triangle, not LOD 0's square
    CHECK(w[1].width > w[2].width + 2);
    CHECK(w[2].width > w[3].width + 2);
}

} // namespace

// A loaded model shows LOD 0 alone: the ordinary meshes, neither stand-in; each stand-in level
// shows only its own stand-in; the stand-ins' submesh labels say so.
CM_TEST(lod_view, levels_show_one_set_of_meshes) {
    Renderer rr(320, 240);
    rr.start();
    r::set_model(model_with_stand_ins());
    CHECK_EQ(r::submesh_count(), 4);
    CHECK_EQ(r::lod_level_count(), 4);
    CHECK_EQ(std::string(r::lod_level_label(0)), std::string("LOD 0"));
    CHECK_EQ(std::string(r::lod_level_label(1)), std::string("LOD 1"));
    CHECK_EQ(std::string(r::lod_level_label(2)), std::string("Far stand-in"));
    CHECK_EQ(std::string(r::lod_level_label(3)), std::string("Far stand-in 2"));
    CHECK_EQ(r::lod_level(), 0);
    CHECK(visible() == std::vector<bool>({true, true, false, false}));
    CHECK(std::string(r::submesh_label(2)).find("far stand-in") != std::string::npos);
    CHECK(std::string(r::submesh_label(3)).find("far stand-in 2") != std::string::npos);
    CHECK(std::string(r::submesh_label(0)).find("stand-in") == std::string::npos);

    r::set_lod_level(1);
    CHECK(visible() == std::vector<bool>({true, true, false, false}));
    CHECK_EQ(r::submesh_lod(0), 1);   // its LOD1 set
    CHECK_EQ(r::submesh_lod(1), 0);   // no LOD1: its own LOD0
    r::set_lod_level(2);
    CHECK(visible() == std::vector<bool>({false, false, true, false}));
    r::set_lod_level(3);
    CHECK(visible() == std::vector<bool>({false, false, false, true}));
    r::set_lod_level(0);
    CHECK(visible() == std::vector<bool>({true, true, false, false}));

    // Side by side draws every level but leaves the selection as it was.
    r::set_lod_level(1);
    r::set_lod_side_by_side(true);
    r::render();
    CHECK_EQ(r::lod_level(), 1);
    CHECK_EQ(r::submesh_lod(0), 1);
    CHECK(visible() == std::vector<bool>({true, true, false, false}));
    r::set_lod_side_by_side(false);

    // A model without stand-ins: one level per index set, as before; everything drawn.
    ModelPreview plain;
    plain.meshes.push_back(square(1.0f, 0, 2));
    plain.radius = std::sqrt(2.0f);
    r::set_model(plain);
    CHECK_EQ(r::lod_level_count(), 3);
    CHECK(visible() == std::vector<bool>({true}));
    CHECK(std::string(r::submesh_label(0)).find("stand-in") == std::string::npos);
}

// On screen: one square in the middle by default; side by side, four separate copies left to
// right in level order, each level's own silhouette, the row reaching towards both sides of
// the frame without touching them, in the reconstruction modes.
CM_TEST(lod_view, side_by_side_reaches_the_screen) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    r::set_mode(r::RenderMode::Plain);
    r::set_model(model_with_stand_ins());

    const Frame one = grab();
    CHECK_EQ(one.w, 320);
    const std::vector<bool> mid = one.row(one.h / 2);
    CHECK_EQ(runs(mid).size(), size_t(1));
    CHECK_FALSE(any_in(mid, 0.0, 0.15));
    CHECK_FALSE(any_in(mid, 0.85, 1.0));

    r::set_lod_side_by_side(true);
    for (r::RenderMode mode : {r::RenderMode::Plain, r::RenderMode::Full}) {
        r::set_mode(mode);
        const Frame f = grab();
        const std::vector<bool> row = f.row(f.h / 2);
        check_level_row(row);
        CHECK(any_in(row, 0.0, 0.2));
        CHECK(any_in(row, 0.8, 1.0));
        CHECK_FALSE(f.border_touched());
    }
}

// Game Shader with a usable game material: the game-shader path draws all four levels side by
// side, with and without the light pre-pass. Pure red / green pixels only come from kGamePS,
// so the path was entered; with the pre-pass every copy is green, so the pre-pass drew each
// copy at its own place in the light buffer.
CM_TEST(lod_view, side_by_side_game_shader_path) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    const ModelPreview m = game_model_with_stand_ins();
    CHECK_FALSE(m.gameMaterials[0].vsDXBC.empty());
    CHECK_FALSE(m.gameMaterials[0].psDXBC.empty());
    r::set_model(m);
    r::set_mode(r::RenderMode::GameShader);
    r::set_lod_side_by_side(true);
    const bool prepassWas = r::lightprepass();
    for (bool prepass : {false, true}) {
        r::set_lightprepass(prepass);
        const Frame f = grab();
        const std::vector<bool> row = f.row(f.h / 2);
        check_level_row(row);
        for (const Run& run : runs(row)) {
            const uint8_t* p = f.at(run.at + run.width / 2, f.h / 2);
            if (prepass) {
                CHECK(p[1] > 128 && p[0] < 64);   // green: lit by the pre-pass
            } else {
                CHECK(p[0] > 128 && p[1] < 64);   // red: the game PS without a light buffer
            }
            CHECK(p[2] < 64);
        }
    }
    r::set_lightprepass(prepassWas);
}

// The light pre-pass's alpha is the sun's shine: a small highlight, as the game's forward shaders
// have it. It was a broad lobe round the light, and burnt the warclaw 734324's head white.
CM_TEST(lod_view, the_light_buffers_shine_is_a_small_highlight) {
    const char* const ps =
        "Texture2D gLight : register(t14);\n"
        "float4 PSMain(float4 pos : SV_Position) : SV_Target {\n"
        "    return gLight.Load(int3(int2(pos.xy), 0)).a > 0.5 ? float4(0, 1, 0, 1) : float4(1, 0, 0, 1);\n"
        "}\n";
    ModelMeshCPU ball;
    const int rings = 32, sides = 64;
    for (int i = 0; i <= rings; ++i)
        for (int j = 0; j <= sides; ++j) {
            const float a = 3.14159265f * float(i) / rings, b = 6.2831853f * float(j) / sides;
            const float x = std::sin(a) * std::cos(b), y = std::sin(a) * std::sin(b), z = std::cos(a);
            ball.vertices.push_back(vertex(x, y, z, x, y, z));
        }
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < sides; ++j) {
            const uint32_t p = uint32_t(i * (sides + 1) + j), q = p + uint32_t(sides) + 1;
            ball.indices.insert(ball.indices.end(), {p, q, p + 1, p + 1, q, q + 1});
        }
    ball.vertexCount = static_cast<uint32_t>(ball.vertices.size());
    ModelPreview m = game_model_with_stand_ins();
    m.meshes = {ball};
    m.radius = 1.0f;
    m.gameMaterials[0].psDXBC = compile(ps, "PSMain", "ps_5_0");

    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    r::set_model(m);
    r::set_mode(r::RenderMode::GameShader);
    const Frame f = grab();
    size_t drawn = 0, shine = 0;
    for (int y = 0; y < f.h; ++y)
        for (int x = 0; x < f.w; ++x) {
            const uint8_t* p = f.at(x, y);
            if (p[2] > 16 || (p[0] < 128 && p[1] < 128)) continue;
            ++drawn;
            shine += p[1] > 128;
        }
    std::printf("  shine on %zu of %zu pixels\n", shine, drawn);
    CHECK(drawn > 2000);
    CHECK(shine * 200 > drawn);   // there is one
    CHECK(shine * 20 < drawn);    // and it is small
}

// Side by side in a square and a portrait pane: the four copies are still separate and the
// row stays inside the frame.
CM_TEST(lod_view, side_by_side_fits_narrow_panes) {
    struct Size { int w, h; };
    for (const Size wh : {Size{240, 240}, Size{180, 320}}) {
        Renderer rr(wh.w, wh.h);
        rr.start();
        r::set_gizmo_mode(r::GizmoMode::None);
        r::set_show_grid(false);
        r::set_mode(r::RenderMode::Plain);
        r::set_model(model_with_stand_ins());
        r::set_lod_side_by_side(true);
        const Frame f = grab();
        CHECK_EQ(f.w, wh.w);
        check_level_row(f.row(f.h / 2));
        CHECK_FALSE(f.border_touched());
    }
}

// Two levels of a slender box with depth, orbited and scaled 2x along x by the object gizmo, at
// the default zoom: the copies stay apart (a gap between them in every column scan) and
// inside the frame, in a wide and a square pane.
CM_TEST(lod_view, side_by_side_scaled_and_orbited_stays_apart_and_framed) {
    struct Size { int w, h; };
    for (const Size wh : {Size{320, 240}, Size{240, 240}}) {
        Renderer rr(wh.w, wh.h);
        rr.start();
        r::set_gizmo_mode(r::GizmoMode::None);
        r::set_show_grid(false);
        r::set_mode(r::RenderMode::Plain);
        r::set_model(slender_box());
        CHECK_EQ(r::lod_level_count(), 2);
        r::set_lod_side_by_side(true);
        const float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0};
        for (const float sx : {1.0f, 2.0f}) {
            const float scale[3] = {sx, 1.0f, 1.0f};
            r::set_object_transform(pos, rot, scale);
            for (const float yaw : {0.0f, 0.5f, 1.2f}) {
                r::reset_view();
                r::orbit(yaw, 0.6f);
                const Frame f = grab();
                CHECK_EQ(f.w, wh.w);
                CHECK_EQ(runs(f.columns()).size(), size_t(2));
                CHECK_FALSE(f.border_touched());
            }
        }
    }
}

// Leaving side by side keeps a submesh's own LOD pick and shows the same frame as before.
CM_TEST(lod_view, side_by_side_keeps_submesh_picks) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    r::set_mode(r::RenderMode::Plain);
    r::set_model(model_with_stand_ins());
    r::set_submesh_lod(0, 1);   // mesh 0 at its triangle while the model is at LOD 0
    const Frame before = grab();
    r::set_lod_side_by_side(true);
    const Frame row = grab();
    CHECK_EQ(runs(row.row(row.h / 2)).size(), size_t(4));
    r::set_lod_side_by_side(false);
    CHECK_EQ(r::submesh_lod(0), 1);
    CHECK_EQ(r::lod_level(), 0);
    const Frame after = grab();
    CHECK(before.rgb == after.rgb);
}

// The selection highlight outlines its submesh only where it is drawn: a far stand-in picked
// while LOD 0 is shown leaves the frame as it was; at its own level it is outlined. Submesh
// indices do not move with the level.
CM_TEST(lod_view, highlight_only_where_drawn) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    r::set_mode(r::RenderMode::Plain);
    r::set_model(model_with_stand_ins());
    const Frame plain = grab();
    r::set_highlight_submesh(2);   // the far stand-in, hidden at LOD 0
    CHECK_EQ(r::highlight_submesh(), 2);
    CHECK(grab().rgb == plain.rgb);
    r::set_lod_level(2);
    const Frame standIn = grab();
    r::set_highlight_submesh(-1);
    const Frame standInPlain = grab();
    CHECK(standIn.rgb != standInPlain.rgb);   // outlined at its own level
    CHECK(std::string(r::submesh_label(2)).find("far stand-in") != std::string::npos);
    r::set_highlight_submesh(0);   // an ordinary mesh: outlined at LOD 0
    r::set_lod_level(0);
    CHECK(grab().rgb != plain.rgb);
    r::set_highlight_submesh(-1);
}

// Side by side with the ground grid on: the near plane leaves the grid whole. The grid is
// 6 radii square, under the model, so its edge nearest the camera projects lower in the frame
// than the copies reach; a near plane fitted to the copies alone cut it off above that.
CM_TEST(lod_view, side_by_side_keeps_the_ground_grid) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_mode(r::RenderMode::Plain);
    r::set_model(model_with_stand_ins());
    r::set_lod_side_by_side(true);
    r::set_show_grid(false);
    const Frame bare = grab();
    r::set_show_grid(true);
    const Frame grid = grab();
    // The lowest frame row with grid on it: the grid's near edge, 3 radii (3 sqrt 2) before
    // the centre and 1 radius below it, at depth d projects to y = -r / (d tan 0.45) in NDC.
    int lowest = -1;
    for (int y = 0; y < grid.h; ++y)
        for (int x = 0; x < grid.w; ++x)
            if (grid.covered(x, y) && !bare.covered(x, y)) lowest = y;
    CHECK(lowest >= 0);
    // Nothing but grid below the copies; the near edge is well below the frame's middle.
    // With the near plane cut at the copies (1.5 radii before them) the grid stopped near
    // 0.65 of the height; whole, it reaches about 0.70.
    CHECK(lowest > int(0.68 * grid.h));
}

// A model narrow across the screen and long up it, as the skiff 3223849 is from the default
// view (342 wide, 678 long): side by side, the copies are spaced by their width plus a little
// for their depth (extract::lod_view_row_half_width), so the gap on screen is about half a
// copy's width here (0.46 by hand: half (0.5, 1, 0.2), a 4:3 frame). Spaced by the bounding
// radius it was about twice the width; by the width alone, a deep copy could cover its
// neighbour on screen.
CM_TEST(lod_view, side_by_side_gap_follows_the_drawn_width) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    r::set_mode(r::RenderMode::Plain);
    const float h[3] = {0.5f, 1.0f, 0.2f};
    r::set_model(box(h));
    r::set_lod_side_by_side(true);
    const Frame f = grab();
    const std::vector<Run> w = runs(f.row(f.h / 2));
    CHECK_EQ(w.size(), size_t(2));
    if (w.size() != 2) return;
    const double width = 0.5 * (w[0].width + w[1].width);
    const double gap = w[1].at - (w[0].at + w[0].width);
    CHECK(gap > 0.3 * width);
    CHECK(gap < 0.6 * width);
    CHECK_FALSE(f.border_touched());
}

// Opening a model leaves side by side off, whatever the last model was left at.
CM_TEST(lod_view, set_model_turns_side_by_side_off) {
    Renderer rr(320, 240);
    rr.start();
    r::set_model(model_with_stand_ins());
    r::set_lod_side_by_side(true);
    CHECK(r::lod_side_by_side());
    r::set_model(model_with_stand_ins());
    CHECK_FALSE(r::lod_side_by_side());
}

// The level summary: each level's triangles, and a model whose levels all draw the same
// triangles is reported as such.
CM_TEST(lod_view, level_triangles_and_identical_levels) {
    Renderer rr(320, 240);
    rr.start();
    r::set_model(model_with_stand_ins());
    CHECK_EQ(r::lod_level_triangles(0), 4);   // the two squares
    CHECK_EQ(r::lod_level_triangles(1), 3);   // the triangle and the small square
    CHECK_EQ(r::lod_level_triangles(2), 2);
    CHECK_EQ(r::lod_level_triangles(3), 2);
    CHECK_EQ(r::lod_level_triangles(4), 0);
    CHECK_FALSE(r::lod_level_same_as_previous(1));
    CHECK_FALSE(r::lod_levels_identical());
    r::set_model(slender_box());   // LOD 1 repeats LOD 0
    CHECK_EQ(r::lod_level_count(), 2);
    CHECK(r::lod_level_same_as_previous(1));
    CHECK(r::lod_levels_identical());
}

// Side by side, the skeleton overlay is drawn on every copy, not just the first.
CM_TEST(lod_view, side_by_side_skeleton_on_every_copy) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    r::set_mode(r::RenderMode::Plain);
    ModelPreview m = model_with_stand_ins();
    m.joints.resize(2);
    m.joints[0].pos[1] = -0.6f;
    m.joints[1].pos[1] = 0.6f;
    m.joints[1].parent = 0;
    r::set_model(m);
    CHECK(r::has_skeleton());
    r::set_lod_side_by_side(true);
    r::set_show_skeleton(false);
    const Frame bare = grab();
    r::set_show_skeleton(true);
    const Frame rig = grab();
    r::set_show_skeleton(false);
    const std::vector<Run> copies = runs(bare.columns());
    CHECK_EQ(copies.size(), size_t(4));
    for (const Run& c : copies) {
        bool drawn = false;
        for (int x = c.at; x < c.at + c.width && !drawn; ++x)
            for (int y = 0; y < bare.h && !drawn; ++y)
                drawn = std::memcmp(bare.at(x, y), rig.at(x, y), 3) != 0;
        CHECK(drawn);
    }
}

// ---- colour-by legend (render/debug_view.cpp) --------------------------------------------

namespace {

/// model_with_stand_ins with UVs (u, v = x, y: one island per square, one for the triangle) and
/// its own materials: mesh 0 material 0, meshes 1 and 2 material 1, mesh 3 material 2. Mesh 0
/// draws two ranges (LOD 0 its square, LOD 1 its triangle); mesh 1 one range at LOD 0 and
/// LOD 1; meshes 2 and 3 only at their stand-in levels.
ModelPreview coloured_model() {
    ModelPreview m = model_with_stand_ins();
    const uint32_t mats[4] = {0, 1, 1, 2};
    for (size_t i = 0; i < m.meshes.size(); ++i) {
        m.meshes[i].materialIndex = mats[i];
        for (GVertex& v : m.meshes[i].vertices) {
            v.u = v.px;
            v.v = v.py;
        }
    }
    return m;
}

std::vector<uint32_t> ids(const std::vector<r::ColorByRow>& rows) {
    std::vector<uint32_t> out;
    for (const r::ColorByRow& row : rows)
        if (row.swatch) out.push_back(row.index);
    return out;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

} // namespace

// The legend lists what is drawn: one level alone, or with the LOD row every copy, each colour
// once with the levels it appears at. Two ranges of one mesh are two islands, each naming its
// level; a range shared by two levels is listed once with both; a mesh drawn only at a stand-in
// level is listed with the row although the shown level hides it.
CM_TEST(color_by, legend_follows_the_lod_row) {
    Renderer rr(320, 240);
    rr.start();
    r::set_model(coloured_model());
    r::set_color_by(r::ColorBy::UvIsland);

    std::vector<r::ColorByRow> one = r::color_by_legend();
    CHECK(ids(one) == std::vector<uint32_t>({0, 2}));   // LOD 0: mesh 0's square, mesh 1
    for (const r::ColorByRow& row : one) CHECK_FALSE(has(row.name, "LOD"));
    CHECK(one[0].name.rfind("island 0 - mesh 0, 2 tris", 0) == 0);
    CHECK(one[1].name.rfind("island 2 - mesh 1, 2 tris", 0) == 0);
    r::set_lod_level(1);
    CHECK(ids(r::color_by_legend()) == std::vector<uint32_t>({1, 2}));   // mesh 0's triangle
    r::set_lod_level(2);
    CHECK(ids(r::color_by_legend()) == std::vector<uint32_t>({3}));
    r::set_lod_level(0);

    r::set_lod_side_by_side(true);
    std::vector<r::ColorByRow> row = r::color_by_legend();
    CHECK(ids(row) == std::vector<uint32_t>({0, 1, 2, 3, 4}));
    CHECK_EQ(row.size(), size_t(5));   // no "more" line
    CHECK(row[0].name.rfind("island 0 - mesh 0, 2 tris", 0) == 0);
    CHECK(has(row[0].name, " - LOD 0") && !has(row[0].name, "LOD 1"));
    CHECK(row[1].name.rfind("island 1 - mesh 0, 1 tri", 0) == 0);
    CHECK(has(row[1].name, " - LOD 1") && !has(row[1].name, "LOD 0"));
    CHECK(has(row[2].name, "mesh 1") && has(row[2].name, " - LOD 0, LOD 1"));
    CHECK(has(row[3].name, "mesh 2") && has(row[3].name, " - Far stand-in") && !has(row[3].name, "stand-in 2"));
    CHECK(has(row[4].name, "mesh 3") && has(row[4].name, " - Far stand-in 2"));
    for (const r::ColorByRow& x : row) CHECK(x.swatch);
    // The shown selection is untouched: LOD 0, stand-ins hidden.
    CHECK_EQ(r::lod_level(), 0);
    CHECK(visible() == std::vector<bool>({true, true, false, false}));

    r::set_color_by(r::ColorBy::Submesh);
    row = r::color_by_legend();
    CHECK(ids(row) == std::vector<uint32_t>({0, 1, 2, 3}));
    CHECK_EQ(row[0].name, std::string("mesh 0 (mat0) - LOD 0 2 tris, LOD 1 1 tri"));
    CHECK_EQ(row[1].name, std::string("mesh 1 (mat1, 2 tris) - LOD 0, LOD 1"));
    CHECK_EQ(row[2].name, std::string("mesh 2 (mat1, 2 tris) - Far stand-in"));
    CHECK_EQ(row[3].name, std::string("mesh 3 (mat2, 2 tris) - Far stand-in 2"));

    r::set_color_by(r::ColorBy::Material);
    row = r::color_by_legend();
    CHECK(ids(row) == std::vector<uint32_t>({0, 1, 2}));
    CHECK_EQ(row[0].name, std::string("material 0 - mesh 0 - LOD 0, LOD 1"));
    CHECK_EQ(row[1].name, std::string("material 1 - meshes 1, 2 - LOD 0, LOD 1, Far stand-in"));
    CHECK_EQ(row[2].name, std::string("material 2 - mesh 3 - Far stand-in 2"));

    r::set_lod_side_by_side(false);
    row = r::color_by_legend();
    CHECK(ids(row) == std::vector<uint32_t>({0, 1}));
    CHECK_EQ(row[1].name, std::string("material 1 - mesh 1"));
}

// The "N more" line counts the entries left out after duplicates are merged, and has no swatch.
CM_TEST(color_by, legend_overflow_counts_merged_entries) {
    Renderer rr(320, 240);
    rr.start();
    r::set_model(coloured_model());
    r::set_color_by(r::ColorBy::UvIsland);
    r::set_lod_side_by_side(true);
    const std::vector<r::ColorByRow> rows = r::color_by_legend(2);
    CHECK_EQ(rows.size(), size_t(3));
    CHECK(ids(rows) == std::vector<uint32_t>({0, 1}));
    CHECK_FALSE(rows[2].swatch);
    CHECK_EQ(rows[2].name, std::string("3 more"));
    CHECK(r::color_by_legend(5).size() == size_t(5));   // exactly full: no line
    // Named, not indexed off the temporary: CHECK_EQ keeps a reference to its operand.
    const std::vector<r::ColorByRow> none = r::color_by_legend(0);
    CHECK_EQ(none.size(), size_t(1));
    if (none.size() == 1) CHECK_EQ(none[0].name, std::string("5 more"));
}

// The generation: one value while off, whatever changes; on, it changes with the LOD row both
// ways, the level, the mode and the model.
CM_TEST(color_by, generation_follows_what_is_drawn) {
    Renderer rr(320, 240);
    rr.start();
    r::set_model(coloured_model());
    const uint64_t off = r::color_by_generation();
    r::set_lod_side_by_side(true);
    CHECK_EQ(r::color_by_generation(), off);
    r::set_lod_level(2);
    CHECK_EQ(r::color_by_generation(), off);
    r::set_model(coloured_model());
    CHECK_EQ(r::color_by_generation(), off);
    CHECK(r::color_by_legend().empty());

    r::set_color_by(r::ColorBy::UvIsland);
    (void)r::color_by_legend();   // builds the islands (which may move the generation once)
    const uint64_t a = r::color_by_generation();
    CHECK(a != off);
    r::set_lod_side_by_side(true);
    const uint64_t b = r::color_by_generation();
    CHECK(b != a);
    r::set_lod_side_by_side(false);
    const uint64_t c = r::color_by_generation();
    CHECK(c != b);
    CHECK_EQ(r::color_by_generation(), c);   // nothing changed: the same value
    r::set_lod_level(1);
    CHECK(r::color_by_generation() != c);
    const uint64_t d = r::color_by_generation();
    r::set_color_by(r::ColorBy::Submesh);
    CHECK(r::color_by_generation() != d);
    const uint64_t e = r::color_by_generation();
    r::set_model(coloured_model());
    CHECK(r::color_by_generation() != e);
    // The level alone: pin a submesh's range first, so changing the level leaves the
    // drawn ranges and visibility as they were and only the level itself can move it.
    r::set_lod_level(0);
    r::set_submesh_lod(0, 1);
    const uint64_t f = r::color_by_generation();
    r::set_lod_level(1);
    CHECK(r::color_by_generation() != f);
    r::set_color_by(r::ColorBy::Off);
    CHECK_EQ(r::color_by_generation(), off);
}

// An empty first mesh is not drawn but keeps its number: every mode names the next mesh
// "mesh 1", as the submesh list does, and the counts are the triangles drawn now.
CM_TEST(color_by, mesh_numbers_agree_after_an_empty_mesh) {
    Renderer rr(320, 240);
    rr.start();
    ModelPreview m;
    ModelMeshCPU empty = square(1.0f, 0, 0);
    empty.indices.clear();
    m.meshes.push_back(std::move(empty));
    ModelMeshCPU sq = square(1.0f, 0, 1);
    sq.materialIndex = 3;
    for (GVertex& v : sq.vertices) {
        v.u = v.px;
        v.v = v.py;
    }
    m.meshes.push_back(std::move(sq));
    m.radius = std::sqrt(2.0f);
    r::set_model(m);
    CHECK_EQ(r::submesh_count(), 1);
    CHECK(std::string(r::submesh_label(0)).rfind("mesh 1 ", 0) == 0);
    r::set_color_by(r::ColorBy::Submesh);
    std::vector<r::ColorByRow> rows = r::color_by_legend();
    CHECK_EQ(rows.size(), size_t(1));
    CHECK_EQ(rows[0].name, std::string("mesh 1 (mat3, 2 tris)"));
    r::set_submesh_lod(0, 1);   // the triangle: the count follows
    rows = r::color_by_legend();
    CHECK_EQ(rows.size(), size_t(1));
    if (rows.size() == 1) CHECK_EQ(rows[0].name, std::string("mesh 1 (mat3, 1 tri)"));
    r::set_submesh_lod(0, 0);
    r::set_color_by(r::ColorBy::Material);
    rows = r::color_by_legend();
    CHECK_EQ(rows.size(), size_t(1));
    if (rows.size() == 1) CHECK_EQ(rows[0].name, std::string("material 3 - mesh 1"));
    r::set_color_by(r::ColorBy::UvIsland);
    rows = r::color_by_legend();
    CHECK_EQ(rows.size(), size_t(1));
    CHECK(rows[0].name.rfind("island 0 - mesh 1, 2 tris", 0) == 0);
}

namespace {

/// The legend colour @p p is a shade of (the PS scales its colour by 0.62..1), or -1.
int shade_of(const uint8_t* p, const std::vector<r::ColorByRow>& rows) {
    for (size_t i = 0; i < rows.size(); ++i) {
        if (!rows[i].swatch) continue;
        const double c[3] = {double(rows[i].r), double(rows[i].g), double(rows[i].b)};
        const double k = (p[0] * c[0] + p[1] * c[1] + p[2] * c[2]) / (c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
        if (k < 0.55 || k > 1.05) continue;
        if (std::abs(p[0] - k * c[0]) < 8 && std::abs(p[1] - k * c[1]) < 8 && std::abs(p[2] - k * c[2]) < 8)
            return static_cast<int>(i);
    }
    return -1;
}

} // namespace

// On screen, with the LOD row: every pixel inside a copy is a shade of a legend colour, and
// every legend colour is on screen.
CM_TEST(color_by, drawn_colours_are_the_legend_colours) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    r::set_mode(r::RenderMode::Plain);
    r::set_model(coloured_model());
    r::set_lod_side_by_side(true);
    for (r::ColorBy by : {r::ColorBy::UvIsland, r::ColorBy::Submesh, r::ColorBy::Material}) {
        r::set_color_by(by);
        const Frame f = grab();
        const std::vector<r::ColorByRow> rows = r::color_by_legend();
        std::vector<bool> seen(rows.size(), false);
        int inside = 0, strays = 0;
        for (int y = 1; y + 1 < f.h; ++y)
            for (int x = 1; x + 1 < f.w; ++x) {
                if (!(f.covered(x, y) && f.covered(x - 1, y) && f.covered(x + 1, y) && f.covered(x, y - 1) &&
                      f.covered(x, y + 1)))
                    continue;   // edges blend with the background
                ++inside;
                const int i = shade_of(f.at(x, y), rows);
                if (i < 0) ++strays;
                else seen[size_t(i)] = true;
            }
        CHECK(inside > 500);
        CHECK_EQ(strays, 0);
        for (bool s : seen) CHECK(s);
    }
}

// Turning the view off gives back the very frame it replaced.
CM_TEST(color_by, off_gives_back_the_frame) {
    Renderer rr(320, 240);
    rr.start();
    r::set_gizmo_mode(r::GizmoMode::None);
    r::set_show_grid(false);
    r::set_model(coloured_model());
    for (r::RenderMode mode : {r::RenderMode::Plain, r::RenderMode::Full, r::RenderMode::Wireframe}) {
        r::set_mode(mode);
        const Frame before = grab();
        r::set_color_by(r::ColorBy::UvIsland);
        const Frame on = grab();
        CHECK(on.rgb != before.rgb);
        r::set_color_by(r::ColorBy::Off);
        const Frame after = grab();
        CHECK(after.rgb == before.rgb);
    }
}
