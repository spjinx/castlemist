/// @file
/// @brief The armor that lives, against a real Gw2.dat, on both renderers: before (it stands still, D3D11 only), at rest,
///        and in a fight, and what it costs a frame.
///
/// With CM_WORN_SHOTS=<folder> every frame is kept there as <case>-<body>-<view>-<state>.bmp for a person to look at, and
/// all cases are run on both bodies; without it a few.
///
/// Built only with external/bgfx. Skips without GW2_TEST_DAT / GW2_TEST_TEMPLATE or a hardware D3D11 device.

#include "ripper_real_data.h"
#include "test_framework.h"
#include "worn_live_fixture.h"
#include "worn_live_shots.h"

#include "castlemist/extract/foot_pose.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/worn_live.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/aim_view.h"
#include "castlemist/render/ground_view.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/spring_view.h"
#include "castlemist/render/worn_view.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/model_surface.h"

#include <d3d11.h>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace bv = castlemist::gw2bgfxview;
namespace ce = castlemist::ui::char_editor;
namespace r = castlemist::render;
namespace rp = castlemist::ripper;
using namespace castlemist::test_worn;

namespace {

struct Case {
    std::string name;
    std::vector<uint32_t> skins;
    bool back = false;       ///< seen from behind
    bool everything = false; ///< on a slope, looking at the camera, on another body type
};

rp::AssemblyOptions options(bool live, bool everything) {
    rp::AssemblyOptions opt;
    opt.hide_covered_body = opt.keep_covered_body = true;
    opt.game_materials = true;
    opt.live = live;
    opt.animations = true;
    opt.clip_prefixes = {"ugmidle"};
    if (everything) opt.physique = 2;
    return opt;
}

std::vector<Case> cases() {
    std::vector<Case> out;
    out.push_back({"shackles", {6487}});
    out.push_back({"envoy", skins_named({"bladehih", "bladehis", "bladehic", "bladehig", "bladehil", "bladehib"})});
    if (!shots()) return out;
    out.push_back({"halo", skins_named({"firehalohlih"})});
    out.push_back({"holyhalo", skins_named({"holyhalohlih"})});
    out.push_back({"tail", skins_named({"snaktailhil"}), true});
    out.push_back({"gloves", skins_named({"legendglhig"})});
    out.push_back({"shoulders", skins_named({"exaltedshlis"})});
    out.push_back({"obsidian", {12143}});
    out.push_back({"gauntlets", {7006}});
    out.push_back({"all-on", out[1].skins, false, true});
    std::erase_if(out, [](const Case& c) { return c.skins.empty(); });
    if (const char* only = std::getenv("CM_WORN_ONLY"); only && *only)
        std::erase_if(out, [&](const Case& c) { return (";" + std::string(only) + ";").find(";" + c.name + ";") == std::string::npos; });
    return out;
}

castlemist::character::CharacterManifest wearer(const char* race, const char* gender, const Case& c) {
    auto m = castlemist::test_worn::somebody(race, gender, {});
    for (const uint32_t s : c.skins) m.pieces.push_back(castlemist::test_worn::worn(s));
    return m;
}

const castlemist::extract::SlopedGround kSlope{true, 20, 0, 0};

}  // namespace

