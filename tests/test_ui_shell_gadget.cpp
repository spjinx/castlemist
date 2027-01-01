/// @file
/// @brief The gadget on show and its states (castlemist/ui/shell_gadget.h): which clips lead from one
///        state to another, and a chest of the game opened in the 3D view.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/shell_gadget.h"
#include "detail/app_state.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace ui = castlemist::ui;
namespace shell = castlemist::ui::shell;
namespace ex = castlemist::extract;
namespace r = castlemist::render;

namespace {
ex::GadgetState state(const char* name, const char* words, int start, int loop, int end) {
    ex::GadgetState s;
    s.name = name;
    s.words = words;
    s.start = start;
    s.loop = loop;
    s.end = end;
    s.seconds = 1.25f;
    return s;
}
}

CM_TEST(shell_gadget, the_end_of_one_state_leads_to_the_next) {
    const std::vector<ex::GadgetState> s = {state("off", "Off", -1, 0, -1), state("on", "On", 1, 2, 3), state("red", "", 4, 5, 6)};
    using Clips = std::vector<int>;
    CHECK(shell::gadget_state_clips(s, 1, -1) == (Clips{1, 2}));
    CHECK(shell::gadget_state_clips(s, 0, 2) == (Clips{3, 0}));
    CHECK(shell::gadget_state_clips(s, 2, 1) == (Clips{3, 4, 5}));
    CHECK(shell::gadget_state_clips(s, 0, 3) == (Clips{0}));      // it was ending already
    CHECK(shell::gadget_state_clips(s, 1, 2) == (Clips{1, 2}));   // the same state again
    CHECK(shell::gadget_state_clips(s, 3, 2).empty());
    CHECK(shell::gadget_state_clips(s, -1, 2).empty());
}

CM_TEST(shell_gadget, the_tip_says_how_it_plays) {
    ex::GadgetState s = state("open", "Open", -1, 0, -1);
    CHECK_EQ(shell::gadget_state_tip(s), std::string("Open (open), plays once, 1.2 s"));
    s.repeat = true;
    s.words.clear();
    CHECK_EQ(shell::gadget_state_tip(s), std::string("open, loops, 1.2 s"));
    s.still = true;
    CHECK_EQ(shell::gadget_state_tip(s), std::string("open, a still pose"));
}

CM_TEST(shell_gadget_dat, a_chest_opens_and_stays_open) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const auto child = [](const char* cls, DWORD style, HWND parent) {
        return CreateWindowExA(0, cls, "", style, 0, 0, 64, 64, parent, nullptr, GetModuleHandleA(nullptr), nullptr);
    };
    const HWND window = child("STATIC", WS_POPUP, nullptr);
    if (!r::initialize(window)) {
        DestroyWindow(window);
        SKIP_NO_DEVICE("no D3D11 device");
    }
    auto app = std::make_unique<ui::AppState>();
    ui::bind_app_state(app.get());
    load_dat_file(app->data_gw2, path);
    app->dat_loaded = true;
    app->hwnd_main = app->hwnd_model = window;
    app->hwnd_anim_combo = child("COMBOBOX", WS_CHILD | CBS_DROPDOWNLIST, window);
    app->hwnd_anim_play = child("BUTTON", WS_CHILD | BS_AUTOCHECKBOX, window);
    ExtractedEntry e;
    e.kind = PreviewKind::Model;
    e.model = load_model_by_fileid(app->data_gw2, 60010, false);
    CHECK(e.model != nullptr);
    for (size_t i = 0; i <= e.model->animClips.size(); ++i) SendMessageA(app->hwnd_anim_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("clip"));
    r::set_model(*e.model);
    app->set_current_entry(std::move(e));
    app->current_mft_index = get_by_base_id(app->data_gw2, 60010) - 1;
    app->has_loaded_entry = true;

    {
        shell::GadgetFollower g;
        const ULONGLONG t0 = GetTickCount64();
        while (!g.refresh() && GetTickCount64() - t0 < 60000) Sleep(10);
        CHECK_EQ(g.on_show().label, std::string("Gadget: container, resource"));
        CHECK_EQ(g.on_show().current, -1);
        CHECK(!g.refresh());   // nothing new
        int open = -1, closed = -1;
        for (size_t i = 0; i < g.on_show().states.size(); ++i) {
            if (g.on_show().states[i].words == "Open") open = static_cast<int>(i);
            if (g.on_show().states[i].words == "Closed") closed = static_cast<int>(i);
        }
        CHECK(open >= 0 && closed >= 0);
        const auto chooser = [&] { return static_cast<int>(SendMessageA(app->hwnd_anim_combo, CB_GETCURSEL, 0, 0)); };
        const auto play_on = [&] { return SendMessageA(app->hwnd_anim_play, BM_GETCHECK, 0, 0) == BST_CHECKED; };
        g.play(open);
        CHECK(r::is_playing() && play_on());
        const int clip = r::current_animation();
        CHECK_EQ(chooser(), clip + 1);
        r::set_anim_time(r::animation_duration(clip) + 0.01f);
        r::render();
        ui::sync_anim_timer();
        CHECK(!r::is_playing() && !play_on() && r::current_animation() == clip);
        CHECK_NEAR(r::anim_time(), r::animation_duration(clip), 1e-4f);
        g.refresh();
        CHECK_EQ(g.on_show().current, open);
        g.play(closed);
        g.refresh();
        CHECK_EQ(g.on_show().current, closed);
        app->has_loaded_entry = false;
        CHECK(g.refresh() && g.on_show().states.empty());
        g.play(open);   // the list is gone
    }
    ui::stop_anim_timer();
    ui::bind_app_state(nullptr);
    r::clear_model();
    DestroyWindow(window);
}

