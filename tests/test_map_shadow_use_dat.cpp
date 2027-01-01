// What the client's shadow test makes of the real shadow files: how much ground lies in shadow, whether that ground is
// the one the picture was made from, and the strength each map gives its shadows (docs/research/gw2-map-shadows.md).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/render/world_shadow_map.h"
#include "castlemist/world/load_world.h"
#include "ui/detail/map_window_loader.h"
#include "ui/detail/map_window_shadows.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

namespace cr = castlemist::render;
namespace cw = castlemist::world;

namespace {

struct Share {
    size_t n = 0;
    double lit = 0, hard = 0;
};

} // namespace

CM_TEST(map_shadow_use_dat, the_ground_under_the_clients_test) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    const char* tpl_path = std::getenv("GW2_TEST_TEMPLATE");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!tpl_path || !std::filesystem::exists(tpl_path)) SKIP_NO_DATA("set GW2_TEST_TEMPLATE");
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    std::ifstream in(tpl_path);
    const nlohmann::json tpl = nlohmann::json::parse(in);

    struct Want {
        uint32_t map, shadow;
        const char* name;
    };
    for (const Want& w : {Want{192711, 192445, "Queensdale"}, Want{191000, 190924, "Lion's Arch"}, Want{2414140, 2414076, "the largest"}}) {
        const cw::WorldScene s = cw::load_world(dat, w.map, tpl);
        CHECK_EQ(s.environment.shadowFile, w.shadow);
        cr::WorldShadowMap m;
        const auto t0 = std::chrono::steady_clock::now();
        const std::string why = castlemist::ui::read_shadow_map(dat, w.shadow, m);
        const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (!why.empty()) castlemist::test::fail(__FILE__, __LINE__, why);
        CHECK(m.ok());

        const auto& L = s.environment.light;
        const auto& rigs = s.environment.sky.lighting;
        const float len = std::hypot(L.sunDir[0], L.sunDir[1], L.sunDir[2]);
        const float* k = m.world_to_shadow;   // its depth column points along the light
        const float dl = std::hypot(k[2], k[6], k[10]);
        const float same = (L.sunDir[0] * k[2] + L.sunDir[1] * k[6] + L.sunDir[2] * k[10]) / (len * dl);
        Share all, dry, wet, water;
        for (const auto& c : s.terrain.chunks) {
            const int n = c.samples;
            if (n < 2) continue;
            for (int j = 0; j < n; j += 2)
                for (int i = 0; i < n; i += 2) {
                    const float z = c.heights[static_cast<size_t>(j) * n + i];
                    float p[3] = {c.rect[0] + (c.rect[2] - c.rect[0]) * i / (n - 1), c.rect[3] - (c.rect[3] - c.rect[1]) * j / (n - 1), z};
                    const auto add = [&](Share& to) {
                        const float v = cr::world_shadow_lit(m, p);
                        ++to.n;
                        to.lit += v;
                        to.hard += v <= 0.0f;
                    };
                    add(all);
                    add(z < 0 ? dry : wet);   // +z is down: the water is at 0
                    if (z > 60) {
                        p[2] = 0;
                        add(water);
                    }
                }
        }
        const auto pc = [](const Share& x) { return x.n ? 100 * (1 - x.lit / static_cast<double>(x.n)) : 0.0; };
        std::printf("\n  %s: %u x %u, read in %.0f ms; sun and picture %.4f alike; strength day %.2f night %.2f\n"
                    "    in shadow: %.1f %% of the ground, %.1f %% above the water, %.1f %% under it, %.1f %% of the water's face",
                    w.name, m.width, m.height, took, same, L.shadowInfluence, rigs.size() > 1 ? rigs[1].shadowInfluence : 0.0f, pc(all),
                    pc(dry), pc(wet), pc(water));
        CHECK(same > 0.99f);
    }
    std::printf("\n");
}

// The picture goes to the view once. Handing it over on every frame would start the sending again and again.
CM_TEST(map_shadow_use_dat, the_view_gets_the_picture_once) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    auto dat = std::make_shared<Gw2Dat>();
    load_dat_file(*dat, dat_path);
    auto scene = std::make_shared<cw::WorldScene>();
    scene->environment.shadowFile = 192445;
    cr::WorldView view;   // never drawn here, so the picture stays on its way
    castlemist::ui::MapWinShadows shadows(castlemist::ui::mapwin_generation());
    CHECK_FALSE(shadows.tick(view, false, scene, dat));   // off: nothing is read
    CHECK(shadows.state() == castlemist::ui::MapWinShadowState::Unasked);
    for (int i = 0; i < 1000 && view.shadow_state() == cr::WorldShadowState::None; ++i) {
        shadows.tick(view, true, scene, dat);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (int i = 0; i < 3; ++i) {
        CHECK(shadows.tick(view, true, scene, dat));
        CHECK(view.shadow_state() == cr::WorldShadowState::Sending);
        CHECK_FALSE(shadows.settled());
    }
    CHECK(shadows.seconds() > 0);

    scene->environment.shadowFile = 0;
    castlemist::ui::MapWinShadows none(castlemist::ui::mapwin_generation());
    CHECK_FALSE(none.tick(view, true, scene, dat));
    CHECK(none.state() == castlemist::ui::MapWinShadowState::None);
    CHECK(none.settled());
}
