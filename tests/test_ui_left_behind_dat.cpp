/// @file
/// @brief What a character shows around itself and leaves behind, against a real Gw2.dat, on both renderers: footprints on
///        sand and snow, a legendary's own footprints and glow, an emote's effects, a glow in two dyes; and what a frame costs.
///
/// With CM_WORN_SHOTS=<folder> every frame is kept there; CM_WORN_ONLY=<case>;<case> draws only these.
///
/// Built only with external/bgfx. Skips without GW2_TEST_DAT / GW2_TEST_TEMPLATE or a hardware D3D11 device.

#include "ripper_real_data.h"
#include "test_framework.h"
#include "worn_live_fixture.h"
#include "worn_live_shots.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/trail.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/worn_view.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/model_surface.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace bv = castlemist::gw2bgfxview;
namespace ce = castlemist::ui::char_editor;
namespace cmap = castlemist::cmap;
namespace ex = castlemist::extract;
namespace r = castlemist::render;
namespace rp = castlemist::ripper;
using namespace castlemist::test_worn;

namespace {

struct Case {
    std::string name;
    const char *race, *gender;
    std::vector<uint32_t> armor;
    uint32_t weapon = 0;
    const char* clip = "ugmrun";
    const char* ground = "snd";
    float seconds = 2.5f;
    bool fight = false;
    float hue = -1;         ///< of its dye, degrees; -1: undyed
    size_t least = 300;     ///< colours that differ from without, 0: none does
    float after = 0;        ///< seconds of standing still after the clip: what fades with its emote is half gone at 0.25
};
constexpr const char* kStands = "ugmidle";

std::vector<Case> cases() {
    std::vector<Case> out{
        {"sand", "Human", "Male", {}, 0, "ugmwalk", "snd", 4},
        {"twilight", "Human", "Male", {}, 4680, "ugmwalk", "snd", 4, true},
        {"fire", "Human", "Male", {}, 0, "firecast", "drt", 1.6f},
        {"grill1", "Human", "Male", {}, 0, "bbqgrill", "drt", 2, false, -1, 1, 0.1f},
        {"grill2", "Human", "Male", {}, 0, "bbqgrill", "drt", 2, false, -1, 1, 0.25f},
        {"grill3", "Human", "Male", {}, 0, "bbqgrill", "drt", 2, false, -1, 1, 0.4f},
    };
    if (!shots()) return out;
    out.push_back({"snow", "Charr", "Female", {}, 0, "ugmwalk", "snw", 4});
    out.push_back({"dirtrun", "Asura", "Male", {}, 0, "ugmrun", "drt", 2.5f});
    out.push_back({"water", "Norn", "Female", {}, 0, "ugmwalk", "wtr", 4, false, -1, 100});
    out.push_back({"twilight-calm", "Human", "Male", {}, 4680, "ugmidle", "snd", 2.5f, false, -1, 0});
    out.push_back({"twilight-fight", "Human", "Male", {}, 4680, "ugmidle", "snd", 0.5f, true});
    out.push_back({"bifrost", "Sylvari", "Female", {}, 4683, "ugmwalk", "drt", 4, true});
    out.push_back({"red", "Human", "Male", {7250}, 0, "ugmidle", "drt", 2.5f, true, 5});
    out.push_back({"blue", "Human", "Male", {7250}, 0, "ugmidle", "drt", 2.5f, true, 222});
    out.push_back({"red2", "Human", "Male", {8476}, 0, "ugmidle", "drt", 2.5f, true, 5});
    out.push_back({"blue2", "Human", "Male", {8476}, 0, "ugmidle", "drt", 2.5f, true, 222});
    // What a moving hand holds, at three moments of its first round.
    for (const auto& [name, clip] : {std::pair{"cup", "coffeedrink"}, {"popcorn", "epopcorn"}, {"tongs", "bbqgrill"}})
        for (const int k : {1, 2, 3}) out.push_back({name + std::to_string(k), "Human", "Male", {}, 0, clip, "drt", 0.45f * static_cast<float>(k), false, -1, 1});
    if (const char* only = std::getenv("CM_WORN_ONLY"); only && *only)
        std::erase_if(out, [&](const Case& c) { return (";" + std::string(only) + ";").find(";" + c.name + ";") == std::string::npos; });
    return out;
}

castlemist::character::CharacterManifest wearer(const Case& c) {
    auto m = somebody(c.race, c.gender, {});
    for (const uint32_t s : c.armor) {
        m.pieces.push_back(worn(s));
        for (int slot = 0; c.hue >= 0 && slot < 4; ++slot) {
            castlemist::character::ManifestDye d;
            d.slot = slot;
            d.color_id = 1;
            d.material = "metal";
            d.shift = castlemist::character::DyeShift{14, 1.2f, c.hue, 0.9f, 1};
            d.known = true;
            m.pieces.back().dyes.push_back(d);
        }
    }
    if (c.weapon) {
        castlemist::character::ManifestPiece p;
        p.slot = "WeaponA1";
        p.skin_id = c.weapon;
        p.skin_name = "skin " + std::to_string(c.weapon);
        p.skin_type = "Weapon";
        p.file_ids = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, c.weapon);
        p.status = castlemist::character::PieceStatus::Ok;
        m.pieces.push_back(p);
    }
    return m;
}

