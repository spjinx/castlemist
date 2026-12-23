/// @file
/// @brief Real-data check for the proposed blend tree (castlemist/ripper/blend_tree.h): on
///        real models every clip is there once, the groups agree with the states of the
///        game's own animation machines, and a clip plays from the tree. Needs
///        GW2_TEST_DAT, and skips without it.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ui/shell_anim.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace gw2 = castlemist::test::gw2;
namespace ex = castlemist::extract;
namespace rp = castlemist::ripper;
using namespace castlemist::ui::shell;

namespace {

constexpr uint32_t kGraph = 528464;  // the anic file of the 2026-12 archive
struct Model {
    uint32_t base;
    int unarmed, armed;  // the least states to compare, unarmed and in the other stances; 0 = no machine names it
};
constexpr Model kModels[] = {{820747, 170, 600}, {27431, 170, 600}, {590389, 100, 0}, {614044, 0, 0}, {730655, 0, 0}};

bool starts(const std::string& s, const char* head) { return s.rfind(head, 0) == 0; }

/// The group a machine's state belongs to by its own name; "" = no rule here.
std::string group_of_state(std::string s) {
    if (starts(s, "Mount ")) return "On a mount";
    if (starts(s, "Water Death") || s.find("Death") != std::string::npos || s.find("Downed") != std::string::npos) return "Down and death";
    for (const char* w : {"Hit", "Knock", "Blowout", "Stun"})
        if (s.find(w) != std::string::npos) return "Hits";
    if (starts(s, "Ground Recover")) return "Hits";
    if (starts(s, "Water ")) return "In water";
    if (starts(s, "Air Glide")) return "Glide";
    if (starts(s, "Air ")) return "Jump and fall";
    if (starts(s, "Ground Evade") || starts(s, "Ground Slide")) return "Dodge and slide";
    if (starts(s, "Ground Turn")) return "Turning on the spot";
    for (const char* w : {"Ground Walk", "Ground Run", "Ground Sprint", "Ground Limp"})
        if (starts(s, w)) return "Moving";
    for (const char* w : {"Ground Idle", "Ground Alert", "Ground Fidget", "Ground Kneel"})
        if (starts(s, w)) return "Standing";
    return {};
}

} // namespace

