/// @file
/// @brief The armor that lives, in the model view (castlemist/render/worn_view.h): a piece's own bone moves and opens in a
///        fight, and an effect's particles and meshes are drawn on their bone.
///
/// Drawn on a hidden window; only a machine with no D3D11 device skips it.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/worn_view.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace r = castlemist::render;
namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

namespace {

uint64_t name(const char* n) { return castlemist::model::tokenizeBoneName(n); }

/// A square of the half width @p half in the XZ plane, seen from both sides, on @p bone.
ModelMeshCPU square(float half, uint8_t bone) {
    ModelMeshCPU m;
    m.hasSkin = true;
    for (const auto& [x, z] : {std::pair{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}) {
        GVertex v{};
        v.px = half * x;
        v.pz = half * z;
        v.ny = 1;
        v.tx = 1;
        v.bidx[0] = bone;
        v.bwt[0] = 1;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 0, 2, 3, 2, 1, 0, 3, 2, 0};
    m.vertexCount = 4;
    return m;
}

gr::Anim still_at(float x) {
    gr::Anim a;
    a.duration = 1;
    gr::Track t;
    t.name = "plate";
    t.pos.fmt = gr::F_K32fC32f;
    t.pos.dim = 3;
    t.pos.degree = 1;
    t.pos.knots = {0, 1};
    t.pos.controls = {x, 0, 0, x, 0, 0};
    a.tracks = {t};
    return a;
}

/// A body bone and a piece's own on it, which carries the one square there is: in the middle at rest, right in a fight.
ModelPreview wearer() {
    ModelPreview m;
    m.joints.resize(2);
    m.joints[0].name = "hand";
    m.joints[1].name = "plate";
    m.joints[1].parent = 0;
    m.meshes.push_back(square(1, 1));
    m.radius = 6;
    auto live = std::make_shared<ex::WornLive>();
    ex::WornMotion w;
    w.piece = "Gloves";
    w.file = 1;
    w.bones = {"plate"};
    w.clips = {still_at(0), still_at(4)};
    w.tokens = {name("idle"), name("combat")};
    live->motions = {w};
    m.live = live;
    return m;
}

/// A white square and a steady cloud of white particles round it.
std::shared_ptr<const ModelPreview> glow() {
    auto m = std::make_shared<ModelPreview>();
    m->materials.resize(1);
    m->joints.resize(1);
    m->joints[0].name = "root";
    m->meshes.push_back(square(0.5f, 0));
    ParticleEmitterCPU e;
    e.spawnPeriod = 0.02f;
    e.spawnProbability = 100;
    e.spawnGroupSize[0] = e.spawnGroupSize[1] = 2;
    e.lifetime[0] = e.lifetime[1] = 0.5f;
    e.spawnShape = 4;
    e.spawnRadius[0] = 0.1f;
    e.spawnRadius[1] = 0.4f;
    for (int k = 0; k < 4; ++k) e.colorBegin[0][k] = e.colorBegin[1][k] = e.colorEnd[0][k] = e.colorEnd[1][k] = 1.0f;
    e.opacityCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    e.scaleCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    for (auto& axis : e.scaleInitial) axis[0] = axis[1] = 1;
    m->emitters = {e};
    ParticleCloudCPU c;
    c.materialIndex = 0;
    c.emitterIndices = {0};
    m->clouds = {c};
    return m;
}

struct Picture { int w = 0, h = 0; std::vector<uint8_t> px; };

Picture picture() {
    const auto path = std::filesystem::temp_directory_path() / ("cm_worn_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    r::save_screenshot(path.string().c_str());
    Picture p;
    {
        std::ifstream in(path, std::ios::binary);
        std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), {});
        if (b.size() >= 54) {
            std::memcpy(&p.w, &b[18], 4);
            std::memcpy(&p.h, &b[22], 4);
            p.px.assign(b.begin() + 54, b.end());
        }
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return p;
}

/// How many pixels differ from the top left one, and the middle of them, as part of the width.
std::pair<int, double> seen(const Picture& p) {
    const size_t stride = (size_t(p.w) * 3 + 3) & ~size_t(3);
    if (p.w <= 0 || p.h <= 0 || p.px.size() < stride * size_t(p.h)) return {-1, 0};
    const uint8_t* bg = &p.px[stride * size_t(p.h - 1)];
    int n = 0;
    double x_sum = 0;
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            const uint8_t* q = &p.px[stride * size_t(y) + size_t(x) * 3];
            if (std::abs(q[0] - bg[0]) > 6 || std::abs(q[1] - bg[1]) > 6 || std::abs(q[2] - bg[2]) > 6) ++n, x_sum += x;
        }
    return {n, n ? x_sum / n / p.w : 0};
}

struct Stage {
    HWND wnd = nullptr;
    r::View* view = r::create_view();
    ~Stage() {
        r::destroy_view(view);
        if (wnd) DestroyWindow(wnd);
    }
    Stage() {
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "cm_test_worn";
        RegisterClassA(&wc);   // fails harmlessly when already registered
        wnd = CreateWindowExA(0, wc.lpszClassName, "worn test", WS_POPUP, 0, 0, 240, 240, nullptr, nullptr, wc.hInstance, nullptr);
    }
};

}  // namespace