// The capture point's light: its ring comes up in the team's colour, and again after the rig is laid anew.
CM_TEST(shell_gadget_dat, a_capture_point_has_a_ring) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const HWND window = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 480, 360, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (!r::initialize(window)) {
        DestroyWindow(window);
        SKIP_NO_DEVICE("no D3D11 device");
    }
    auto app = std::make_unique<ui::AppState>();
    ui::bind_app_state(app.get());
    load_dat_file(app->data_gw2, path);
    app->dat_loaded = true;
    app->hwnd_main = app->hwnd_model = window;
    ExtractedEntry e;
    // A light has no meshes: it opens as an animation file, on the rig it brings.
    e.decompressed = ex::anim_file_reader(app->data_gw2)(592648);
    const auto tpl = castlemist::tpl::get();
    const ex::AnimFileView file = ex::read_anim_file(e.decompressed, *tpl, /*decode=*/false);
    const std::shared_ptr<ModelPreview> model = ex::build_anim_host(e.decompressed, app->data_gw2, *tpl);
    CHECK(model != nullptr && model->meshes.empty());
    e.kind = PreviewKind::Model;
    e.model = model;
    r::set_model(*model);
    app->set_current_entry(std::move(e));
    app->current_mft_index = get_by_base_id(app->data_gw2, 592648) - 1;
    app->has_loaded_entry = true;
    {
        shell::GadgetFollower g;
        const ULONGLONG t0 = GetTickCount64();
        while (!g.refresh(&file) && GetTickCount64() - t0 < 60000) Sleep(10);
        CHECK_EQ(g.on_show().label, std::string("Gadget: capture point"));
        CHECK(g.on_show().ring && r::has_ground_picture());
        r::set_model(*model);
        CHECK(!r::has_ground_picture());
        g.refresh(&file);
        CHECK(r::has_ground_picture());
        const char* shots = std::getenv("GW2_TEST_SHOTS");
        const struct { ex::CaptureTeam team; int taken; const char* name; } kShots[] = {
            {ex::CaptureTeam::None, 100, "none"}, {ex::CaptureTeam::Blue, 35, "blue35"}, {ex::CaptureTeam::Red, 70, "red70"},
            {ex::CaptureTeam::Green, 100, "green"}, {ex::CaptureTeam::Yellow, 100, "yellow"}};
        for (const auto& shot : kShots) {
            g.set_ring(shot.team, shot.taken);
            CHECK(g.on_show().team == shot.team && g.on_show().taken == shot.taken && r::has_ground_picture());
            if (shots && *shots) r::save_screenshot((std::string(shots) + "/ring-" + shot.name + ".bmp").c_str());
        }
        app->has_loaded_entry = false;
        CHECK(g.refresh() && !g.on_show().ring);
    }
    ui::bind_app_state(nullptr);
    r::clear_model();
    DestroyWindow(window);
}

CM_TEST(shell_gadget_dat, the_word_gadget_finds_them) {
    namespace cmap = castlemist::cmap;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    auto app = std::make_unique<ui::AppState>();
    ui::bind_app_state(app.get());
    Gw2Dat& dat = app->data_gw2;
    load_dat_file(dat, path);
    app->dat_loaded = true;
    std::vector<MftData> entries;
    std::vector<uint32_t> files;
    for (uint32_t file = 1282830; file <= 1282861; ++file)
        if (const uint32_t base = get_by_base_id(dat, file); base && base <= dat.mft_data_list.size()) {
            entries.push_back(dat.mft_data_list[base - 1]);
            files.push_back(file);
        }
    cmap::clear();
    const ULONGLONG t0 = GetTickCount64();
    cmap::build(path, entries, files, nullptr);
    const ULONGLONG t1 = GetTickCount64();
    std::vector<uint32_t> found = ui::base_ids_matching_name(L"gadget", nullptr);
    std::sort(found.begin(), found.end());
    std::printf("    %zu files found in %llu ms; the content map took %llu ms\n", found.size(), GetTickCount64() - t1, t1 - t0);
    for (const uint32_t file : {60010u, 3377888u, 60669u, 60651u, 592648u, 3376931u})
        CHECK(std::binary_search(found.begin(), found.end(), get_by_base_id(dat, file)));
    CHECK(!std::binary_search(found.begin(), found.end(), get_by_base_id(dat, 1614842)));   // a match's picture
    CHECK(found.size() > 2000 && found.size() < 8000);
    CHECK(ui::base_ids_matching_name(L"gadgetz", nullptr).empty());
    cmap::clear();
    ui::bind_app_state(nullptr);
}
