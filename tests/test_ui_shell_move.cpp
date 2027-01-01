/// @file
/// @brief The Move panel's words and its loading session (castlemist/ui/shell_move.h).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ripper/move_data.h"
#include "castlemist/ui/shell_move.h"

#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <mutex>
#include <string>

#include <nlohmann/json.hpp>

using namespace castlemist::ui::shell;
namespace rp = castlemist::ripper;

namespace {

/// An archive without any file.
struct NoFiles final : AnimSource {
    std::vector<uint8_t> read_file(uint32_t) override { return {}; }
    std::vector<uint8_t> read_base(uint32_t) override { return {}; }
    std::shared_ptr<ModelPreview> build_host(const std::vector<uint8_t>&) override { return nullptr; }
    std::shared_ptr<ModelPreview> build_full(const std::vector<uint8_t>&) override { return nullptr; }
};

/// The UI thread of a test: what is posted waits until the test runs it.
struct Loop {
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::function<void()>> calls;
    void post(std::function<void()> f) {
        {
            std::lock_guard<std::mutex> lock(m);
            calls.push_back(std::move(f));
        }
        cv.notify_all();
    }
    bool run_one() {
        std::function<void()> f;
        {
            std::unique_lock<std::mutex> lock(m);
            if (!cv.wait_for(lock, std::chrono::seconds(20), [this] { return !calls.empty(); })) return false;
            f = std::move(calls.front());
            calls.pop_front();
        }
        f();
        return true;
    }
};

}  // namespace

CM_TEST(ui_shell_move, what_plays_in_words) {
    CHECK_EQ(move_clip_label("ugmrun    f"), std::string("ugmrun f"));
    CHECK_EQ(move_clip_label("ugmidle   "), std::string("ugmidle"));
    rp::MoveStatus s;
    CHECK_EQ(move_transition_label(s), std::string("No change clip: one blends into the other."));
    s.transition = "Air Fall to Ground Idle";
    s.transitionName = "Land";
    s.changing = true;
    CHECK_EQ(move_transition_label(s), std::string("Air Fall to Ground Idle, \"Land\" (plays now)"));
    s.transitionName.clear();
    s.changing = false;
    CHECK_EQ(move_transition_label(s), std::string("Air Fall to Ground Idle (done)"));
    s.blendIn = 0.25f;
    s.blendOut = 0.1f;
    CHECK_EQ(move_blend_label(s), std::string("Blends in 0.25 s, out 0.10 s"));
    s.blendIn = s.blendOut = 0.0f;
    CHECK_EQ(move_blend_label(s), std::string("Changes at once, without a blend."));
}

CM_TEST(ui_shell_move, it_says_whose_limits_a_model_has) {
    rp::MoveModel m;
    m.player = true;
    CHECK(move_about_label(m).find("limits") == std::string::npos);
    m.player = false;
    CHECK(move_about_label(m).find("are the player's") != std::string::npos);
    m.own_gaits = true;
    CHECK(move_about_label(m).find("own walk and run") != std::string::npos);
    m.mount = true;
    CHECK(move_about_label(m).find("a key to the side turns the mount") != std::string::npos);
    CHECK(move_about_label(m).find("is ours") == std::string::npos);
}

CM_TEST(ui_shell_move, the_round_pad_in_words) {
    rp::MovePlace p;
    p.state = "Ground Idle";
    CHECK_EQ(pad_place_label(p), std::string("Standing"));
    p.state = "Ground Run Forward Left";
    p.ahead = 3.0f;
    p.right = -3.0f;
    p.yaw = 45.0f;
    CHECK_EQ(pad_place_label(p), std::string("Run, forward left"));
    CHECK_EQ(pad_clip_label(p, "ugmrun    f"), std::string("ugmrun f, turned 45\xC2\xB0 left"));
    p.yaw = -45.0f;
    CHECK_EQ(pad_clip_label(p, "ugmrun    f"), std::string("ugmrun f, turned 45\xC2\xB0 right"));
    p.yaw = 180.0f;
    CHECK_EQ(pad_clip_label(p, "ugmrun    f"), std::string("ugmrun f, turned 180\xC2\xB0"));
    p.yaw = 0.0f;
    CHECK_EQ(pad_clip_label(p, "ugmrun    f"), std::string("ugmrun f"));

    CHECK_EQ(pad_speed_label(0.0f, 0.0f), std::string("Standing"));
    CHECK_EQ(pad_speed_label(0.0f, 3.7f), std::string("3.7 m/s, forward"));
    CHECK_EQ(pad_speed_label(-2.0f, 0.0f), std::string("2.0 m/s, left"));
    CHECK_EQ(pad_speed_label(1.0f, -1.0f), std::string("1.4 m/s, backward right"));
    CHECK_EQ(pad_speed_label(-0.01f, -5.0f), std::string("5.0 m/s, backward"));

    CHECK_EQ(stance_choice('g'), std::string("Greatsword"));

    rp::GroundTree t;
    t.places = {p};
    CHECK(pad_notes(t).empty());
    t.places[0].ownSpeed = false;
    CHECK_EQ(pad_notes(t).size(), size_t(1));
    CHECK(pad_notes(t)[0].find("feet do not") != std::string::npos);
    t.places[0].byFeet = true;
    CHECK_EQ(pad_notes(t).size(), size_t(1));
    CHECK(pad_notes(t)[0].find("measured from the feet") != std::string::npos);
    t.places[0].from = rp::ClipFrom::Guess;
    CHECK_EQ(pad_notes(t).size(), size_t(2));
}