CM_TEST(worn_view, a_piece_moves_by_itself_and_opens_in_a_fight) {
    Stage stage;
    if (!stage.wnd) SKIP_NO_DEVICE("no window");
    r::ViewScope scope(stage.view);
    if (!r::initialize(stage.wnd)) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    r::set_show_grid(false);
    for (const r::RenderMode mode : {r::RenderMode::Full, r::RenderMode::Plain}) {
        r::set_mode(mode);
        r::set_in_combat(false);
        r::set_model(wearer());
        CHECK(r::has_combat_look());
        r::reset_view();
        r::orbit(0, 1.5708f);   // the square lies flat: from above
        const auto [calm, calm_x] = seen(picture());
        r::set_in_combat(true);
        const auto [fight, fight_x] = seen(picture());
        r::set_in_combat(false);
        const auto [after, after_x] = seen(picture());
        std::printf("    mode %d: %d px at %.2f, in a fight %d at %.2f, after %d at %.2f\n", int(mode), calm, calm_x, fight, fight_x, after, after_x);
        CHECK(calm > 100);
        CHECK(std::abs(fight - calm) < calm / 5);
        CHECK(std::abs(fight_x - calm_x) > 0.15);
        CHECK_NEAR(after_x, calm_x, 0.01);
    }
    ModelPreview plain = wearer();
    plain.live.reset();
    r::set_model(plain);
    CHECK_FALSE(r::has_combat_look());
}

CM_TEST(worn_view, an_effect_hangs_on_its_bone_and_comes_with_the_fight) {
    Stage stage;
    if (!stage.wnd) SKIP_NO_DEVICE("no window");
    r::ViewScope scope(stage.view);
    if (!r::initialize(stage.wnd)) SKIP_NO_DEVICE("no D3D11 device (hardware or WARP)");
    r::set_show_grid(false);
    r::set_mode(r::RenderMode::Full);
    const auto dressed = [](uint8_t when, float scale) {
        ModelPreview m = wearer();
        m.joints[0].localPos[0] = -3;   // the hand is left of the middle
        m.joints[0].invWorld[12] = m.joints[1].invWorld[12] = 3;
        for (GVertex& v : m.meshes[0].vertices) v.px -= 3;
        auto live = std::make_shared<ex::WornLive>();
        ex::WornEffect e;
        e.piece = "Coat";
        e.file = 2;
        e.bone = "hand";
        e.when = when;
        e.scale = scale;
        e.model = glow();
        e.tail = ex::effect_tail(*e.model);
        live->effects = {e};
        m.live = live;
        return m;
    };
    ModelPreview bare = dressed(0, 1);
    bare.live.reset();
    r::set_in_combat(false);
    r::set_model(bare);
    r::reset_view();
    const Picture none = picture();
    const auto changed = [&](const Picture& p) {
        int n = 0;
        for (size_t i = 0; i < p.px.size() && i < none.px.size(); ++i) n += std::abs(p.px[i] - none.px[i]) > 6;
        return n;
    };
    r::set_model(dressed(0, 2));
    r::reset_view();
    r::advance_worn(0.4);
    const Picture big = picture();
    r::set_model(dressed(1, 2));
    r::reset_view();
    r::advance_worn(0.4);
    const Picture calm = picture();
    r::set_in_combat(true);
    r::advance_worn(0.4);
    const Picture fight = picture();
    std::printf("    changed: %d always, %d at rest, %d in a fight\n", changed(big), changed(calm), changed(fight));
    CHECK(changed(big) > 300);
    CHECK_EQ(changed(calm), 0);
    CHECK(changed(fight) > 300);
    CHECK(r::moves_by_itself());
    r::set_in_combat(false);
}