CM_TEST(shell_blend_dat, the_tree_agrees_with_the_games_machines_and_plays) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("needs GW2_TEST_DAT");
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto tpl = castlemist::tpl::get();
    const std::vector<uint8_t> anic = ex::anim_read_base(dat, kGraph);
    if (anic.empty()) SKIP_NO_DATA("this archive has no graph under base id 528464");
    const ex::AnimGraphView graph = ex::read_anim_graph(anic, *tpl);
    CHECK(graph.ok);

    for (const auto& [base, unarmed, armed] : kModels) {
        const std::vector<uint8_t> modl = ex::anim_read_base(dat, base);
        CHECK(!modl.empty());
        if (modl.empty()) continue;
        const ex::AnimFileView view = ex::read_anim_file(modl, *tpl, false);
        std::vector<rp::BlendClip> clips;
        std::vector<uint64_t> tokens;
        for (const ex::AnimClipInfo& c : view.clips) {
            clips.push_back({c.token, c.name, c.duration, c.moveSpeed});
            tokens.push_back(c.token);
        }
        const auto t0 = std::chrono::steady_clock::now();
        const rp::BlendNode tree = rp::propose_blend_tree(clips);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::vector<int> seen(clips.size(), 0);
        std::map<std::string, int> groups;
        const std::function<void(const rp::BlendNode&, const std::string&)> walk = [&](const rp::BlendNode& n, const std::string& top) {
            if (n.clip >= 0) {
                ++seen.at(static_cast<size_t>(n.clip));
                ++groups[top];
                CHECK_EQ(n.name, clips[static_cast<size_t>(n.clip)].name);
            }
            for (const rp::BlendNode& c : n.children) walk(c, top.empty() ? c.name : top);
        };
        walk(tree, "");
        CHECK(std::all_of(seen.begin(), seen.end(), [](int n) { return n == 1; }));

        // The model's own machine, in each stance the model has: a state and the group of the clip
        // it plays say the same. A state that has no clip of its own falls back to another
        // state's clip, and those do not count.
        const std::vector<uint32_t> files = get_by_file_id(dat, base);
        int agree = 0, asked = 0, agree_armed = 0, asked_armed = 0;
        const std::string stances = anim_stances(tokens);
        for (const auto& m : graph.set.models) {
            if (std::find(files.begin(), files.end(), m.modelFileId) == files.end()) continue;
            const auto& machine = graph.set.machines[m.machineIndex];
            for (char stance : stances) {
                const rp::AnimatorPlan plan = rp::plan_animator(machine, tokens, stance);
                for (const rp::AnimatorState& s : plan.states) {
                    const std::string want = group_of_state(s.name);
                    if (s.clip < 0 || want.empty()) continue;
                    // In another stance, only what is that stance's own.
                    if (stance != 'u' && clips[static_cast<size_t>(s.clip)].name.front() != stance) continue;
                    ++(stance == 'u' ? asked : asked_armed);
                    const std::vector<std::string> p = rp::blend_path(tree, s.clip);
                    if (std::find(p.begin(), p.end(), want) != p.end()) ++(stance == 'u' ? agree : agree_armed);
                    else std::printf("[blend]   %u: \"%s\" plays '%s', which is in %s\n", base, s.name.c_str(),
                                     clips[static_cast<size_t>(s.clip)].name.c_str(), p.empty() ? "?" : p[p.size() > 1 ? 1 : 0].c_str());
                }
            }
        }
        std::printf("[blend] base %u: %zu clips, %d in Other, %.0f ms; %d of %d machine states agree, and %d of %d in stances %s\n", base, clips.size(),
                    groups[rp::kBlendOther], ms, agree, asked, agree_armed, asked_armed, stances.c_str());
        CHECK(asked >= unarmed);
        CHECK(asked_armed >= armed);
        if (!unarmed) CHECK_EQ(asked, 0);  // a machine that turns up wants its numbers here
        CHECK(agree * 100 >= asked * 90);
        CHECK(agree_armed * 100 >= asked_armed * 90);
    }

    // Through the session, as the window does it: the tree, the speeds, a clip.
    std::mutex m;
    std::vector<std::function<void()>> posted;
    AnimSession::Env env = anim_session_env(path);
    env.tpl = [tpl] { return tpl; };
    env.post = [&](std::function<void()> f) {
        std::lock_guard<std::mutex> lock(m);
        posted.push_back(std::move(f));
    };
    env.changed = [] {};
    AnimSession session(std::move(env));
    const auto settle = [&] {
        session.drain();
        std::vector<std::function<void()>> run;
        {
            std::lock_guard<std::mutex> lock(m);
            run.swap(posted);
        }
        for (auto& f : run) f();
    };
    const uint32_t base = kModels[4].base;
    session.open_file(base, get_by_file_id(dat, base), std::make_shared<const std::vector<uint8_t>>(ex::anim_read_base(dat, base)), 0, 0);
    settle();
    const auto t0 = std::chrono::steady_clock::now();
    session.build_blend(0);
    settle();
    const AnimState& s = session.state();
    CHECK(s.blend != nullptr);
    if (!s.blend) return;
    int run = -1, speeds = 0;
    for (size_t i = 0; i < s.blend->clips.size(); ++i) {
        speeds += s.blend->clips[i].speed > 0;
        if (s.blend->clips[i].name == "ugmrun    f") run = static_cast<int>(i);
    }
    std::printf("[blend] base %u: %zu clips, %d with a speed, %.0f ms with every bank read\n", base, s.blend->clips.size(), speeds,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    CHECK(run >= 0);
    if (run < 0) return;
    CHECK(s.blend->clips[static_cast<size_t>(run)].speed > 0);
    session.play_blend_clip(run);
    settle();
    CHECK_EQ(s.error, std::string());
    CHECK(s.clip != nullptr);
    CHECK_EQ(s.clip_name, std::string("ugmrun    f"));
    std::printf("[blend] plays '%s', %.2f s at %s, %d of %d tracks fit\n", s.clip_name.c_str(), s.duration,
                anim_speed_label(s.blend->clips[static_cast<size_t>(run)].speed).c_str(), s.fit.matched, s.fit.tracks);
}