CM_TEST(ui_shell_move, a_fall_says_which_landing_plays) {
    castlemist::model::AnimMachine m;
    m.states.resize(1);
    m.states[0].transitions.resize(1);
    m.states[0].transitions[0].name = "Land";
    CHECK_EQ(move_fall_label(20.0f, &m), std::string("20 inches: no landing"));
    CHECK_EQ(move_fall_label(200.0f, &m), std::string("200 inches: Land"));
    CHECK_EQ(move_fall_label(500.0f, &m), std::string("500 inches: Land"));
    m.states[0].transitions[0].name = "Land Hard";
    CHECK_EQ(move_fall_label(500.0f, &m), std::string("500 inches: Land Hard"));
}

CM_TEST(ui_shell_move, an_archive_without_a_graph_says_so_and_a_closed_model_stays_away) {
    Loop loop;
    int changes = 0;
    AnimSession::Env env;
    env.open = [] { return std::make_unique<NoFiles>(); };
    env.tpl = [] { return std::make_shared<const nlohmann::json>(nlohmann::json::object()); };
    env.post = [&loop](std::function<void()> f) { loop.post(std::move(f)); };
    env.changed = [&changes] { ++changes; };
    MoveSession session(std::move(env));
    session.open({1}, 0);
    CHECK(session.state().busy);
    CHECK(loop.run_one());
    CHECK_FALSE(session.state().busy);
    CHECK(session.state().model != nullptr);
    CHECK_EQ(session.state().model->error, std::string("This archive has no movement list."));
    CHECK_EQ(changes, 1);

    session.open({2}, 0);
    {   // its answer is on the way when the panel closes
        std::unique_lock<std::mutex> lock(loop.m);
        CHECK(loop.cv.wait_for(lock, std::chrono::seconds(20), [&] { return !loop.calls.empty(); }));
    }
    session.close();
    CHECK(loop.run_one());
    CHECK(session.state().model == nullptr);
    CHECK_EQ(changes, 1);
}

// Creature 1750322 on real data: its walk hides a part that is there while it stands. The part goes past the
// half of the change from one to the other, not at its start.
CM_TEST(ui_shell_move_dat, a_part_goes_half_way_from_standing_to_walking) {
    namespace ex = castlemist::extract;
    namespace r = castlemist::render;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const HWND window = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 480, 360, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (!r::initialize(window)) {
        DestroyWindow(window);
        SKIP_NO_DEVICE("no D3D11 device");
    }
    {
        constexpr uint32_t kCreature = 1750322;
        Gw2Dat dat;
        load_dat_file(dat, path);
        const auto tpl = castlemist::tpl::get();
        const auto read = ex::anim_file_reader(dat);
        const ex::AnimGraphView graph = ex::read_anim_graph(read(184788), *tpl);
        const rp::MoveModel move = rp::load_move_model(kCreature, graph, [&] { return rp::read_move_library(read); }, *tpl, read);
        CHECK_EQ(move.error, std::string());
        int idle = -1, walk = -1;
        for (size_t i = 0; i < move.setup.clips.size(); ++i) {
            if (move.setup.clips[i].name.rfind("ugmidle", 0) == 0) idle = static_cast<int>(i);
            if (move.setup.clips[i].name.rfind("ugmwalk   f", 0) == 0) walk = static_cast<int>(i);
        }
        CHECK(idle >= 0 && walk >= 0);
        const std::shared_ptr<ModelPreview> model = load_model_by_fileid(dat, kCreature, false);
        CHECK(model != nullptr);
        r::set_model(*model);
        r::reset_view();
        r::begin_pose_mix(move.clips, move.clip_parts);
        const char* shots = std::getenv("GW2_TEST_SHOTS");
        const auto shown = [&](float of_walk) {
            r::set_pose_mix({{idle, 0.2f, 1.0f - of_walk, false}, {walk, 0.2f, of_walk, false}}, 0, 0);
            if (shots && *shots) r::save_screenshot((std::string(shots) + "/mix-" + std::to_string(int(of_walk * 100)) + ".bmp").c_str());
            std::string parts;
            for (int i = 0; i < r::submesh_count(); ++i) parts += r::part_shown(i) ? '1' : '0';
            return parts;
        };
        const std::string before = shown(0.0f), after = shown(1.0f);
        CHECK(before != after);
        CHECK_EQ(shown(0.45f), before);
        CHECK_EQ(shown(0.55f), after);
        std::printf("    standing %s walking %s\n", before.c_str(), after.c_str());
        r::end_pose_mix();
        r::clear_model();
    }
    DestroyWindow(window);
}
