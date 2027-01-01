/// @file
/// @brief What each of the ten mounts leaves behind, out of the real Gw2.dat.

#include "test_framework.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/move_data.h"
#include "castlemist/ripper/ride_live.h"

#include "internal.h"
#include "ripper_real_data.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace ex = castlemist::extract;
using castlemist::world::Ride;
using What = ex::RideMark::What;

CM_TEST(ride_marks_dat, what_each_mount_leaves) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto tpl = castlemist::tpl::get_or_auto_load();
    CHECK(tpl != nullptr);
    if (!tpl) return;
    const ex::AnimReadFile read = ex::anim_file_reader(dat);
    const auto began = std::chrono::steady_clock::now();
    const auto library = read_move_library(read);
    std::printf("  the packs: %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
    CHECK(library != nullptr);
    if (!library) return;
    CHECK(library->marks.size() >= 25);
    const ex::AnimGraphView graph = ex::read_anim_graph(read(184788), *tpl);

    struct Says {
        const char* name;
        uint32_t file;
        size_t feet;            // bones a step comes down on
        bool prints;            // it leaves some in soft ground
        bool stirs;             // dust by the ground while it moves
        std::set<std::string> with;
    };
    const Says kSays[] = {{"", 0, 0, false, false, {}},
                          {"raptor", 1749836, 2, true, false, {}},
                          {"springer", 1750673, 2, true, false, {}},
                          {"skimmer", 1750290, 0, false, true, {"6Hmw8.WHQx1", "6Hmw8.nEFLB"}},
                          {"jackal", 1768278, 4, true, false, {}},
                          {"griffon", 1818803, 4, true, true, {"nYWex.8tAvw"}},
                          {"beetle", 1996517, 0, false, true, {"Tgce8.6dhfn", "Tgce8.t7+2F"}},
                          {"warclaw", 2109104, 4, true, false, {}},
                          {"skyscale", 2135476, 4, true, true, {"soUQE.23Jw4", "soUQE.IdaIz"}},
                          {"turtle", 2563852, 4, true, true, {"tbPUM.ABB7X", "tbPUM.I0koA"}},
                          {"skiff", 2577407, 0, false, false, {"UvQS8.l2rB4", "UvQS8.7C/fg"}}};
    for (size_t i = 1; i < std::size(kSays); ++i) {
        const Says& says = kSays[i];
        const MoveModel moves = load_move_model(says.file, graph, [&] { return library; }, *tpl, read, {}, 0, static_cast<Ride>(i));
        CHECK(moves.error.empty());
        CHECK(moves.marks != nullptr);
        if (!moves.marks) continue;
        const auto started = std::chrono::steady_clock::now();
        const auto model = detail::load_model(dat, says.file, false);
        CHECK(model.has_value());
        if (!model) continue;
        std::vector<std::string> bones;
        std::set<uint64_t> rig;
        for (const ModelJoint& j : model->joints) bones.push_back(j.name), rig.insert(castlemist::model::tokenizeBoneName(j.name));
        std::vector<uint64_t> clips;
        for (const MoveClip& c : moves.setup.clips) clips.push_back(c.token);
        const auto live = ride_live(dat, *moves.marks, bones, clips);
        CHECK(live != nullptr);
        if (!live) continue;
        std::set<uint64_t> feet;
        std::set<std::string> with, played;
        std::set<int> pictures;
        size_t steps = 0, effects = 0, stirs = 0, lost = 0;
        for (const ex::RideMark& m : live->marks->marks) {
            played.insert(castlemist::model::labelName64(m.clip));
            if (!m.only_with.empty()) with.insert(m.only_with);
            if (m.what == What::Ground) ++stirs;
            if (m.what == What::Effect) ++effects;
            if (m.what != What::Step) continue;
            ++steps;
            feet.insert(m.ball);
            lost += !rig.count(m.ball);
            if (m.print >= 0)
                for (const int p : live->marks->prints[static_cast<size_t>(m.print)])
                    if (p >= 0) pictures.insert(p);
        }
        std::set<uint32_t> files;
        size_t shown = 0;
        for (const ex::WornEffect& e : live->live->effects) files.insert(e.file), shown += e.model != nullptr;
        std::printf("  %-8s %zu clips with marks: %zu steps on %zu feet (%zu on none of its bones), %zu by the ground, %zu effects; %zu models of %zu "
                    "files, %zu prints; read in %.2f s; with",
                    says.name, played.size(), steps, feet.size(), lost, stirs, effects, shown, files.size(), pictures.size(),
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
        for (const std::string& w : with) std::printf(" %s", w.c_str());
        std::printf("\n");
        CHECK_EQ(feet.size(), says.feet);
        // The turtle's front feet step with "handl" and "handr", which no turtle has: they leave nothing.
        CHECK_EQ(lost, size_t(i == static_cast<size_t>(Ride::Turtle) ? 10 : 0));
        CHECK_EQ(!pictures.empty(), says.prints);
        CHECK_EQ(stirs > 0, says.stirs);
        for (const std::string& w : with) CHECK(says.with.count(w) == 1);
        CHECK(shown > 0);
        for (const int p : pictures) CHECK(live->material[static_cast<size_t>(p)] >= 0);
        // What a clip shows only with a modifier: that is one the mount's moves can put on.
        for (const std::string& w : with) CHECK(library->travel->modifiers.count(w) == 1);
    }
}

CM_TEST(ride_marks_dat, a_skin_brings_its_own_or_moves_as_another) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto tpl = castlemist::tpl::get_or_auto_load();
    CHECK(tpl != nullptr);
    if (!tpl) return;
    const ex::AnimReadFile read = ex::anim_file_reader(dat);
    const auto library = read_move_library(read);
    if (!library) return;
    const ex::AnimGraphView graph = ex::read_anim_graph(read(184788), *tpl);
    const auto of = [&](uint32_t file, Ride ride) { return load_move_model(file, graph, [&] { return library; }, *tpl, read, {}, 0, ride).marks; };
    const auto raptor = of(1749836, Ride::Raptor), other = of(2281211, Ride::Raptor);
    CHECK(raptor && other && raptor != other);
    // The first jackal is not in the list of models: it leaves what the jackal of the list does.
    CHECK(of(1768278, Ride::Jackal) == of(1749707, Ride::Jackal));
    CHECK(of(1768278, Ride::Jackal) != of(2197999, Ride::Jackal));
}

