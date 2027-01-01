/// @file
/// @brief Pictures of the shaders in the game's program (castlemist/render/shader_picture.h), with
///        shaders compiled here, on Windows' software device. Nothing is copied from the game.

#include "test_framework.h"

#include "exe_shader_fixture.h"
#include "removable_device.h"

#include "castlemist/render/shader_picture.h"
#include "detail/shader_standins.h"

#include <chrono>
#include <cstring>
#include <d3dcompiler.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <wrl/client.h>

namespace {
namespace fs = std::filesystem;
namespace r = castlemist::render;
namespace ex = castlemist::extract;
namespace fx = exe_fixture;
using fx::Bytes;
using fx::Uni;
using r::ShaderPicture;
using r::ShaderPictureKind;
using r::StandInShape;

Bytes compiled(const char* source, const char* target) {
    Microsoft::WRL::ComPtr<ID3DBlob> code, error;
    const HRESULT hr = D3DCompile(source, std::strlen(source), nullptr, nullptr, nullptr, "main", target, 0, 0, &code, &error);
    if (FAILED(hr) && error) std::fprintf(stderr, "%s\n", static_cast<const char*>(error->GetBufferPointer()));
    CHECK(SUCCEEDED(hr));
    if (!code) return {};
    const auto* p = static_cast<const uint8_t*>(code->GetBufferPointer());
    return Bytes(p, p + code->GetBufferSize());
}
Bytes blob(char kind, const std::vector<Uni>& unis, const Bytes& code, uint16_t constants) {
    Bytes b = fx::bgfx_blob(kind == 'F', unis, code, {}, constants);
    b[0] = uint8_t(kind);
    return b;
}
constexpr uint8_t kSampler = 0x30, kVec4 = 0x12, kMat4 = 0x14;

Bytes textured() {
    return blob('F', {{"ss0", kSampler, 1, 0, 1}, {"ModelColor", kVec4, 1, 0, 1}}, compiled(R"(
        cbuffer c : register(b0) { float4 tint : packoffset(c0); }
        Texture2D t : register(t0); SamplerState s : register(s0);
        float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target { return float4(t.Sample(s, uv).rgb * tint.rgb, 1); })", "ps_5_0"), 16);
}
Bytes one_color() {
    return blob('F', {{"ModelColor", kVec4, 1, 0, 1}}, compiled(R"(
        cbuffer c : register(b0) { float4 tint : packoffset(c0); }
        float4 main(float4 pos : SV_Position) : SV_Target { return tint * 0.5; })", "ps_5_0"), 16);
}
Bytes moving() {
    return blob('F', {{"Time", kVec4, 1, 0, 1}}, compiled(R"(
        cbuffer c : register(b0) { float4 time : packoffset(c0); }
        float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target { return float4(frac(uv + time.x * 0.37), 0, 1); })", "ps_5_0"), 16);
}
Bytes places() {
    return blob('V', {{"WorldViewProjection", 4, 1, 0, 4}}, compiled(R"(
        cbuffer c : register(b0) { row_major float4x4 m : packoffset(c0); }
        struct O { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
        O main(float3 p : POSITION, float2 uv : TEXCOORD0) { O o; o.pos = mul(m, float4(p, 1)); o.uv = uv; return o; })", "vs_5_0"), 64);
}
Bytes computes() {
    return blob('C', {}, compiled(R"(
        RWTexture2D<float4> o : register(u0);
        [numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) { o[id.xy] = float4((id.x / 16) % 2, (id.y / 16) % 2, 0, 1); })", "cs_5_0"), 0);
}

ex::ExeShaders program(const std::vector<Bytes>& blobs) {
    Bytes f = {'M', 'Z', 0x90, 0};
    for (const Bytes& b : blobs) {
        fx::junk(f, 9);
        fx::add(f, b);
    }
    fx::junk(f, 9);
    return ex::read_exe_shaders(f);
}
ShaderPicture draw(r::ShaderPainter& p, const ex::ExeShaders& all, uint32_t shader, StandInShape shape = StandInShape::Best, double seconds = 0.4, const char* view = "") {
    r::ShaderPictureAsk ask;
    ask.shader = shader;
    ask.size = 64;
    ask.shape = shape;
    ask.seconds = seconds;
    ask.view = view;
    return p.paint(all, ask);
}
bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
bool offers(const ShaderPicture& p, const char* view) { return std::find(p.views.begin(), p.views.end(), view) != p.views.end(); }
} // namespace

CM_TEST(shader_picture, a_pixel_shader_shows_on_a_shape) {
    const ex::ExeShaders all = program({textured(), one_color(), moving()});
    CHECK_EQ(all.shaders.size(), size_t(3));
    if (all.shaders.size() != 3) return;
    r::ShaderPainter painter(true);
    const ShaderPicture a = draw(painter, all, 0);
    if (has(a.note, "gave no device")) SKIP_NO_DEVICE("no software D3D11 device");
    CHECK(a.kind == ShaderPictureKind::Varied);
    CHECK_EQ(a.rgba.size(), size_t(64 * 64 * 4));
    CHECK_EQ(a.partner, -1);
    CHECK(a.drawn > 500 && a.varied > 200);
    CHECK_FALSE(a.moves);
    CHECK(offers(a, "Alpha") && offers(a, "Depth"));
    for (size_t i = 3; i < a.rgba.size(); i += 4) CHECK_EQ(int(a.rgba[i]), 255);
    // The same again, and something else on another shape.
    CHECK(draw(painter, all, 0).rgba == a.rgba);
    const ShaderPicture box = draw(painter, all, 0, StandInShape::Box), ball = draw(painter, all, 0, StandInShape::Sphere);
    CHECK(box.shape == StandInShape::Box && ball.shape == StandInShape::Sphere);
    CHECK(box.rgba != ball.rgba);
    CHECK_FALSE(box.fixed_shape);
    // Another of the things it writes.
    const ShaderPicture depth = draw(painter, all, 0, StandInShape::Box, 0.4, "Depth");
    CHECK_EQ(depth.view, std::string("Depth"));
    CHECK(has(depth.note, "depth"));
    CHECK(depth.rgba != box.rgba);

    const ShaderPicture flat = draw(painter, all, 1);
    CHECK(flat.kind == ShaderPictureKind::Plain);
    CHECK(has(flat.note, "One flat color"));
    CHECK_FALSE(flat.rgba.empty());

    const ShaderPicture now = draw(painter, all, 2, StandInShape::Best, 0.4), later = draw(painter, all, 2, StandInShape::Best, 1.1);
    CHECK(now.moves);
    CHECK(now.rgba != later.rgba);
    CHECK_EQ(painter.restarts(), 0);

    CHECK(draw(painter, all, 99).rgba.empty());
    CHECK_FALSE(draw(painter, all, 99).note.empty());
}

CM_TEST(shader_picture, a_pair_is_drawn_together_with_its_pass) {
    ex::ExeShaders all = program({places(), textured()});
    CHECK_EQ(all.shaders.size(), size_t(2));
    if (all.shaders.size() != 2) return;
    all.shaders[0].passes.push_back({"base", 0, 0, 0, 1, 0});
    all.shaders[1].passes.push_back({"base", 0, 0, 0, 0, 0});
    r::ShaderPainter painter(true);
    const ShaderPicture pixel = draw(painter, all, 1);
    if (has(pixel.note, "gave no device")) SKIP_NO_DEVICE("no software D3D11 device");
    CHECK(pixel.kind == ShaderPictureKind::Varied);
    CHECK_EQ(pixel.partner, 0);
    CHECK_EQ(pixel.pass, std::string("base"));
    CHECK_EQ(r::shader_picture_partner_line(all, 1, pixel), "Drawn with vertex shader " + all.shaders[0].id + ", pass \"base\".");
    CHECK_EQ(pixel.views[0], std::string("On screen"));

    const ShaderPicture vertex = draw(painter, all, 0);
    CHECK(vertex.kind == ShaderPictureKind::Varied);
    CHECK_EQ(vertex.view, std::string("Shape"));
    CHECK(vertex.drawn > 500);
    CHECK(has(vertex.note, "does not bend it"));
    CHECK_EQ(r::shader_picture_partner_line(all, 0, vertex), "Goes with pixel shader " + all.shaders[1].id + ", pass \"base\".");
    CHECK(vertex.views.size() == 2);   // and what it hands on
    if (vertex.views.size() == 2) CHECK(draw(painter, all, 0, StandInShape::Best, 0.4, vertex.views[1].c_str()).rgba != vertex.rgba);

    // A pass that keeps no color shows its depth, and says so.
    all.shaders[1].passes[0].flags = 0x0008;
    painter.forget();
    const ShaderPicture depth = draw(painter, all, 1);
    CHECK_FALSE(offers(depth, "On screen"));
    CHECK(has(depth.note, "The game keeps no color from it."));
}

CM_TEST(shader_picture, a_compute_shader_shows_what_it_writes) {
    const ex::ExeShaders all = program({computes()});
    CHECK_EQ(all.shaders.size(), size_t(1));
    if (all.shaders.empty()) return;
    r::ShaderPainter painter(true);
    const ShaderPicture p = draw(painter, all, 0);
    if (has(p.note, "gave no device")) SKIP_NO_DEVICE("no software D3D11 device");
    CHECK(p.kind == ShaderPictureKind::Varied);
    CHECK(p.fixed_shape);
    CHECK_EQ(p.view, std::string("Output 1"));
    // Squares of 16 of its 128 pixels are 8 of these 64.
    CHECK(std::memcmp(&p.rgba[(4 * 64 + 4) * 4], &p.rgba[(4 * 64 + 12) * 4], 3) != 0);
}

CM_TEST(shader_picture, code_the_driver_refuses_says_so) {
    const ex::ExeShaders all = program({fx::water_blob(), fx::compute_blob(), material_fixture::vertex_blob()});
    r::ShaderPainter painter(true);
    for (uint32_t i = 0; i < all.shaders.size(); ++i) {
        const ShaderPicture p = draw(painter, all, i);
        CHECK(p.kind == ShaderPictureKind::Failed);
        CHECK(p.rgba.empty());
        CHECK_FALSE(p.note.empty());
    }
}

CM_TEST(shader_picture, a_device_that_goes_away_costs_one_picture) {
    castlemist::test::RemovableDevices devices;
    const ex::ExeShaders all = program({textured(), moving()});
    r::ShaderPainter painter;
    const ShaderPicture before = draw(painter, all, 0);
    if (has(before.note, "gave no device")) SKIP_NO_DEVICE("no software D3D12 device");
    CHECK(before.kind == ShaderPictureKind::Varied);
    devices.remove_all();
    const ShaderPicture lost = draw(painter, all, 1);
    CHECK(lost.kind == ShaderPictureKind::Failed);
    CHECK(has(lost.note, "started again"));
    CHECK_EQ(painter.restarts(), 1);
    CHECK(draw(painter, all, 1).rgba.empty());           // it is not tried again
    CHECK(draw(painter, all, 0).rgba == before.rgba);    // and the others are as they were
    CHECK_EQ(painter.restarts(), 1);
}

CM_TEST(shader_picture, all_of_them_go_into_a_folder_with_a_table) {
    const ex::ExeShaders all = program({textured(), one_color(), fx::water_blob()});
    const fs::path root = fs::current_path() / ("cm_shader_pictures_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    r::ShaderPainter painter(true);
    size_t steps = 0;
    const r::ShaderPictureSave s = r::save_shader_pictures(painter, all, {0, 1, 2, 77}, 32, root / "new", [&](size_t done) { return done == ++steps; });
    if (s.pictures) {
        CHECK_EQ(s.error, std::string());
        CHECK_EQ(s.pictures, size_t(2));
        CHECK_EQ(steps, size_t(3));
        CHECK_EQ(s.kinds[1][size_t(ShaderPictureKind::Varied)], size_t(1));
        CHECK_EQ(s.kinds[1][size_t(ShaderPictureKind::Plain)], size_t(1));
        CHECK_EQ(s.kinds[1][size_t(ShaderPictureKind::Failed)], size_t(1));
        CHECK(fs::file_size(root / "new" / (ex::exe_shader_file_name(all.shaders[0]) + ".png")) > 100);
        std::ifstream in(root / "new" / "pictures.txt", std::ios::binary);
        const std::string table{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        CHECK_EQ(std::count(table.begin(), table.end(), '\n'), std::ptrdiff_t(4));
        CHECK(has(table, "flat by nature"));
        std::string why;
        CHECK_FALSE(r::save_shader_picture({}, root / "empty.png", why));
        CHECK_FALSE(why.empty());
    }
    std::error_code ec;
    fs::remove_all(root, ec);
    if (!s.pictures) SKIP_NO_DEVICE("no software D3D11 device");
}

CM_TEST(shader_picture, a_texture_slot_gets_what_its_name_says) {
    using T = r::StandInTexture;
    const auto by_name = [](const char* n) { return r::standin_texture_for(n, "ss0", -1, 3, false, false); };
    CHECK(by_name("diffuse") == T::Picture);
    CHECK(by_name("normal") == T::Normal);
    CHECK(by_name("wipecontrol") == T::Wipe);
    CHECK(by_name("perturb") == T::Normal);
    CHECK(by_name("framebuffer") == T::Scene);
    CHECK(r::standin_texture_for("", "ssDepth", -1, 3, true, false) == T::SceneDepth);
    CHECK(r::standin_texture_for("", "ssDepth", -1, 3, false, false) == T::SceneLinearDepth);
    // What the shader declares and the engine's own number come before any name.
    CHECK(r::standin_texture_for("diffuse", "ss0", -1, 6, false, false) == T::Cube);
    CHECK(r::standin_texture_for("diffuse", "ss0", -1, 5, false, false) == T::Lut3D);
    CHECK(r::standin_texture_for("", "ss3", 34, 3, false, false) == T::SceneLight);
    CHECK(r::standin_texture_for("", "ss3", 37, 3, false, true) == T::ShadowCompare);
    for (const T t : {T::Picture, T::Normal, T::Cube, T::Lut3D}) {
        const r::StandInPixels p = r::standin_pixels(t);
        CHECK(p.width > 0 && p.rgba.size() == size_t(p.width) * size_t(p.height) * size_t(p.depth) * 4 * (t == T::Cube && p.depth == 1 ? 6u : 1u));
    }
    for (const StandInShape s : {StandInShape::Sphere, StandInShape::Box, StandInShape::Square, StandInShape::Ground, StandInShape::Column, StandInShape::Screen})
        CHECK(!r::standin_mesh(s).empty() && r::standin_mesh(s).size() % 3 == 0);
}
