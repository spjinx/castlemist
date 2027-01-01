/// @file
/// @brief Tests for the shell's Map window and Particle viewer, ui-layer side:
///        the control mappings (castlemist/ui/shell_map_window.h, shell_particles.h)
///        and the particle preview (particle_preview.h): blend decoding, scene
///        building, the sprite renderer, its caps, and the player.
///
/// No Slint and no window here: the shell's Slint side only presents what these
/// decide. The classic Map window's own rules (the walk-mode mouse, the Fog
/// preference, the shading hooks) keep their tests in test_ui_map_window.cpp.

#include "test_framework.h"

#include "castlemist/fx/fx_math.h"
#include "castlemist/ui/particle_preview.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_particles.h"
#include "detail/app_state.h"
#include "detail/particle_browser.h"
#include "ripper_real_data.h"

#include "castlemist/extract/entry_extractor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#define CHECK_MSG(expr, msg)     do {         if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg));     } while (0)

namespace shell = castlemist::ui::shell;
namespace pv = castlemist::ui::pview;
namespace fxsim = castlemist::fxsim;

namespace {

using MC = shell::MapControl;

/// Every control the classic Map window creates (map_window.cpp, open_map_window_in),
/// listed by hand: a control added there without a line here and in
/// classic_map_controls() fails the mapping test's count.
struct ClassicId {
    unsigned id;
    const char* name;
};
const std::vector<ClassicId>& map_window_ids() {
    using namespace castlemist::ui;
    static const std::vector<ClassicId> k = {
        {static_cast<unsigned>(ID_MW_WALK), "Walk"},
        {static_cast<unsigned>(ID_MW_FLY), "Fly"},
        {static_cast<unsigned>(ID_MW_WHO), "Who walks"},
        {static_cast<unsigned>(ID_MW_TERRAIN), "Terrain"},
        {static_cast<unsigned>(ID_MW_PROPS), "Props"},
        {static_cast<unsigned>(ID_MW_COLLISION), "Collision"},
        {static_cast<unsigned>(ID_MW_WATER), "Water"},
        {static_cast<unsigned>(ID_MW_RESET), "Reset"},
        {static_cast<unsigned>(ID_MW_WARNINGS), "Warnings"},
        {static_cast<unsigned>(ID_MW_SURFACE), "world view"},
        {static_cast<unsigned>(ID_MW_STATUS), "status line"},
        {static_cast<unsigned>(ID_MW_WARN_EDIT), "warnings pane"},
        {static_cast<unsigned>(ID_MW_MATERIALS), "Materials"},
        {static_cast<unsigned>(ID_MW_ECHO), "Echo"},
        {static_cast<unsigned>(ID_MW_WALLS), "Walls"},
        {static_cast<unsigned>(ID_MW_MOTION), "Motion"},
        {static_cast<unsigned>(ID_MW_SHADER), "Shader"},
        {static_cast<unsigned>(ID_MW_SKY), "Sky"},
        {static_cast<unsigned>(ID_MW_FOLIAGE), "Foliage"},
        {static_cast<unsigned>(ID_MW_FOLIAGE_COLLIDERS), "Foliage menu: Colliders"},
        {static_cast<unsigned>(ID_MW_FOLIAGE_ALL), "Foliage menu: All"},
        {static_cast<unsigned>(ID_MW_SKY_APPROX), "Approx sky"},
        {static_cast<unsigned>(ID_MW_INGAME), "In-game"},
        {static_cast<unsigned>(ID_MW_FOG), "Fog"},
        {static_cast<unsigned>(ID_MW_WIND), "Wind"},
        {static_cast<unsigned>(ID_MW_FILTER), "Filter"},
        {static_cast<unsigned>(ID_MW_PICTURE), "Picture"},
        {static_cast<unsigned>(ID_MW_EVENT), "Event weather"},
        {static_cast<unsigned>(ID_MW_EFFECTS), "Effects"},
        {static_cast<unsigned>(ID_MW_SOUNDS), "Sounds"},
        {static_cast<unsigned>(ID_MW_HOMESTEAD), "Homestead"},
        {static_cast<unsigned>(ID_MW_HOMESTEAD_OPEN), "Open layout"},
        {static_cast<unsigned>(ID_MW_HOMESTEAD_FRAME), "Frame layout"},
        {static_cast<unsigned>(ID_MW_HOMESTEAD_OFF), "Take layout away"},
        {static_cast<unsigned>(ID_MW_HOMESTEAD_TEXT), "what a layout came to"},
        {static_cast<unsigned>(ID_MW_MARKERS), "Markers"},
        {static_cast<unsigned>(ID_MW_MARKER_KINDS), "Marker kinds"},
        {static_cast<unsigned>(ID_MW_SHADOWS), "Shadows"},
        {static_cast<unsigned>(ID_MW_FOLLOW), "Follow me"},
        {static_cast<unsigned>(ID_MW_GAME_VIEW), "Game view"},
        {static_cast<unsigned>(ID_MW_TRAVEL), "On foot"},
        {static_cast<unsigned>(ID_MW_FOLLOW_HOW), "Follow how"},
        {static_cast<unsigned>(ID_MW_STATES), "On the map"},
        {0u, "keys line"},
    };
    return k;
}

/// The classic rule a click on one of the three shading check boxes goes through
/// (map_window.cpp, WM_COMMAND): the box flips; Shader or In-game turning on clears the other.
struct Boxes {
    bool materials = false, shader = false, in_game = false;
};
void classic_click(Boxes& b, MC c) {
    if (c == MC::ShadeMaterials) b.materials = !b.materials;
    if (c == MC::ShadeShader) {
        b.shader = !b.shader;
        if (b.shader) b.in_game = false;
    }
    if (c == MC::ShadeInGame) {
        b.in_game = !b.in_game;
        if (b.in_game) b.shader = false;
    }
}

/// A model with one cloud of one steady emitter: two particles every 20 ms, half a
/// second each, white, from a small sphere, on a material with a 4 x 4 white texture.
ModelPreview steady_model() {
    ModelPreview m;
    ModelTextureCPU t;
    t.fileId = 777;
    t.width = t.height = 4;
    t.rgba.assign(4 * 4 * 4, 255);
    m.textures = {t};
    ModelMaterialCPU mat;
    mat.diffuseTex = 0;
    m.materials = {mat};
    ParticleEmitterCPU e;
    e.spawnPeriod = 0.02f;
    e.spawnProbability = 100;
    e.spawnGroupSize[0] = e.spawnGroupSize[1] = 2;
    e.lifetime[0] = e.lifetime[1] = 0.5f;
    e.spawnShape = 4;
    e.spawnRadius[0] = 0.5f;
    e.spawnRadius[1] = 1.0f;
    for (int k = 0; k < 4; ++k) e.colorBegin[0][k] = e.colorBegin[1][k] = e.colorEnd[0][k] = e.colorEnd[1][k] = 1.0f;
    e.opacityCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    e.scaleCurve = {{0.0f, 1.0f}, {1.0f, 1.0f}};
    for (auto& axis : e.scaleInitial) axis[0] = axis[1] = 0.4f;
    m.emitters = {e};
    ParticleCloudCPU c;
    c.materialIndex = 0;
    c.emitterIndices = {0};
    m.clouds = {c};
    return m;
}

std::vector<fxsim::Particle> run_for(const pv::Scene& scene, int steps, uint32_t seed = 1) {
    fxsim::Sim sim = pv::preview_sim(scene, seed);
    for (int i = 0; i < steps; ++i) sim.step(pv::kStep);
    return sim.frame().particles;
}

pv::RenderOptions plain_options() {
    pv::RenderOptions o;
    o.grid = false;
    o.markers = false;
    return o;
}

/// The bgfx state word of a blend (the factors at bits 12 and 16, the equation at 28).
uint64_t state_of(uint32_t src, uint32_t dst, uint32_t equation = 0) {
    return (static_cast<uint64_t>(src | (dst << 4)) << 12) | (static_cast<uint64_t>(equation) << 28);
}

template <class F>
bool wait_for(F&& cond, int budget_ms = 10000) {
    const auto start = std::chrono::steady_clock::now();
    while (!cond()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(budget_ms)) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

} // namespace

// ------------------------------------------------------------ the Map window --

CM_TEST(shell_map_window, every_classic_control_maps_or_says_why_not) {
    const auto& table = shell::classic_map_controls();
    std::map<unsigned, int> seen;
    for (const shell::ClassicMapControl& k : table) {
        ++seen[k.id];
        CHECK_MSG(k.classic && *k.classic, "a classic control without a name");
        if (k.shell == MC::None) {
            CHECK_MSG(k.why_none && *k.why_none, std::string(k.classic) + ": no shell control and no reason");
        } else {
            const int i = static_cast<int>(k.shell);
            CHECK_MSG(i >= 0 && i < shell::kMapControlCount, std::string(k.classic) + ": a shell control out of range");
        }
    }
    // Every control the window creates is in the table, once.
    for (const ClassicId& c : map_window_ids())
        CHECK_MSG(seen[c.id] == 1, std::string(c.name) + ": in the table " + std::to_string(seen[c.id]) + " times");
    CHECK_EQ(table.size(), map_window_ids().size());
}

CM_TEST(shell_map_window, every_shell_control_stands_for_one_classic_control_or_is_derived) {
    std::vector<int> uses(static_cast<size_t>(shell::kMapControlCount), 0);
    for (const shell::ClassicMapControl& k : shell::classic_map_controls())
        if (k.shell != MC::None) ++uses[static_cast<size_t>(k.shell)];
    std::set<MC> derived;
    for (const shell::DerivedMapControl& d : shell::derived_map_controls()) {
        derived.insert(d.shell);
        CHECK(d.from && *d.from);
    }
    for (int i = 0; i < shell::kMapControlCount; ++i) {
        const MC c = static_cast<MC>(i);
        const std::string label = shell::map_control_label(c);
        CHECK_MSG(!label.empty(), "control " + std::to_string(i) + " has no label");
        if (derived.count(c)) CHECK_MSG(uses[i] == 0, label + ": derived, yet a classic control maps to it");
        else CHECK_MSG(uses[i] == 1, label + ": stands for " + std::to_string(uses[i]) + " classic controls");
    }
    // The four looks the owner asked for, the Fog switch, and the panes.
    CHECK_EQ(std::string(shell::map_control_label(MC::ShadeGeometry)), std::string("Geometry"));
    CHECK_EQ(std::string(shell::map_control_label(MC::ShadeMaterials)), std::string("Materials"));
    CHECK_EQ(std::string(shell::map_control_label(MC::ShadeShader)), std::string("Shader"));
    CHECK_EQ(std::string(shell::map_control_label(MC::ShadeInGame)), std::string("In-game"));
    CHECK_EQ(std::string(shell::map_control_label(MC::Fog)), std::string("Fog"));
    CHECK(shell::map_control_kind(MC::Fog) == shell::MapControlKind::Toggle);
    CHECK(shell::map_control_kind(MC::ResetView) == shell::MapControlKind::Button);
    CHECK(shell::map_control_kind(MC::Sky) == shell::MapControlKind::Button);
    CHECK(shell::map_control_kind(MC::Status) == shell::MapControlKind::Label);
    CHECK(shell::map_control_kind(MC::WarningsText) == shell::MapControlKind::Label);
    CHECK(shell::map_control_kind(MC::Help) == shell::MapControlKind::Label);
}

CM_TEST(shell_map_window, the_look_group_reaches_every_look_through_the_classic_clicks) {
    const MC looks[] = {MC::ShadeGeometry, MC::ShadeMaterials, MC::ShadeShader, MC::ShadeInGame};
    for (int state = 0; state < 8; ++state) {
        Boxes from;
        from.materials = state & 1;
        from.shader = state & 2;
        from.in_game = state & 4;
        for (MC target : looks) {
            const std::string what = "from state " + std::to_string(state) + " to " + shell::map_control_label(target);
            const std::vector<MC> clicks = shell::map_shading_clicks(from.materials, from.shader, from.in_game, target);
            Boxes b = from;
            for (MC c : clicks) {
                CHECK_MSG(c == MC::ShadeMaterials || c == MC::ShadeShader || c == MC::ShadeInGame, what + ": a click on no check box");
                classic_click(b, c);
            }
            CHECK_MSG(shell::map_shading_of(b.materials, b.shader, b.in_game) == target, what + ": ends on another look");
            if (shell::map_shading_of(from.materials, from.shader, from.in_game) == target)
                CHECK_MSG(clicks.empty(), what + ": clicks although it is the look already");
            CHECK_MSG(clicks.size() <= 3, what + ": more clicks than check boxes");
            // In-game and Shader are one click each: the classic window clears the other itself.
            if ((target == MC::ShadeInGame || target == MC::ShadeShader) && !clicks.empty()) {
                CHECK_MSG(clicks.size() == 1, what + ": not one classic click");
                // Its own check box, except from the state the classic window never
                // leaves (both checked), where In-game off uncovers Shader.
                if (!(from.shader && from.in_game)) CHECK_MSG(clicks[0] == target, what + ": not its own check box");
            }
        }
    }
    // Not a look: nothing to do.
    CHECK(shell::map_shading_clicks(false, false, false, MC::Fog).empty());
    // What the classic window shows for its boxes: In-game wins, then Shader, then Materials.
    CHECK(shell::map_shading_of(true, true, true) == MC::ShadeInGame);
    CHECK(shell::map_shading_of(true, true, false) == MC::ShadeShader);
    CHECK(shell::map_shading_of(true, false, false) == MC::ShadeMaterials);
    CHECK(shell::map_shading_of(false, false, false) == MC::ShadeGeometry);
}

CM_TEST(shell_map_window, status_line_warnings_and_progress) {
    const auto parts = shell::split_map_status(L"Fly  |  12,345 props  |    |  60 fps ");
    CHECK_EQ(parts.size(), size_t{3});
    CHECK(parts[0] == L"Fly");
    CHECK(parts[1] == L"12,345 props");
    CHECK(parts[2] == L"60 fps");
    CHECK(shell::split_map_status(L"").empty());
    CHECK_EQ(shell::split_map_status(L"one part | with a single bar").size(), size_t{1});

    CHECK_EQ(shell::count_map_warnings(L""), 0);
    CHECK_EQ(shell::count_map_warnings(L"(no warnings)"), 0);
    CHECK_EQ(shell::count_map_warnings(L"(loading...)\n"), 0);
    CHECK_EQ(shell::count_map_warnings(L"model 12 failed\n\n  \nmodel 13 failed\n"), 2);

    CHECK(shell::map_load_progress(false, 5, 10, false) < 0);
    CHECK_NEAR(shell::map_load_progress(true, 5, 10, false), 0.5f, 1e-6f);
    CHECK_NEAR(shell::map_load_progress(true, 20, 10, false), 1.0f, 1e-6f);
    CHECK_NEAR(shell::map_load_progress(true, 0, 0, false), 1.0f, 1e-6f);
    CHECK_NEAR(shell::map_load_progress(true, 3, 10, true), 1.0f, 1e-6f);
}

CM_TEST(shell_map_window, prompt_takes_a_file_id_only) {
    CHECK(shell::parse_map_file_id(L"192711") == std::optional<uint32_t>(192711u));
    CHECK(shell::parse_map_file_id(L"  191000 ") == std::optional<uint32_t>(191000u));
    CHECK(shell::parse_map_file_id(L"4294967295") == std::optional<uint32_t>(4294967295u));
    CHECK(!shell::parse_map_file_id(L"4294967296"));
    CHECK(!shell::parse_map_file_id(L"0"));
    CHECK(!shell::parse_map_file_id(L""));
    CHECK(!shell::parse_map_file_id(L"   "));
    CHECK(!shell::parse_map_file_id(L"12a"));
    CHECK(!shell::parse_map_file_id(L"-5"));
    CHECK(!shell::parse_map_file_id(L"1 2"));
    CHECK(!shell::parse_map_file_id(L"99999999999999999999"));
}

CM_TEST(shell_map_window, every_control_of_the_classic_prompt_has_its_part) {
    // The classic prompt's four controls (map_window_prompt.cpp, ask_file_id), by hand.
    const auto& list = shell::classic_map_prompt_controls();
    CHECK_EQ(list.size(), size_t{4});
    std::set<shell::MapPromptPart> parts;
    std::set<unsigned> ids;
    for (const shell::ClassicMapPromptControl& c : list) {
        CHECK(c.classic && *c.classic);
        CHECK(c.shell != shell::MapPromptPart::Count);
        CHECK_MSG(parts.insert(c.shell).second, std::string("two classic controls on one part: ") + c.classic);
        if (c.id) ids.insert(c.id);
    }
    CHECK_EQ(parts.size(), static_cast<size_t>(shell::MapPromptPart::Count));
    CHECK(ids == (std::set<unsigned>{IDOK, IDCANCEL}));
    for (const shell::ClassicMapPromptControl& c : list) {
        if (c.id == IDOK) {
            CHECK(c.shell == shell::MapPromptPart::Open);
            CHECK_EQ(std::string(c.key), std::string("Enter"));
        }
        if (c.id == IDCANCEL) {
            CHECK(c.shell == shell::MapPromptPart::Cancel);
            CHECK_EQ(std::string(c.key), std::string("Esc"));
        }
    }
}

CM_TEST(shell_map_window, without_a_window_everything_is_off) {
    CHECK(!shell::map_is_open());
    CHECK_EQ(shell::map_file_id(), 0u);
    for (int i = 0; i < shell::kMapControlCount; ++i) {
        const shell::MapControlState s = shell::map_control_state(static_cast<MC>(i));
        CHECK(!s.enabled);
        CHECK(!s.checked);
        shell::map_control_click(static_cast<MC>(i));  // nothing to click: must not crash
    }
    const shell::MapStatus st = shell::map_status();
    CHECK(!st.open);
    CHECK(!st.loading);
    shell::map_hide();
    shell::map_focus_view();
    shell::map_close();
}

// -------------------------------------------------------- the Particle viewer --

CM_TEST(shell_particles, every_classic_control_has_its_shell_control) {
    using namespace castlemist::ui::particles::ids;
    using PC = shell::ParticleControl;
    // Every control the classic Particle Browser creates (particle_browser.cpp,
    // open_particle_browser), by hand.
    const std::vector<ClassicId> classic = {
        {ID_PB_TAB, "tabs"},       {ID_PB_LIST, "list"},           {ID_PB_SEARCH, "search"},   {ID_PB_TREE, "emitter tree"},
        {ID_PB_INFO, "info"},      {ID_PB_STREAK, "streaks"},      {ID_PB_LIGHTNING, "lightning"}, {ID_PB_MESH, "mesh particles"},
        {ID_PB_BURST, "bursts"},   {ID_PB_TRACKS, "clip tracks"},  {ID_PB_ALIGN, "alignment"}, {ID_PB_CLASS, "class"},
        {ID_PB_PLAY, "Pause"},     {ID_PB_RESTART, "Restart"},     {ID_PB_TIME, "time"},       {ID_PB_SEED, "seed"},
        {ID_PB_SPEED, "speed"},    {ID_PB_EXPORT, "Export for Unity..."}, {ID_PB_COPY, "Copy ID"}, {ID_PB_STATS, "Save stats..."},
        {0u, "status line"},
    };
    const auto& table = shell::classic_particle_controls();
    std::map<unsigned, int> seen;
    std::vector<int> uses(static_cast<size_t>(shell::kParticleControlCount), 0);
    for (const shell::ClassicParticleControl& k : table) {
        ++seen[k.id];
        const int i = static_cast<int>(k.shell);
        CHECK_MSG(i >= 0 && i < shell::kParticleControlCount, std::string(k.classic) + ": no shell control");
        if (i >= 0 && i < shell::kParticleControlCount) ++uses[static_cast<size_t>(i)];
        CHECK_MSG(k.how && *k.how, std::string(k.classic) + ": does not say what the shell control does");
    }
    for (const ClassicId& c : classic)
        CHECK_MSG(seen[c.id] == 1, std::string(c.name) + ": in the table " + std::to_string(seen[c.id]) + " times");
    CHECK_EQ(table.size(), classic.size());

    // Each shell control stands for exactly one classic control, or is one of the added ones.
    std::set<PC> added(shell::added_particle_controls().begin(), shell::added_particle_controls().end());
    CHECK_EQ(added.size(), shell::added_particle_controls().size());
    for (int i = 0; i < shell::kParticleControlCount; ++i) {
        const PC c = static_cast<PC>(i);
        const std::string label = shell::particle_control_label(c);
        CHECK_MSG(!label.empty(), "control " + std::to_string(i) + " has no label");
        if (added.count(c)) CHECK_MSG(uses[i] == 0, label + ": added, yet a classic control maps to it");
        else CHECK_MSG(uses[i] == 1, label + ": stands for " + std::to_string(uses[i]) + " classic controls");
    }
    CHECK(added.count(PC::Preview) == 1);
}

CM_TEST(shell_particles, lists_and_choices_are_the_classic_ones) {
    const auto& models = shell::particle_columns(shell::ParticleTab::Models);
    const auto& effects = shell::particle_columns(shell::ParticleTab::Effects);
    CHECK_EQ(models.size(), size_t{9});
    CHECK_EQ(effects.size(), size_t{8});
    CHECK_EQ(std::string(models[0].title), std::string("File ID"));
    CHECK_EQ(std::string(models[8].title), std::string("Tracks"));
    CHECK_EQ(std::string(effects[0].title), std::string("ID"));
    CHECK_EQ(std::string(effects[4].title), std::string("Size"));
    CHECK_EQ(std::string(effects[7].title), std::string("Code name"));
    int before = 0;
    for (const auto& c : effects) before += c.width;
    CHECK(before - effects[7].width + 12 + 60 <= 496);   // the last column's text starts well inside the list
    CHECK_EQ(shell::particle_alignment_items().size(), size_t{7});   // any + the six sprite cases
    CHECK_EQ(std::string(shell::particle_alignment_items()[0]), std::string("Any alignment"));
    CHECK_EQ(shell::particle_class_items().size(), size_t{8});
    CHECK_EQ(std::string(shell::particle_class_items()[0]), std::string("Any class"));
    CHECK_EQ(shell::particle_speed_items().size(), size_t{6});
    CHECK_EQ(std::string(shell::particle_speed_items()[3]), std::string("1x"));
    CHECK_EQ(shell::kParticleTimeSteps, 600);   // 10 s at 1/60 s, as the classic slider
    CHECK(std::string(shell::particle_search_hint()).find("range") != std::string::npos);
}

CM_TEST(shell_particles, without_an_archive_there_is_no_session) {
    CHECK(!shell::particles_begin());   // no archive, no index, no template
    CHECK(!shell::particles_running());
    CHECK_EQ(shell::particles_row_count(), size_t{0});
    CHECK(shell::particles_cell(0, 0).empty());
    CHECK_EQ(shell::particles_row_model(0), 0u);
    CHECK_EQ(shell::particles_selected_row(), -1);
    CHECK_EQ(shell::particles_scene().file_id, 0u);
    shell::ParticleImage img;
    CHECK(!shell::particles_take_frame(img));
    const shell::ParticlePulse p = shell::particles_pulse();
    CHECK(!p.rows);
    CHECK(!p.scene);
    CHECK(shell::particles_status().empty());
    CHECK(!shell::particles_export());
    CHECK(!shell::particles_show_in_browser());
    shell::particles_select(3);
    shell::particles_set_seed(5);
    shell::particles_seek(100);
    shell::particles_end();
}

// ---------------------------------------------------------------- the preview --

CM_TEST(particle_preview, blend_comes_from_the_materials_render_state) {
    // No render state: the additive stand-in, and it says so.
    pv::Blend b = pv::blend_of_state(false, state_of(2, 6));
    CHECK(b.src == pv::Factor::One && b.dst == pv::Factor::One);
    CHECK(!b.from_material);
    CHECK(pv::blend_label(b).find("stand-in") != std::string::npos);
    // A state without blend bits draws additively too (no blend state is made for it).
    b = pv::blend_of_state(true, 0);
    CHECK(b.src == pv::Factor::One && b.dst == pv::Factor::One && !b.from_material);
    // One / InvSrcAlpha: premultiplied.
    b = pv::blend_of_state(true, state_of(2, 6));
    CHECK(b.src == pv::Factor::One && b.dst == pv::Factor::InvSrcAlpha);
    CHECK(b.from_material && b.exact);
    CHECK_EQ(pv::blend_label(b), std::string("Premultiplied alpha (One, InvSrcAlpha)"));
    // One / InvSrcColor, SrcAlpha / InvSrcAlpha, One / One.
    CHECK_EQ(pv::blend_label(pv::blend_of_state(true, state_of(2, 4))), std::string("Screen (One, InvSrcColor)"));
    CHECK_EQ(pv::blend_label(pv::blend_of_state(true, state_of(5, 6))), std::string("Alpha (SrcAlpha, InvSrcAlpha)"));
    CHECK_EQ(pv::blend_label(pv::blend_of_state(true, state_of(2, 2))), std::string("Additive (One, One)"));
    // The other bits of the word (depth, cull, write masks) do not matter.
    b = pv::blend_of_state(true, state_of(5, 6) | 0xfffull | (0xffull << 40));
    CHECK(b.src == pv::Factor::SrcAlpha && b.dst == pv::Factor::InvSrcAlpha && b.exact);
    // A factor the preview does not run (alpha saturate, the blend constant) or an
    // equation other than add: drawn as the nearest, and marked.
    b = pv::blend_of_state(true, state_of(11, 2));
    CHECK(b.from_material && !b.exact && b.src == pv::Factor::One);
    CHECK(pv::blend_label(b).find("nearest") != std::string::npos);
    b = pv::blend_of_state(true, state_of(2, 2, 1));
    CHECK(!b.exact);
}

CM_TEST(particle_preview, textures_are_reduced_with_a_mip_chain) {
    ModelTextureCPU t;
    t.fileId = 9;
    t.width = 1024;
    t.height = 512;
    t.rgba.assign(static_cast<size_t>(t.width) * t.height * 4, 200);
    const auto tex = pv::make_texture(t);
    CHECK(tex != nullptr);
    if (!tex) return;
    CHECK_EQ(tex->file_id, 9u);
    CHECK_EQ(tex->source_w, 1024);
    CHECK_EQ(tex->mips.front().w, pv::kTextureSize);
    CHECK_EQ(tex->mips.front().h, pv::kTextureSize / 2);
    CHECK_EQ(tex->mips.back().w, 1);
    CHECK_EQ(tex->mips.back().h, 1);
    for (const pv::Image& m : tex->mips) {
        CHECK_EQ(m.rgba.size(), static_cast<size_t>(m.w) * m.h * 4);
        CHECK_EQ(static_cast<int>(m.rgba[0]), 200);   // a flat texture stays flat
    }
    // Nothing to show: null, never a crash.
    CHECK(pv::make_texture(ModelTextureCPU{}) == nullptr);
    t.rgba.resize(16);   // shorter than its size says
    CHECK(pv::make_texture(t) == nullptr);
}

CM_TEST(particle_preview, scene_frames_the_effect_and_says_what_is_unproven) {
    const auto scene = pv::make_scene(steady_model(), 4242);
    CHECK_EQ(scene->file_id, 4242u);
    CHECK_EQ(scene->emitters.size(), size_t{1});
    CHECK_EQ(scene->periodic, 1);
    CHECK_EQ(scene->bursts, 0);
    CHECK(scene->emitters[0].texture != nullptr);
    CHECK_EQ(scene->emitters[0].material, 0);
    CHECK(!scene->emitters[0].blend.from_material);   // the material has no render state
    CHECK(scene->radius > 0.5f && scene->radius < 50.0f);
    CHECK(!scene->notes.empty());
    bool says_stand_in = false, says_shader = false;
    for (const std::string& n : scene->notes) {
        CHECK_MSG(n.rfind("UNPROVEN: ", 0) == 0 || n.rfind("Warning: ", 0) == 0, "a note without its mark: " + n);
        if (n.find("no render state") != std::string::npos) says_stand_in = true;
        if (n.find("their shader's own rule") != std::string::npos) says_shader = true;
    }
    CHECK(says_stand_in);
    CHECK(says_shader);

    // A model with nothing to play: still a scene, and it says so.
    const auto empty = pv::make_scene(ModelPreview{}, 1);
    CHECK(empty != nullptr);
    CHECK(empty->emitters.empty());
    CHECK(!empty->notes.empty());
    CHECK(empty->notes.front().find("no particle emitters") != std::string::npos);
    CHECK(empty->radius > 0);

    // Streaks, lightning, lights, bursts and refraction emitters are each named.
    ModelPreview m = steady_model();
    m.emitters[0].emitterFlags |= 0x8;   // a burst
    ParticleEmitterCPU refraction = m.emitters[0];
    refraction.colorBegin[0][0] = refraction.colorBegin[0][1] = 0.0f;
    refraction.colorBegin[0][2] = 1.0f;
    refraction.colorEnd[0][0] = 1.0f;
    refraction.colorEnd[0][1] = 0.0f;
    m.emitters.push_back(refraction);
    m.clouds[0].emitterIndices = {0, 1};
    m.effectLights.push_back(EffectLightCPU{});
    m.streaks.resize(2);
    m.lightning.resize(1);
    const auto busy = pv::make_scene(m, 2);
    CHECK_EQ(busy->bursts, 2);
    CHECK_EQ(busy->distortion, 1);
    CHECK(busy->emitters[1].distortion);
    CHECK_EQ(busy->streaks, 2);
    CHECK_EQ(busy->bolts, 1);
    auto has = [&](const char* text) {
        for (const std::string& n : busy->notes)
            if (n.find(text) != std::string::npos) return true;
        return false;
    };
    CHECK(has("streak(s) are not drawn"));
    CHECK(has("lightning bolt(s) are not drawn"));
    CHECK(has("refraction emitter(s) are not drawn"));
    CHECK(has("effect light(s)"));
    CHECK(has("burst emitter(s)"));
}

// The preview stands still in still air: what waits for wind or speed is counted, and shown all the same if it is all there is.
CM_TEST(particle_preview, an_effect_that_waits_for_wind_is_shown_and_named) {
    ModelPreview m = steady_model();
    m.emitters[0].emitterFlags = 0x2;
    m.emitters[0].spawnWindSpeed[1] = 100, m.emitters[0].spawnWindEmit[1] = 3;
    const auto says = [](const pv::Scene& s, const char* text) {
        return std::any_of(s.notes.begin(), s.notes.end(), [&](const std::string& n) { return n.find(text) != std::string::npos; });
    };
    const auto alone = pv::make_scene(m, 1);
    CHECK(says(*alone, "only in the wind") && alone->silent == 0);
    CHECK(!run_for(*alone, 30).empty());
    ParticleEmitterCPU other = steady_model().emitters[0];
    m.emitters.push_back(other);
    m.clouds[0].emitterIndices.push_back(1);
    const auto two = pv::make_scene(m, 1);
    CHECK(says(*two, "1 of 2 emitters are silent") && two->silent == 1);
    fxsim::Sim s = pv::preview_sim(*two, 1);
    for (int i = 0; i < 30; ++i) s.step(1.0f / 60);
    for (const auto& p : s.frame().particles) CHECK_EQ(int(p.emitter), 1);
    CHECK(!s.frame().particles.empty());
}

// What waits for a clip stays away, and is counted; if it is all there is, it is shown.
CM_TEST(particle_preview, an_effect_that_waits_for_a_clip_is_shown_and_named) {
    ModelPreview m = steady_model();
    ModelJoint bone;
    bone.name = "fx";
    m.joints = {bone};
    m.emitters[0].boneJoint = 0;
    castlemist::granny::Anim rest;
    rest.name = "zeropose";
    m.animClips = {rest};
    m.animClipVis = {{{castlemist::model::tokenizeBoneName("fx"), {0.0f}}}};
    const auto says = [](const pv::Scene& s, const char* text) {
        return std::any_of(s.notes.begin(), s.notes.end(), [&](const std::string& n) { return n.find(text) != std::string::npos; });
    };
    CHECK(fxsim::make_input(m, fxsim::Bones::AtRest).emitters[0].hidden);
    const auto alone = pv::make_scene(m, 1);
    CHECK(says(*alone, "only in the model's clips"));
    CHECK(!run_for(*alone, 30).empty());
    m.emitters.push_back(steady_model().emitters[0]);
    m.clouds[0].emitterIndices.push_back(1);
    const auto two = pv::make_scene(m, 1);
    CHECK(says(*two, "1 of 2 emitters are hidden"));
    for (const auto& p : run_for(*two, 30)) CHECK_EQ(int(p.emitter), 1);
}

CM_TEST(particle_preview, renderer_draws_the_sims_particles) {
    const auto scene = pv::make_scene(steady_model(), 1);
    const std::vector<fxsim::Particle> parts = run_for(*scene, 30);
    CHECK(!parts.empty());
    const pv::Camera cam;
    pv::Image bg, img, again;
    pv::RenderStats none, st, st2;
    pv::render(*scene, {}, cam, {}, plain_options(), 160, 120, bg, none);
    pv::render(*scene, parts, cam, {}, plain_options(), 160, 120, img, st);
    pv::render(*scene, parts, cam, {}, plain_options(), 160, 120, again, st2);
    CHECK_EQ(img.w, 160);
    CHECK_EQ(img.h, 120);
    CHECK_EQ(img.rgba.size(), size_t{160 * 120 * 4});
    CHECK_EQ(none.drawn, 0);
    CHECK_EQ(st.live, static_cast<int>(parts.size()));
    CHECK_EQ(st.drawn, static_cast<int>(parts.size()));
    CHECK(st.pixels > 0);
    CHECK(img.rgba == again.rgba);   // the same frame twice: the same pixels
    // White additive sprites only ever add light, and they add some; the frame is opaque.
    size_t brighter = 0;
    bool darker = false, opaque = true;
    for (size_t i = 0; i < img.rgba.size(); i += 4) {
        for (int k = 0; k < 3; ++k) {
            if (img.rgba[i + k] > bg.rgba[i + k]) ++brighter;
            if (img.rgba[i + k] < bg.rgba[i + k]) darker = true;
        }
        if (img.rgba[i + 3] != 255) opaque = false;
    }
    CHECK(brighter > 100);
    CHECK(!darker);
    CHECK(opaque);

    // An emitter switched off draws nothing (the classic solo mask); a mask of another
    // size draws all.
    pv::Image off;
    pv::RenderStats st_off, st_all;
    pv::render(*scene, parts, cam, {false}, plain_options(), 160, 120, off, st_off);
    CHECK_EQ(st_off.drawn, 0);
    CHECK_EQ(st_off.hidden, static_cast<int>(parts.size()));
    CHECK(off.rgba == bg.rgba);
    pv::render(*scene, parts, cam, {true, false, true}, plain_options(), 160, 120, off, st_all);
    CHECK_EQ(st_all.drawn, static_cast<int>(parts.size()));

    // The grid and the markers draw too, and only when asked for.
    pv::RenderOptions with;
    pv::Image lined;
    pv::RenderStats st_lined;
    pv::render(*scene, {}, cam, {}, with, 160, 120, lined, st_lined);
    CHECK(lined.rgba != bg.rgba);

    // Another camera: another picture of the same particles.
    pv::Camera turned = cam;
    turned.yaw += 1.2f;
    pv::Image other;
    pv::RenderStats st_other;
    pv::render(*scene, parts, turned, {}, plain_options(), 160, 120, other, st_other);
    CHECK(other.rgba != img.rgba);
}

// The game's up, -Z, is up: what rises is above the middle, from whatever side one looks, and the grid lies under it.
CM_TEST(particle_preview, up_is_the_games_up) {
    const auto scene = pv::make_scene(steady_model(), 1);
    std::vector<fxsim::Particle> parts = run_for(*scene, 30);
    parts.resize(1);
    CHECK(scene->ground > scene->centre[2]);
    pv::RenderStats st;
    pv::Image bg, img;
    // Where the light it adds lies in the picture: right and up of the middle.
    const auto seen = [&](float x, float y, float z, const pv::Camera& cam) {
        parts[0].pos = {scene->centre[0] + x, scene->centre[1] + y, scene->centre[2] + z};
        pv::render(*scene, {}, cam, {}, plain_options(), 160, 120, bg, st);
        pv::render(*scene, parts, cam, {}, plain_options(), 160, 120, img, st);
        double sum = 0, right = 0, up = 0;
        for (int row = 0; row < 120; ++row)
            for (int col = 0; col < 160; ++col) {
                const size_t i = static_cast<size_t>(row * 160 + col) * 4;
                const double add = img.rgba[i] - bg.rgba[i];
                sum += add, right += add * (col - 79.5), up += add * (59.5 - row);
            }
        return sum > 0 ? std::pair(right / sum, up / sum) : std::pair(0.0, 0.0);
    };
    const float far_off = scene->radius * 0.6f;
    for (const float yaw : {0.0f, 0.45f, 2.0f, 4.0f}) {
        pv::Camera cam;
        cam.yaw = yaw;
        CHECK(seen(0, 0, -far_off, cam).second > 10);
        CHECK(seen(0, 0, far_off, cam).second < -10);
    }
    pv::Camera front;
    front.yaw = front.pitch = 0;
    CHECK(seen(far_off, 0, 0, front).first > 10);
    CHECK(std::abs(seen(far_off, 0, 0, front).second) < 2);
}

// A shake moves the eye and nothing else: the picture shifts, and is as it was when the shake is over.
CM_TEST(particle_preview, a_shake_moves_the_eye) {
    const auto scene = pv::make_scene(steady_model(), 1);
    const std::vector<fxsim::Particle> parts = run_for(*scene, 30);
    pv::RenderStats st;
    pv::Image still, side, up, after;
    pv::Camera cam;
    pv::render(*scene, parts, cam, {}, plain_options(), 160, 120, still, st);
    cam.shake = {scene->radius * 0.5f, 0};
    pv::render(*scene, parts, cam, {}, plain_options(), 160, 120, side, st);
    CHECK(st.pixels > 0);
    cam.shake = {0, scene->radius * 0.5f};
    pv::render(*scene, parts, cam, {}, plain_options(), 160, 120, up, st);
    cam.shake = {};
    pv::render(*scene, parts, cam, {}, plain_options(), 160, 120, after, st);
    CHECK(side.rgba != still.rgba && up.rgba != still.rgba && side.rgba != up.rgba);
    CHECK(after.rgba == still.rgba);
}

// The effect's own shake plays only with the switch on.
CM_TEST(particle_preview, the_player_shakes_when_told_to) {
    castlemist::skillfx::CameraShake rattle;   // holds for a minute
    rattle.reach = 500, rattle.peak = rattle.level = 400, rattle.rise_ms = 0, rattle.fall_ms = 0, rattle.hold_ms = 60000, rattle.out_ms = 0;
    pv::Player player;
    player.set_size(96, 64);
    player.set_scene(pv::make_scene(steady_model(), 1));
    player.set_shakes({{rattle, 0.1f}});
    const auto at_a_second = [&] {
        player.seek(1.0f);
        const uint64_t before = player.stats().frame_serial;
        CHECK(wait_for([&] { return player.stats().frame_serial > before && std::fabs(player.stats().time - 1.0f) < 1e-3f; }));
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        pv::Image img;
        player.orbit(0, 0);
        CHECK(wait_for([&] { return player.take_frame(img); }));
        return img.rgba;
    };
    const auto still = at_a_second();
    player.set_shaking(true);
    const auto shaken = at_a_second();
    player.set_shaking(false);
    CHECK(still != shaken);
    CHECK(at_a_second() == still);
}

CM_TEST(particle_preview, the_materials_blend_changes_the_picture) {
    // The same particles through three materials: additive lightens, premultiplied
    // alpha with white lightens, multiply-by-destination never lightens.
    auto with_state = [](uint64_t state) {
        ModelPreview m = steady_model();
        m.materials[0].hasRenderState = true;
        m.materials[0].renderState = state;
        return pv::make_scene(m, 1);
    };
    const auto additive = with_state(state_of(2, 2));
    const auto multiply = with_state(state_of(9, 1));   // DstColor, Zero
    CHECK(additive->emitters[0].blend.from_material);
    CHECK(multiply->emitters[0].blend.src == pv::Factor::DstColor);
    const std::vector<fxsim::Particle> parts = run_for(*additive, 30);
    const pv::Camera cam;
    pv::Image bg, a, m;
    pv::RenderStats st;
    pv::render(*additive, {}, cam, {}, plain_options(), 120, 90, bg, st);
    pv::render(*additive, parts, cam, {}, plain_options(), 120, 90, a, st);
    pv::render(*multiply, parts, cam, {}, plain_options(), 120, 90, m, st);
    bool lighter = false, multiply_lighter = false, multiply_darker = false;
    for (size_t i = 0; i < a.rgba.size(); ++i) {
        if (a.rgba[i] > bg.rgba[i]) lighter = true;
        if (m.rgba[i] > bg.rgba[i]) multiply_lighter = true;
        if (m.rgba[i] < bg.rgba[i]) multiply_darker = true;
    }
    CHECK(lighter);
    CHECK(!multiply_lighter);
    CHECK(multiply_darker);
    CHECK(a.rgba != m.rgba);
}

// A material that blends by SrcAlpha gets the colour as it is, because the blend
// applies the alpha. It then draws what a premultiplied material (One, InvSrcAlpha) draws. It
// used to be multiplied by alpha twice and came out far too dark (84108's dust).
CM_TEST(particle_preview, an_alpha_blend_counts_the_alpha_once) {
    auto scene_with = [](uint64_t state, bool doubled) {
        ModelPreview m = steady_model();
        for (int k = 0; k < 3; ++k)
            m.emitters[0].colorBegin[0][k] = m.emitters[0].colorBegin[1][k] = m.emitters[0].colorEnd[0][k] =
                m.emitters[0].colorEnd[1][k] = 0.25f;
        m.materials[0].hasRenderState = true;
        m.materials[0].renderState = state;
        m.materials[0].colourTimesTwo = doubled;
        return pv::make_scene(m, 1);
    };
    const auto alpha = scene_with(state_of(5, 6), false);          // SrcAlpha, InvSrcAlpha
    const auto premultiplied = scene_with(state_of(2, 6), false);  // One, InvSrcAlpha
    const auto doubled = scene_with(state_of(5, 6), true);         // the shader writes 2 x texture x colour
    CHECK(alpha->emitters[0].blend.src == pv::Factor::SrcAlpha);
    CHECK_NEAR(alpha->emitters[0].blend.colour_gain, 1.0f, 1e-6f);
    CHECK_NEAR(doubled->emitters[0].blend.colour_gain, 2.0f, 1e-6f);
    const std::vector<fxsim::Particle> parts = run_for(*alpha, 30);
    const pv::Camera cam;
    pv::Image a, p, d;
    pv::RenderStats st;
    pv::render(*alpha, parts, cam, {}, plain_options(), 120, 90, a, st);
    pv::render(*premultiplied, parts, cam, {}, plain_options(), 120, 90, p, st);
    pv::render(*doubled, parts, cam, {}, plain_options(), 120, 90, d, st);
    CHECK(a.rgba == p.rgba);
    uint64_t sum_a = 0, sum_d = 0;
    for (size_t i = 0; i < a.rgba.size(); ++i) { sum_a += a.rgba[i]; sum_d += d.rgba[i]; }
    CHECK(sum_d > sum_a);
}

CM_TEST(particle_preview, caps_keep_a_heavy_frame_cheap) {
    const auto scene = pv::make_scene(steady_model(), 1);
    const std::vector<fxsim::Particle> parts = run_for(*scene, 40);
    CHECK(parts.size() > 20);
    const pv::Camera cam;
    pv::Image img;
    pv::RenderStats st;
    // The sprite cap thins evenly and says how many it left out.
    pv::RenderOptions few = plain_options();
    few.max_sprites = 10;
    pv::render(*scene, parts, cam, {}, few, 160, 120, img, st);
    CHECK_EQ(st.drawn, 10);
    CHECK_EQ(st.thinned, static_cast<int>(parts.size()) - 10);
    // The pixel budget stops the frame and says how many sprites it skipped.
    pv::RenderOptions tight = plain_options();
    tight.max_pixels = 50;
    pv::render(*scene, parts, cam, {}, tight, 160, 120, img, st);
    CHECK(st.over_budget > 0);
    CHECK_EQ(st.drawn + st.over_budget, static_cast<int>(parts.size()));
    // The sim's own cap is the client's (0x4000 live particles a sim).
    CHECK_EQ(fxsim::kMaxParticles, size_t{0x4000});
    // A degenerate size never draws outside the image or crashes.
    pv::render(*scene, parts, cam, {}, plain_options(), 1, 1, img, st);
    CHECK_EQ(img.rgba.size(), size_t{4});
    pv::Camera inside = cam;
    inside.distance = 0.0f;   // the eye in the middle of the effect: some sprites are behind it
    pv::render(*scene, parts, inside, {}, plain_options(), 64, 64, img, st);
    CHECK_EQ(img.rgba.size(), size_t{64 * 64 * 4});
}

CM_TEST(particle_preview, cards_show_each_emitters_texture_blend_colour_and_size) {
    ModelPreview m = steady_model();
    ParticleEmitterCPU burst = m.emitters[0];
    burst.emitterFlags |= 0x8;
    burst.colorEnd[0][1] = burst.colorEnd[1][1] = 0.0f;   // white to magenta
    burst.colorPeriod = 1.0f;                             // once over the life
    burst.colorFalloff[0] = 0.0f;
    burst.colorFalloff[1] = 1.0f;
    burst.scaleCurve = {{0.0f, 0.0f}, {1.0f, 1.0f}};      // grows from nothing
    m.emitters.push_back(burst);
    m.clouds[0].emitterIndices = {0, 1};
    const auto scene = pv::make_scene(m, 1);
    const std::vector<pv::EmitterCard> cards = pv::emitter_cards(*scene);
    CHECK_EQ(cards.size(), size_t{2});
    if (cards.size() != 2) return;
    for (const pv::EmitterCard& c : cards) {
        CHECK(!c.title.empty() && !c.kind.empty() && !c.blend.empty() && !c.spawn.empty());
        CHECK(!c.lifetime.empty() && !c.looping.empty() && !c.colour.empty() && !c.size.empty());
        CHECK(c.texture.find("file 777") != std::string::npos);
        CHECK_EQ(std::max(c.thumb.w, c.thumb.h), pv::kCardPicture);
        CHECK_EQ(c.thumb.rgba.size(), static_cast<size_t>(c.thumb.w) * c.thumb.h * 4);
        CHECK_EQ(c.colour_strip.w, 120);
        CHECK_EQ(c.colour_strip.rgba.size(), static_cast<size_t>(c.colour_strip.w) * c.colour_strip.h * 4);
        CHECK_EQ(c.size_plot.rgba.size(), static_cast<size_t>(c.size_plot.w) * c.size_plot.h * 4);
        CHECK(c.drawn);
    }
    CHECK(cards[0].spawn.find("every 0.02 s") != std::string::npos);
    CHECK(cards[0].spawn.find("about 100 a second") != std::string::npos);   // 2 per group, 50 groups a second
    CHECK(cards[0].looping.find("continuous") != std::string::npos);
    CHECK(cards[0].lifetime.find("0.5 s") != std::string::npos);
    CHECK(cards[1].spawn.find("one burst") != std::string::npos);
    CHECK(cards[1].looping.find("replays") != std::string::npos);
    CHECK(cards[1].colour.find("#ffffff to #ff00ff") != std::string::npos);
    // The colour strip runs from the begin colour to the end colour (top half: no opacity).
    const pv::Image& strip = cards[1].colour_strip;
    CHECK_EQ(static_cast<int>(strip.rgba[1]), 255);                                  // green at birth
    CHECK_EQ(static_cast<int>(strip.rgba[(static_cast<size_t>(strip.w) - 1) * 4 + 1]), 0);   // none at death
    // The mean appearance rule the cards use is the sim's, at the middle of every range.
    float rgba[4], size = 0;
    pv::emitter_appearance(m.emitters[1], 0.0f, rgba, size);
    CHECK_NEAR(size, 0.0f, 1e-6f);
    CHECK_NEAR(rgba[1], 1.0f, 1e-6f);
    pv::emitter_appearance(m.emitters[1], 1.0f, rgba, size);
    CHECK_NEAR(size, 0.4f, 1e-5f);
    CHECK_NEAR(rgba[1], 0.0f, 1e-6f);
}

CM_TEST(particle_preview, player_steps_draws_pauses_seeks_and_replays) {
    pv::Player player;
    player.set_size(96, 64);
    pv::Image frame;
    // Nothing to play: it still draws its empty view once.
    CHECK(wait_for([&] { return player.take_frame(frame); }));
    CHECK_EQ(frame.w, 96);
    CHECK_EQ(frame.h, 64);

    player.set_scene(pv::make_scene(steady_model(), 1));
    CHECK(wait_for([&] { return player.stats().time > 0.2f && player.stats().render.live > 0; }));
    CHECK(player.take_frame(frame));
    pv::PlayerStats st = player.stats();
    CHECK_EQ(st.scene_serial, uint64_t{1});
    CHECK(st.render.drawn > 0);
    CHECK(!st.looping);   // a steady emitter is not replayed
    CHECK(pv::cost_line(st).find("sim") != std::string::npos);
    CHECK(pv::cost_line(st).find("fps") != std::string::npos);

    // Paused: the time stands still, yet the view still answers the camera.
    player.set_paused(true);
    CHECK(player.paused());
    CHECK(wait_for([&] { return player.stats().paused; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const float held = player.stats().time;
    const uint64_t frames = player.stats().frame_serial;
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK_NEAR(player.stats().time, held, 1e-6f);
    player.orbit(0.5f, 0.1f);
    CHECK(wait_for([&] { return player.stats().frame_serial > frames; }));
    CHECK_NEAR(player.stats().time, held, 1e-6f);
    CHECK_NEAR(player.camera().yaw, pv::Camera{}.yaw + 0.5f, 1e-5f);

    // A seek is exact (the sim is deterministic at the fixed step) and leaves it paused.
    player.seek(1.0f);
    CHECK(wait_for([&] { return std::fabs(player.stats().time - 1.0f) < 1e-3f; }));
    CHECK(player.paused());
    const int live_at_1s = player.stats().render.live;
    player.seek(0.5f);
    CHECK(wait_for([&] { return std::fabs(player.stats().time - 0.5f) < 1e-3f; }));
    player.seek(1.0f);
    CHECK(wait_for([&] { return std::fabs(player.stats().time - 1.0f) < 1e-3f; }));
    CHECK_EQ(player.stats().render.live, live_at_1s);

    // Restart goes back to 0; a seed of 0 is refused.
    player.set_seed(0);
    CHECK_EQ(player.stats().seed, 1u);
    player.set_paused(false);
    player.restart();
    CHECK(wait_for([&] { return player.stats().time < 0.5f; }));

    // A model that fires once is replayed when it has run out (and only with Loop on).
    ModelPreview once = steady_model();
    once.emitters[0].emitterFlags |= 0x8;
    once.emitters[0].lifetime[0] = once.emitters[0].lifetime[1] = 0.1f;
    player.set_scene(pv::make_scene(once, 2));
    CHECK(wait_for([&] { return player.stats().scene_serial == 2 && player.stats().loops >= 1; }, 20000));
    CHECK(player.stats().looping);
    player.set_loop(false);
    CHECK(wait_for([&] { return !player.stats().looping; }));

    // No scene again: nothing live, and the thread ends cleanly with the player.
    player.set_scene(nullptr);
    CHECK(wait_for([&] { return player.stats().scene_serial == 3 && player.stats().render.live == 0; }));
}

CM_TEST(particle_preview, player_caps_its_image_and_its_catch_up) {
    pv::Player player;
    player.set_size(4000, 1000);   // a 4K-wide pane: the image is scaled down, the pane scales it up
    pv::Image frame;
    CHECK(wait_for([&] { return player.take_frame(frame) && frame.w == pv::kMaxImageSide; }));
    CHECK_EQ(frame.h, pv::kMaxImageSide / 4);
    // At most kMaxStepsPerFrame fixed steps a frame, each 1/60 s.
    CHECK_NEAR(pv::kStep, 1.0f / 60.0f, 1e-9f);
    CHECK(pv::kMaxStepsPerFrame >= 4 && pv::kMaxStepsPerFrame <= 16);
}

// ---------------------------------------------------------------- real data --

/// Real models with particle effects, each through the viewer's own path: the load the
/// session's worker does (the materials' render states asked for), the scene, two
/// seconds of the sim, one frame. GW2_TEST_FX_MODELS (fileIds, comma separated) names
/// others and prints what each drew.
CM_TEST(particle_preview, real_effects_load_play_and_draw) {
    const char* dat_path = castlemist::test_ripper::real_dat();
    std::vector<uint32_t> ids = {2212721, 1601555};   // two that light a few percent of the frame (2 and 4 emitters)
    const char* named = std::getenv("GW2_TEST_FX_MODELS");
    if (named && *named) {
        ids.clear();
        for (const char* p = named; *p;) {
            char* end = nullptr;
            const unsigned long v = std::strtoul(p, &end, 10);
            if (end == p) break;
            ids.push_back(static_cast<uint32_t>(v));
            p = *end ? end + 1 : end;
        }
    } else {
        named = nullptr;
    }
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    ModelLoadOptions opts;
    opts.wantGame = true;
    int drew = 0;
    for (uint32_t id : ids) {
        const std::shared_ptr<ModelPreview> model = load_model_by_fileid(dat, id, opts);
        if (!model) {
            if (named) std::printf("  fx %u: not a model\n", id);
            else CHECK_MSG(false, "model " + std::to_string(id) + " did not load");
            continue;
        }
        const auto scene = pv::make_scene(*model, id);
        if (!named) {
            CHECK_MSG(!scene->input.emitters.empty(), "model " + std::to_string(id) + " has no emitters");
            CHECK_EQ(scene->emitters.size(), scene->input.emitters.size());
            CHECK(scene->radius > 0);
        }
        // Everything approximated is said, in the form the notes panel tags.
        CHECK(!scene->notes.empty());
        for (const std::string& n : scene->notes)
            CHECK_MSG(n.rfind("UNPROVEN: ", 0) == 0 || n.rfind("Warning: ", 0) == 0 || scene->input.emitters.empty(), n);
        const std::vector<fxsim::Particle> parts = run_for(*scene, 120);
        pv::Image bg, img;
        pv::RenderStats none, st;
        const pv::Camera cam;
        const auto t0 = std::chrono::steady_clock::now();
        pv::render(*scene, {}, cam, {}, plain_options(), 480, 360, bg, none);
        pv::render(*scene, parts, cam, {}, plain_options(), 480, 360, img, st);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        size_t changed = 0;
        int peak = 0;
        for (size_t i = 0; i + 3 < img.rgba.size(); i += 4) {
            const int d = std::abs(img.rgba[i] - bg.rgba[i]) + std::abs(img.rgba[i + 1] - bg.rgba[i + 1]) +
                          std::abs(img.rgba[i + 2] - bg.rgba[i + 2]);
            if (d > 24) ++changed;
            peak = std::max(peak, d);
        }
        int textured = 0;
        for (const pv::SceneEmitter& e : scene->emitters) textured += e.texture ? 1 : 0;
        const std::vector<pv::EmitterCard> cards = pv::emitter_cards(*scene);
        CHECK_EQ(cards.size(), scene->emitters.size());
        if (named)
            std::printf("  fx %u: %zu emitters (%d textured), %zu live at 2 s, %d drawn, %zu px changed (%.1f %%), peak %d, %.1f ms\n", id,
                        scene->emitters.size(), textured, parts.size(), st.drawn, changed, 100.0 * changed / (480.0 * 360.0), peak, ms);
        if (changed > 200) ++drew;
        if (!named) {
            CHECK_MSG(!parts.empty(), "model " + std::to_string(id) + " has no live particle after 2 s");
            CHECK_EQ(st.live, static_cast<int>(parts.size()));
            CHECK_MSG(st.drawn > 0, "model " + std::to_string(id) + " drew no sprite");
            CHECK_MSG(textured > 0, "model " + std::to_string(id) + " has no decoded sprite texture");
        }
    }
    if (!named) CHECK_MSG(drew == static_cast<int>(ids.size()), "a real effect changed fewer than 200 pixels of a 480 x 360 frame");
}