CM_TEST(ride_marks_dat, the_turtles_jets_burn_as_long_as_it_hovers) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto tpl = castlemist::tpl::get_or_auto_load();
    CHECK(tpl != nullptr);
    if (!tpl) return;
    const ex::AnimReadFile read = ex::anim_file_reader(dat);
    const auto library = read_move_library(read);
    if (!library) return;
    const ex::AnimGraphView graph = ex::read_anim_graph(read(184788), *tpl);
    const MoveModel moves = load_move_model(2563852, graph, [&] { return library; }, *tpl, read, {}, 0, Ride::Turtle);
    MoveRunner runner(moves.setup);
    MoveDrive drive;
    drive.state = "Own hovering";
    // Its jets hang on a clip that moves nothing and is laid over the hover.
    const uint64_t over = castlemist::model::tokenizeBoneName("zeroadd") & 0x0FFFFFFFFFFFFFFFull;
    for (int i = 0; i < 120; ++i) {
        runner.drive(drive, 1 / 60.0f);
        if (i < 5) continue;
        const std::vector<MoveLayer>& still = runner.still();
        CHECK(std::ranges::any_of(still, [&](const MoveLayer& l) { return (runner.setup().clips[static_cast<size_t>(l.clip)].token & 0x0FFFFFFFFFFFFFFFull) == over; }));
    }
}