rp::AssemblyOptions options(const Case& c, bool live) {
    rp::AssemblyOptions opt;
    opt.hide_covered_body = opt.keep_covered_body = true;
    opt.game_materials = true;
    opt.live = live;
    opt.animations = true;
    opt.weapons = rp::WeaponPlacement::Hands;
    opt.clip_prefixes = {c.clip};
    if (c.after > 0) opt.clip_prefixes.push_back(kStands);
    return opt;
}

/// How far two pictures are apart, all in all.
double apart(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    double n = 0;
    for (size_t i = 54; i < a.size() && i < b.size(); ++i) n += std::abs(a[i] - b[i]);
    return n;
}

/// The clip that goes ahead ("ugmwalk   f"), or the one of that name that has no direction.
int clip_of(const std::string& clip, int count, const std::function<std::string(int)>& name) {
    int plain = -1;
    for (int i = 0; i < count; ++i) {
        const std::string n = name(i);
        if (n.rfind(clip, 0) != 0) continue;
        const std::string way = n.substr(clip.size());
        if (way.find('f') != std::string::npos) return i;
        if (plain < 0) plain = i;
    }
    return plain;
}

/// Shortly after the last foot that comes down before @p seconds: its splash is gone soon.
float after_a_step(const castlemist::granny::Anim& clip, float seconds) {
    float last = -1;
    for (float round = 0; round < seconds; round += clip.duration)
        for (const auto& m : clip.marks)
            for (const char* foot : {"lfootdown", "rfootdown"})
                if (m.token == castlemist::model::tokenizeBoneName(foot) && round + m.at * clip.duration < seconds) last = std::max(last, round + m.at * clip.duration);
    return last < 0 ? seconds : last + 0.15f;
}

/// @p seconds of the clip, sixty frames each; the clip's own time at the end is the same in both views.
void play(float seconds, float duration, const std::function<void(float)>& seek, const std::function<void(double)>& advance, const std::function<void()>& draw) {
    for (int i = 1; i <= static_cast<int>(seconds * 60); ++i) {
        seek(std::fmod(static_cast<float>(i) / 60, duration));
        advance(1 / 60.0);
        draw();
    }
}

}  // namespace