CM_TEST(worn_live_views, armor_lives_in_both_views) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    const castlemist::test_worn::ContentMap map(dat);
    const std::vector<Case> all = cases();
    std::vector<std::pair<const char*, const char*>> bodies = {{"Human", "Male"}};
    if (shots()) bodies.push_back({"Charr", "Female"});

    // The Character Ripper's view.
    {
        Hidden h;
        r::View* view = r::create_view();
        {
            r::ViewScope scope(view);
            CHECK(r::initialize(h.wnd));
            r::set_show_grid(false);
            for (const Case& c : all)
                for (const auto& [race, gender] : bodies) {
                    const std::string stem = c.name + "-" + race + "-ripper-";
                    const auto who = wearer(race, gender, c);
                    const auto show = [&](bool live) {
                        ModelPreview m;
                        const rp::AssemblyReport rep = rp::assemble_character_model(who, castlemist::test_ripper::real_dat(), m, options(live, c.everything));
                        if (!rep.ok) ::castlemist::test::fail(__FILE__, __LINE__, rep.error);
                        rp::glow_into_diffuse(m);
                        castlemist::ui::fit_model_bounds(m);
                        r::set_in_combat(false);
                        r::set_model(m);
                        r::set_mode(r::RenderMode::GameShader);
                        r::set_look_at_camera(c.everything, true);
                        r::set_ground(c.everything ? kSlope : castlemist::extract::SlopedGround{});
                        r::home_view(float(kW) / kH);
                        if (c.back) r::orbit(3.14159f, 0);
                        r::set_animation(0);
                        r::set_playing(false);
                        r::set_anim_time(0.6f);
                    };
                    show(false);
                    CHECK_FALSE(r::has_combat_look());
                    const auto before = frame(stem + "before", r::save_screenshot);
                    const double was = cost([] { r::render(); });
                    show(true);
                    r::advance_worn(2.5);
                    const auto rest = frame(stem + "rest", r::save_screenshot);
                    const double now = cost([] { r::render(); });
                    std::printf("    %s%zu differ from before; a frame %.2f ms, before %.2f ms\n", stem.c_str(), differ(before, rest), now, was);
                    const bool fights = r::has_combat_look();
                    r::set_in_combat(true);
                    r::advance_worn(4);
                    const auto fight = frame(stem + "combat", r::save_screenshot);
                    std::printf("    in combat %zu differ from rest, %.2f ms%s\n", differ(rest, fight), cost([] { r::render(); }), fights ? "" : " (no combat look)");
                    if (fights) CHECK(differ(rest, fight) > 200);
                    if (shots()) {
                        r::set_mode(r::RenderMode::Full);
                        frame(stem + "combat-full", r::save_screenshot);
                    }
                    r::set_in_combat(false);
                }
        }
        r::destroy_view(view);
    }

    // Game 1:1.
    Hidden h;
    _putenv_s("GW2_GAME11_TIME", "1.5");
    const bool up = bv::initialize(h.wnd);
    _putenv_s("GW2_GAME11_TIME", "");
    CHECK(up);
    bv::on_resize(kW, kH);
    {
        ce::Editor ed(dat);
        for (const Case& c : all)
            for (const auto& [race, gender] : bodies) {
                const std::string stem = c.name + "-" + race + "-game11-";
                std::string err;
                std::vector<std::string> notes;
                bv::set_in_combat(false);
                if (!ed.load_manifest(wearer(race, gender, c), options(false, c.everything), notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, err);
                for (const std::string& n : notes) std::printf("    left out: %s\n", n.c_str());
                int idle = -1;
                for (int i = 0; i < ed.clip_count() && idle < 0; ++i)
                    if (ed.clip_name(i).rfind("ugmidle", 0) == 0) idle = i;
                ed.set_clip(idle);
                ed.set_playing(false);
                ed.seek(0.6f);
                bv::set_look_at_camera(c.everything, true);
                bv::set_ground(c.everything ? kSlope : castlemist::extract::SlopedGround{});
                bv::reset_view();
                bv::zoom(0.8f);
                if (c.back) bv::orbit(3.14159f, 0);
                bv::set_show_effects(false);
                const double bare = cost([] { bv::render(); });
                bv::set_show_effects(true);
                bv::advance_worn(2.5);
                const auto rest = frame(stem + "rest", bv::save_screenshot);
                const double now = cost([] { bv::render(); });
                const bool fights = bv::has_combat_look();
                bv::set_in_combat(true);
                bv::advance_worn(4);
                const auto fight = frame(stem + "combat", bv::save_screenshot);
                std::printf("    %sin combat %zu differ from rest; %.2f ms, at rest %.2f ms, with no effects %.2f ms%s\n", stem.c_str(), differ(rest, fight),
                            cost([] { bv::render(); }), now, bare, fights ? "" : " (no combat look)");
                std::printf("    %s\n", bv::last_status().c_str());
                if (fights) CHECK(differ(rest, fight) > 200);
                if (c.name == "envoy") CHECK(fights);
                bv::set_in_combat(false);
            }
    }
    bv::shutdown();
}