CM_TEST(left_behind_views, both_views_show_what_a_character_leaves) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    if (!have_device()) SKIP_NO_DEVICE("no hardware D3D11 device");
    const ContentMap map(dat);
    std::vector<Case> all = cases();
    std::string same;   // where nothing shows
    std::vector<double> left[2];   // of what fades, one moment after the other
    {
        Hidden h;
        r::View* view = r::create_view();
        {
            r::ViewScope scope(view);
            CHECK(r::initialize(h.wnd));
            r::set_time_pin(1.5f);   // the test turns the clock
            for (Case& c : all) {
                ex::set_step_ground(c.ground);
                std::vector<uint8_t> seen[2];
                double ms[2]{};
                for (const bool live : {false, true}) {
                    ModelPreview m;
                    const rp::AssemblyReport rep = rp::assemble_character_model(wearer(c), castlemist::test_ripper::real_dat(), m, options(c, live));
                    if (!rep.ok) ::castlemist::test::fail(__FILE__, __LINE__, rep.error);
                    rp::glow_into_diffuse(m);
                    castlemist::ui::fit_model_bounds(m);
                    r::set_show_grid(true);
                    r::set_in_combat(c.fight);
                    r::set_model(m);
                    r::set_mode(r::RenderMode::GameShader);
                    r::home_view(float(kW) / kH);
                    r::orbit(0.6f, -0.5f);
                    r::zoom(1.0f);
                    const int clip = clip_of(c.clip, r::animation_count(), [&](int i) { return m.animClips[static_cast<size_t>(i)].name; });
                    if (clip < 0) ::castlemist::test::fail(__FILE__, __LINE__, std::string("no clip ") + c.clip);
                    r::set_animation(clip);
                    r::set_playing(false);
                    const float duration = m.animClips[static_cast<size_t>(clip)].duration;
                    if (c.after <= 0) c.seconds = after_a_step(m.animClips[static_cast<size_t>(clip)], c.seconds);
                    play(c.seconds, duration, r::set_anim_time, r::advance_worn, [] { r::render(); });
                    if (c.after > 0) {
                        const int stands = clip_of(kStands, r::animation_count(), [&](int i) { return m.animClips[static_cast<size_t>(i)].name; });
                        r::set_animation(stands);
                        r::set_playing(false);
                        play(c.after, m.animClips.at(static_cast<size_t>(stands)).duration, r::set_anim_time, r::advance_worn, [] { r::render(); });
                    }
                    seen[live] = frame(c.name + "-ripper-" + (live ? "after" : "before"), r::save_screenshot);
                    ms[live] = cost([] { r::render(); });
                }
                if (c.after > 0) left[0].push_back(apart(seen[0], seen[1]));
                std::printf("    %s, ripper: %zu differ from before; a frame %.2f ms, before %.2f ms\n", c.name.c_str(), differ(seen[0], seen[1]), ms[1], ms[0]);
                same += (c.least ? differ(seen[0], seen[1]) > c.least : differ(seen[0], seen[1]) < 100) ? "" : c.name + " in the ripper; ";
                r::set_in_combat(false);
            }
        }
        r::set_time_pin(-1);
        r::destroy_view(view);
    }
    Hidden h;
    _putenv_s("GW2_GAME11_TIME", "1.5");
    const bool up = bv::initialize(h.wnd);
    _putenv_s("GW2_GAME11_TIME", "");
    CHECK(up);
    bv::on_resize(kW, kH);
    {
        ce::Editor ed(dat);
        for (const Case& c : all) {
            ex::set_step_ground(c.ground);
            std::string err;
            std::vector<std::string> notes;
            bv::set_in_combat(c.fight);
            if (!ed.load_manifest(wearer(c), options(c, false), notes, err)) ::castlemist::test::fail(__FILE__, __LINE__, err);
            for (const std::string& n : notes) std::printf("    left out: %s\n", n.c_str());
            const int clip = clip_of(c.clip, ed.clip_count(), [&](int i) { return ed.clip_name(i); });
            if (clip < 0) ::castlemist::test::fail(__FILE__, __LINE__, std::string("no clip ") + c.clip);
            std::vector<uint8_t> seen[2];
            double ms[2]{};
            for (const bool on : {false, true}) {
                bv::set_show_effects(on);
                // The fight and the clip begin with the picture, as in the other view: some glows are strongest then.
                bv::set_in_combat(false);
                ed.set_clip(-1);
                for (int i = 0; i < 300; ++i) bv::render();   // a frame is one 60th; what the last clip brought ends
                bv::set_in_combat(c.fight);
                ed.set_clip(clip);
                ed.set_playing(false);
                bv::reset_view();
                bv::orbit(0.6f, 0.5f);
                bv::zoom(1.0f);
                play(c.seconds, bv::animation_duration(bv::current_animation()), [&](float t) { ed.seek(t); }, [](double) {},
                     [] { bv::render(); });   // with its clock pinned a frame is one 60th by itself
                if (c.after > 0) {
                    ed.set_clip(clip_of(kStands, ed.clip_count(), [&](int i) { return ed.clip_name(i); }));
                    ed.set_playing(false);
                    play(c.after, bv::animation_duration(bv::current_animation()), [&](float t) { ed.seek(t); }, [](double) {}, [] { bv::render(); });
                }
                seen[on] = frame(c.name + "-game11-" + (on ? "after" : "before"), bv::save_screenshot);
                ms[on] = cost([] { bv::render(); });
            }
            if (c.after > 0) left[1].push_back(apart(seen[0], seen[1]));
            std::printf("    %s, game 1:1: %zu differ from before; a frame %.2f ms, before %.2f ms; %s\n", c.name.c_str(), differ(seen[0], seen[1]), ms[1], ms[0],
                        bv::last_status().c_str());
            same += (c.least ? differ(seen[0], seen[1]) > c.least : differ(seen[0], seen[1]) < 100) ? "" : c.name + " in game 1:1; ";
        }
    }
    bv::set_in_combat(false);
    ex::set_step_ground("drt");
    bv::shutdown();
    CHECK_EQ(same, std::string());
    for (const std::vector<double>& l : left) {
        for (const double v : l) std::printf("    left of it: %.0f\n", v);
        for (size_t i = 1; i < l.size(); ++i) CHECK(l[i] < 0.85 * l[i - 1]);
    }
}
