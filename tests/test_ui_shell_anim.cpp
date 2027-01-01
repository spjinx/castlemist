/// @file
/// @brief Tests for the shell's animation viewer below the Slint surface
///        (castlemist/ui/shell_anim.h): the clip rows, the timeline's markers and
///        event rows, the playhead clock, the graph tree, and the loading session
///        over a fake archive made of the hand-built files in anim_view_fixture.h.
///
/// No Slint and no window here: the bridge into the classic pane needs the running
/// app and is covered by the shell tour instead.

#include "test_framework.h"

#include "anim_view_fixture.h"

#include "castlemist/ui/shell_anim.h"
#include "castlemist/ui/shell_anim_skill.h"
#include "castlemist/ui/shell_viewers.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace anim_fixture;
namespace shell = castlemist::ui::shell;

namespace {

const char kDot[] = "  \xC2\xB7  ";

// ------------------------------------------------------------------- rows --

CM_TEST(shell_anim, clip_rows_say_what_each_clip_is) {
    const ex::AnimFileView v = ex::read_anim_file(model_file(), animTemplate());
    const std::vector<shell::AnimClipRow> rows = shell::anim_clip_rows(v, "");
    CHECK_EQ(rows.size(), size_t(3));
    if (rows.size() != 3) return;

    CHECK_EQ(rows[0].clip, 0);
    CHECK_EQ(rows[0].name, std::string("idle"));
    CHECK(rows[0].loaded);
    CHECK_EQ(rows[0].detail, std::string("2.00 s") + kDot + "4 frames" + kDot + "7 bones");
    CHECK_EQ(rows[0].flags, std::string("additive") + kDot + "2 variants" + kDot + "6 events");
    CHECK_EQ(rows[0].speed, shell::anim_speed_label(1.25f));
    CHECK(rows[0].tip.rfind("Token 0x", 0) == 0);

    CHECK_EQ(rows[1].name, std::string("walk"));
    CHECK_FALSE(rows[1].loaded);
    CHECK_EQ(rows[1].detail, std::string());
    CHECK_EQ(rows[1].flags, std::string("streamed"));
    CHECK(rows[1].tip.find("full clip in file 21") != std::string::npos);

    CHECK_EQ(rows[2].name, std::string("jump"));
    CHECK_EQ(rows[2].detail, std::string("1.50 s"));    // the import's declared length
    CHECK_EQ(rows[2].flags, std::string("bank 30"));
    CHECK(rows[2].tip.find("declared by bank 30") != std::string::npos);

    // The filter keeps each row's index into the file's clips.
    const auto some = shell::anim_clip_rows(v, "JU");
    CHECK_EQ(some.size(), size_t(1));
    if (!some.empty()) CHECK_EQ(some[0].clip, 2);
    CHECK(shell::anim_clip_rows(v, "nothing-like-it").empty());
    CHECK_EQ(shell::anim_filter_summary(some, v.clips.size()), std::string("1 of 3 clips"));

    CHECK_EQ(shell::anim_file_summary(v), std::string("2 animations of its own, 1 from 1 imported bank, 1 compound"));

    // An animation-only file: one clip without a token.
    const ex::AnimFileView one = ex::read_anim_file(clip_file(), animTemplate());
    const auto single = shell::anim_clip_rows(one, "");
    CHECK_EQ(single.size(), size_t(1));
    if (!single.empty()) {
        CHECK_EQ(single[0].name, std::string("clip"));
        CHECK(single[0].tip.rfind("No token", 0) == 0);
    }
    CHECK_EQ(shell::anim_file_summary(one), std::string("1 animation of its own"));
    CHECK_EQ(shell::anim_file_summary(ex::AnimFileView{}), std::string("Not a model file"));
}

// The rig the picker names and the animations the summary claims come from the file itself.
CM_TEST(shell_anim, own_rig_and_own_animations_only_when_the_file_has_them) {
    auto name = [](uint32_t id) { return id == 2823563 ? std::string("rig_a  (file 2823563)") : std::string(); };
    ex::AnimFileView v;
    v.isModel = true;
    v.hasAnim = true;

    // A skeleton of its own.
    v.hasSkeleton = true;
    CHECK_EQ(shell::anim_self_host_label(v, false, name), std::string("This file's own rig"));
    CHECK_EQ(shell::anim_self_host_label(v, true, name), std::string("This file's own rig, every clip"));

    // Only a reference to another file's rig: that rig, named, never "own rig".
    v.hasSkeleton = false;
    v.externalSkeleton = 2823563;
    CHECK_EQ(shell::anim_self_host_label(v, false, name), std::string("Referenced rig: rig_a  (file 2823563)"));
    CHECK_EQ(shell::anim_self_host_label(v, true, name), std::string("Referenced rig: rig_a  (file 2823563), every clip"));
    v.externalSkeleton = 77;
    CHECK_EQ(shell::anim_self_host_label(v, false, name), std::string("Referenced rig: file 77"));
    CHECK_EQ(shell::anim_self_host_label(v, false, nullptr), std::string("Referenced rig: file 77"));
    v.externalSkeleton = 0;
    v.hasGeometry = true;
    CHECK_EQ(shell::anim_self_host_label(v, false, name), std::string("This file's model"));
    v.hasGeometry = false;
    CHECK_EQ(shell::anim_self_host_label(v, false, name), std::string("This file"));

    // Own animations: own clips other than the rest clip every model carries.
    ex::AnimClipInfo rest;
    rest.token = shell::kAnimRestClipToken;
    rest.ownIndex = 0;
    ex::AnimClipInfo stow;
    stow.token = 0x1234;
    stow.ownIndex = 1;
    ex::AnimClipInfo imported;
    imported.token = 0x5678;
    imported.bankFileId = 30;
    v.clips = {rest};
    v.ownClips = 1;
    CHECK_EQ(shell::anim_own_animations(v), size_t(0));
    CHECK_EQ(shell::anim_file_summary(v), std::string("No animations of its own (the rest clip only)"));
    v.clips = {rest, imported};
    v.imports = {30};
    CHECK_EQ(shell::anim_own_animations(v), size_t(0));
    CHECK_EQ(shell::anim_file_summary(v), std::string("No animations of its own (the rest clip only), 1 from 1 imported bank"));
    v.clips = {rest, stow, imported};
    v.ownClips = 2;
    CHECK_EQ(shell::anim_own_animations(v), size_t(1));
    CHECK_EQ(shell::anim_file_summary(v), std::string("1 animation of its own and the rest clip, 1 from 1 imported bank"));
    v.clips = {imported};
    v.ownClips = 0;
    CHECK_EQ(shell::anim_own_animations(v), size_t(0));
    CHECK_EQ(shell::anim_file_summary(v), std::string("No clips of its own, 1 from 1 imported bank"));
}

// --------------------------------------------------------------- timeline --

CM_TEST(shell_anim, timeline_places_markers_and_labels_the_unproven) {
    std::vector<ex::AnimEvent> ev(4);
    ev[0].kind = ex::AnimEventKind::Trigger;
    ev[0].time = 0.5f;
    ev[0].name = "lfootdown";
    ev[1].kind = ex::AnimEventKind::Property;
    ev[1].time = 1.0f;
    ev[1].name = "torient";
    ev[1].payload = "1  (type 0, stored 0x1)";
    ev[1].proven = false;
    ev[2].kind = ex::AnimEventKind::Step;
    ev[2].time = 1.0f;
    ev[2].length = 3.0f;             // runs past the end: cut at the clip's length
    ev[2].name = "action";
    ev[2].proven = false;
    ev[3].kind = ex::AnimEventKind::Trigger;
    ev[3].time = 2.5f;               // after the clip
    ev[3].name = "bowrelease";

    const shell::AnimTimeline t = shell::anim_timeline(ev, 2.0f);
    CHECK_EQ(t.markers.size(), size_t(4));
    CHECK_EQ(t.rows.size(), size_t(4));
    if (t.markers.size() != 4 || t.rows.size() != 4) return;
    CHECK_NEAR(t.markers[0].pos, 0.25f, 1e-6f);
    CHECK_EQ(t.markers[0].span, 0.0f);
    CHECK(t.markers[0].proven);
    CHECK_FALSE(t.markers[0].outside);
    CHECK_EQ(t.markers[0].label, std::string("lfootdown"));
    CHECK_NEAR(t.markers[2].pos, 0.5f, 1e-6f);
    CHECK_NEAR(t.markers[2].span, 0.5f, 1e-6f);
    CHECK_EQ(t.markers[2].kind, int(ex::AnimEventKind::Step));
    CHECK(t.markers[3].outside);
    CHECK_EQ(t.markers[3].pos, 1.0f);

    CHECK_EQ(t.rows[0].time, std::string("0.500 s"));
    CHECK_EQ(t.rows[0].kind, std::string("Trigger"));
    CHECK_EQ(t.rows[0].payload, std::string());
    CHECK_EQ(t.rows[1].payload, std::string("1  (type 0, stored 0x1)  UNPROVEN"));
    CHECK_EQ(t.rows[2].payload, std::string("UNPROVEN"));
    CHECK_EQ(t.rows[2].kind, std::string("Step"));
    CHECK_EQ(t.rows[3].payload, std::string("outside the clip"));

    // No length: every marker at the start, nothing divides by zero.
    const shell::AnimTimeline flat = shell::anim_timeline(ev, 0.0f);
    CHECK_EQ(flat.markers.size(), size_t(4));
    for (const shell::AnimMarker& m : flat.markers) {
        CHECK_EQ(m.pos, 0.0f);
        CHECK_EQ(m.span, 0.0f);
    }
    CHECK(shell::anim_timeline({}, 2.0f).rows.empty());

    CHECK_EQ(shell::anim_time_label(0.4f, 1.53f), std::string("0.40 / 1.53 s"));
    CHECK_EQ(std::string(shell::anim_event_kind_label(ex::AnimEventKind::SequenceTrigger)), "Sequence trigger");
    CHECK_EQ(std::string(shell::anim_event_kind_label(ex::AnimEventKind::ChargeStage)), "Charge stage");
}

CM_TEST(shell_anim, clock_wraps_when_looping_and_stops_at_the_end_otherwise) {
    shell::AnimClock c{0.0f, true};
    c = shell::anim_advance(c, 0.5f, 1.0f, 2.0f, true);
    CHECK_NEAR(c.time, 0.5f, 1e-6f);
    CHECK(c.playing);
    c = shell::anim_advance(c, 0.5f, 2.0f, 2.0f, true);   // double speed
    CHECK_NEAR(c.time, 1.5f, 1e-6f);
    c = shell::anim_advance(c, 1.0f, 1.0f, 2.0f, true);   // past the end: wraps
    CHECK_NEAR(c.time, 0.5f, 1e-6f);
    CHECK(c.playing);
    c = shell::anim_advance(c, 9.0f, 1.0f, 2.0f, false);  // not looping: stops on the last frame
    CHECK_EQ(c.time, 2.0f);
    CHECK_FALSE(c.playing);
    c = shell::anim_advance(c, 1.0f, 1.0f, 2.0f, false);  // paused: stays
    CHECK_EQ(c.time, 2.0f);

    // Paused, a scrub past either end is clamped; a clip without length rests at 0.
    CHECK_EQ(shell::anim_advance({5.0f, false}, 0.1f, 1.0f, 2.0f, true).time, 2.0f);
    CHECK_EQ(shell::anim_advance({-1.0f, false}, 0.1f, 1.0f, 2.0f, true).time, 0.0f);
    const shell::AnimClock none = shell::anim_advance({1.0f, true}, 0.1f, 1.0f, 0.0f, true);
    CHECK_EQ(none.time, 0.0f);
    CHECK_FALSE(none.playing);
    // A step of no time, or a speed of zero, moves nothing and keeps playing.
    CHECK(shell::anim_advance({1.0f, true}, 0.0f, 1.0f, 2.0f, true).playing);
    CHECK_EQ(shell::anim_advance({1.0f, true}, 0.5f, 0.0f, 2.0f, true).time, 1.0f);
}

// ------------------------------------------------------------------ graph --

/// Two machines. Machine 0: "Ground Idle" plays a looping clip and leads to "Ground
/// Walk", which plays one once and has a variant; machine 1 has one unnamed state.
ex::AnimGraphView graph_fixture() {
    ex::AnimGraphView g = ex::read_anim_graph(anic_file(), animTemplate());
    g.set.machines.clear();
    g.set.models.clear();

    cm::AnimMachine m0;
    cm::AnimMachineState idle;
    idle.name = "Ground Idle";
    cm::AnimMachineAction options;
    options.kind = cm::AnimMachineAction::SetAnimationOptions;
    options.blendInTime = 0.25f;
    options.blendOutTime = -1.0f;
    cm::AnimMachineAction play;
    play.kind = cm::AnimMachineAction::PlayAnimation;
    play.sequence = tok("idle") & ~uint64_t(0x1F);   // the stance slot left open
    play.blendInTime = 0.5f;
    play.blendOutTime = 0.25f;
    idle.actions = {options, play};
    cm::AnimMachineTransition to_walk;
    to_walk.name = "Move";
    to_walk.targetStateName = "Ground Walk";
    cm::AnimMachineAction turn;
    turn.kind = cm::AnimMachineAction::SetRotation;
    turn.rotation[3] = 1.0f;
    to_walk.actions = {turn};
    cm::AnimMachineTransition nowhere;
    nowhere.name = "Gone";
    nowhere.targetStateName = "No Such State";
    idle.transitions = {to_walk, nowhere};

    cm::AnimMachineState walk;
    walk.name = "Ground Walk";
    cm::AnimMachineAction once = play;
    once.sequence = tok("walk");
    once.flags = 0x10;
    walk.actions = {once};
    cm::AnimMachineStateVariant v;
    v.token = tok("norn");
    v.actions = {play};
    walk.variants = {v};
    m0.states = {idle, walk};

    cm::AnimMachine m1;
    m1.states.resize(1);
    g.set.machines = {m0, m1};
    g.set.models = {{kModelFile, 0}, {44, 0}, {55, 1}};
    g.ok = true;
    return g;
}

CM_TEST(shell_anim, graph_tree_opens_machines_states_and_what_they_play) {
    const ex::AnimGraphView g = graph_fixture();
    shell::AnimGraphOptions o;
    std::vector<shell::AnimGraphRow> rows = shell::anim_graph_rows(g, o);
    CHECK_EQ(rows.size(), size_t(2));   // closed: the machines only
    if (rows.size() != 2) return;
    CHECK(rows[0].kind == shell::AnimNodeKind::Machine);
    CHECK_EQ(rows[0].text, std::string("Machine 0"));
    CHECK_EQ(rows[0].detail, std::string("2 states") + kDot + "2 models" + kDot + "file 7");
    CHECK(rows[0].expandable);
    CHECK_FALSE(rows[0].expanded);
    CHECK_EQ(rows[0].key, shell::anim_machine_key(0));
    CHECK_EQ(rows[1].detail, std::string("1 state") + kDot + "1 model" + kDot + "file 55");

    // A model's name stands in for its file id when the shell knows one.
    o.model_name = [](uint32_t file) { return file == kModelFile ? std::string("Human Female") : std::string(); };
    rows = shell::anim_graph_rows(g, o);
    CHECK(rows[0].detail.find("Human Female") != std::string::npos);
    CHECK(rows[1].detail.find("file 55") != std::string::npos);

    o.expanded = {shell::anim_machine_key(0)};
    rows = shell::anim_graph_rows(g, o);
    CHECK_EQ(rows.size(), size_t(4));
    if (rows.size() != 4) return;
    CHECK(rows[1].kind == shell::AnimNodeKind::State);
    CHECK_EQ(rows[1].depth, 1);
    CHECK_EQ(rows[1].text, std::string("Ground Idle"));
    CHECK_EQ(rows[1].detail, std::string("2 actions") + kDot + "2 transitions");
    CHECK(rows[1].playable);                 // by its first PlayAnimation
    CHECK_EQ(rows[1].sequence, tok("idle") & ~uint64_t(0x1F));
    CHECK_FALSE(rows[1].once);
    CHECK_EQ(rows[1].key, shell::anim_state_key(0, 0));
    CHECK(rows[2].playable);
    CHECK(rows[2].once);                     // flag 0x10
    CHECK_EQ(rows[2].detail, std::string("1 action") + kDot + "0 transitions" + kDot + "1 variant");

    o.expanded.insert(shell::anim_state_key(0, 0));
    o.expanded.insert(shell::anim_state_key(0, 1));
    rows = shell::anim_graph_rows(g, o);
    // Machine 0, Ground Idle, 2 actions, 2 transitions + the first one's action,
    // Ground Walk, its action, the variant's heading and action, machine 1.
    CHECK_EQ(rows.size(), size_t(12));
    if (rows.size() != 12) return;
    CHECK(rows[2].kind == shell::AnimNodeKind::Action);
    CHECK_EQ(rows[2].text, std::string("Set animation options"));
    CHECK_EQ(rows[2].detail, std::string("blend in 0.25 s") + kDot + "out default");
    CHECK_FALSE(rows[2].playable);
    CHECK_EQ(rows[3].text, std::string("Play  ?dle"));
    CHECK(rows[3].playable);
    CHECK_EQ(rows[3].depth, 2);
    CHECK_EQ(rows[3].machine, 0);
    CHECK_EQ(rows[3].state, 0);
    CHECK(rows[4].kind == shell::AnimNodeKind::Transition);
    CHECK(rows[4].text.find("Ground Walk") != std::string::npos);
    CHECK_EQ(rows[4].detail, std::string("Move") + kDot + "1 action");
    CHECK_EQ(rows[4].target_state, 1);       // where a click on it goes
    CHECK_EQ(rows[5].text, std::string("Set rotation"));
    CHECK_EQ(rows[5].depth, 3);
    CHECK_EQ(rows[5].detail, std::string("quaternion 0, 0, 0, 1"));
    CHECK_EQ(rows[6].target_state, -1);      // a target this machine does not have
    CHECK_EQ(rows[7].text, std::string("Ground Walk"));
    CHECK_EQ(rows[8].text, std::string("Play  walk"));
    CHECK(rows[8].once);
    CHECK(rows[8].detail.find("once") != std::string::npos);
    CHECK(rows[9].kind == shell::AnimNodeKind::Note);
    CHECK_EQ(rows[9].text, std::string("Variant  norn"));
    CHECK_EQ(rows[10].depth, 3);
    CHECK(rows[10].playable);
    CHECK_EQ(rows[11].text, std::string("Machine 1"));

    // A filter opens the machines that hold a matching state and lists only those.
    shell::AnimGraphOptions f;
    f.filter = "walk";
    rows = shell::anim_graph_rows(g, f);
    CHECK_EQ(rows.size(), size_t(2));
    if (rows.size() == 2) {
        CHECK(rows[0].expanded);
        CHECK_EQ(rows[1].text, std::string("Ground Walk"));
        CHECK_EQ(rows[1].state, 1);
    }
    // Matching the machine's own line keeps every state behind its arrow.
    f.filter = "machine 1";
    rows = shell::anim_graph_rows(g, f);
    CHECK_EQ(rows.size(), size_t(1));
    if (!rows.empty()) {
        CHECK_EQ(rows[0].machine, 1);
        CHECK_FALSE(rows[0].expanded);
    }
    f.filter = "zzz";
    CHECK(shell::anim_graph_rows(g, f).empty());

    CHECK(shell::anim_machine_models(g, 0) == (std::vector<uint32_t>{kModelFile, 44}));
    CHECK(shell::anim_machine_models(g, 7).empty());
    CHECK_EQ(shell::anim_graph_summary(g), std::string("2 machines, 3 models, 1 sequence"));
    CHECK_EQ(shell::anim_graph_summary(ex::AnimGraphView{}), std::string("No animation machines in this file"));
}

// "Play in 3D" on a sequence card has no machine: the models of the machines that
// play the sequence are where its clip is looked for.
CM_TEST(shell_anim, a_sequence_finds_the_models_of_the_machines_that_play_it) {
    ex::AnimGraphView g = graph_fixture();
    const uint64_t idle = tok("idle") & ~uint64_t(0x1F);
    CHECK(shell::anim_sequence_models(g, idle) == (std::vector<uint32_t>{kModelFile, 44}));
    CHECK(shell::anim_sequence_models(g, tok("walk")) == (std::vector<uint32_t>{kModelFile, 44}));
    CHECK(shell::anim_sequence_models(g, tok("zzzz")).empty());
    CHECK(shell::anim_sequence_models(g, 0).empty());
    // Played only by a transition's variant of machine 1: its model, after machine 0's.
    cm::AnimMachineAction jump;
    jump.kind = cm::AnimMachineAction::PlayAnimation;
    jump.sequence = tok("jump");
    cm::AnimMachineTransition t;
    cm::AnimMachineActionVariant tv;
    tv.actions = {jump};
    t.variants = {tv};
    g.set.machines[1].states[0].transitions = {t};
    CHECK(shell::anim_sequence_models(g, tok("jump")) == (std::vector<uint32_t>{55}));
    g.set.machines[0].states[0].actions.push_back(jump);
    CHECK(shell::anim_sequence_models(g, tok("jump")) == (std::vector<uint32_t>{kModelFile, 44, 55}));
    // A blend tree alias with the same token is not a PlayAnimation.
    cm::AnimMachineAction alias = jump;
    alias.kind = cm::AnimMachineAction::PlayBlendTreeAlias;
    alias.sequence = tok("hop");
    g.set.machines[1].states[0].actions = {alias};
    CHECK(shell::anim_sequence_models(g, tok("hop")).empty());
}

CM_TEST(shell_anim, sequence_list_shows_variants_with_their_lengths) {
    const ex::AnimGraphView g = graph_fixture();
    shell::AnimGraphOptions o;
    o.mode = 1;
    std::vector<shell::AnimGraphRow> rows = shell::anim_graph_rows(g, o);
    CHECK_EQ(rows.size(), size_t(1));
    if (rows.empty()) return;
    CHECK(rows[0].kind == shell::AnimNodeKind::Sequence);
    CHECK_EQ(rows[0].text, std::string("bow"));
    CHECK_EQ(rows[0].detail, std::string("2 variants") + kDot + "2 steps" + kDot + "2 triggers");
    CHECK(rows[0].playable);
    CHECK_EQ(rows[0].sequence, tok("bow"));
    CHECK_EQ(rows[0].key, shell::anim_sequence_key(0));

    o.expanded = {shell::anim_sequence_key(0)};
    rows = shell::anim_graph_rows(g, o);
    CHECK_EQ(rows.size(), size_t(3));
    if (rows.size() != 3) return;
    CHECK(rows[1].kind == shell::AnimNodeKind::SequenceVariant);
    CHECK_EQ(rows[1].text, std::string("norn"));
    CHECK_EQ(rows[1].variant, 0);
    // 500 ms + 1500 ms of steps; the trigger at 2000 ms does not lengthen it.
    CHECK(rows[1].detail.rfind("2.00 s", 0) == 0);
    CHECK(rows[1].detail.find("1 charge stage") != std::string::npos);
    CHECK(rows[1].detail.find("blend 0.25 / 0.5 s") != std::string::npos);
    CHECK(rows[1].detail.find("flags 4") != std::string::npos);
    CHECK_EQ(rows[2].text, std::string("(default)"));
    CHECK_EQ(rows[2].variant, 1);

    o.filter = "sword";
    CHECK(shell::anim_graph_rows(g, o).empty());
    o.filter = "BO";
    CHECK_EQ(shell::anim_graph_rows(g, o).size(), size_t(3));
}

CM_TEST(shell_anim, keys_are_distinct_and_labels_mark_open_slots) {
    CHECK(shell::anim_machine_key(1) != shell::anim_machine_key(2));
    CHECK(shell::anim_machine_key(1) != shell::anim_state_key(1, 0));
    CHECK(shell::anim_state_key(1, 2) != shell::anim_state_key(2, 1));
    CHECK(shell::anim_sequence_key(1) != shell::anim_machine_key(1));
    CHECK(shell::anim_state_key(269, 400) != shell::anim_state_key(269, 401));

    CHECK_EQ(shell::anim_sequence_label(tok("ugidle")), std::string("ugidle"));
    CHECK_EQ(shell::anim_sequence_label(tok("ugidle") & ~uint64_t(0x1F)), std::string("?gidle"));
    CHECK_EQ(shell::anim_sequence_label(0), std::string("(none)"));

    // The stance letters a model's clips start with: unarmed first, then by letter.
    CHECK_EQ(shell::anim_stances({tok("sgidle"), tok("ugidle"), tok("agrun"), tok("sgrun"), 0}), std::string("uas"));
    CHECK_EQ(shell::anim_stances({}), std::string());
}

// ---------------------------------------------------------------- viewers --

CM_TEST(shell_anim, animation_entries_pick_their_viewers) {
    shell::EntryFacts f;
    f.loaded = true;
    f.kind = ::PreviewKind::Model;
    f.has_model = true;
    f.anim = 1;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), "anim.clips");
    f.game_view = true;   // the bgfx view cannot show another file's model: still the clip viewer
    CHECK_EQ(std::string(shell::pick_viewer(f).id), "anim.clips");
    f = {};
    f.loaded = true;
    f.kind = ::PreviewKind::Text;
    f.anim = 1;           // an animation-only file with no host yet shows as text underneath
    CHECK_EQ(std::string(shell::pick_viewer(f).id), "anim.clips");
    f.anim = 2;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), "anim.graph");
    f.anim = 0;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), "text");
    f = {};
    f.loading = true;
    f.anim = 1;
    CHECK_EQ(std::string(shell::pick_viewer(f).id), "loading");
    CHECK(shell::find_viewer("anim.clips") != nullptr);
    CHECK(shell::find_viewer("anim.graph")->host == shell::ViewerHost::LegacyPane);
}

// ---------------------------------------------------------------- session --

/// The archive the session reads: the fixture files by id, the anic by base id, and
/// a "model" for any file that is asked to host: three joints, two of which the
/// fixture clip animates.
struct FakeArchive {
    Files files;
    std::vector<uint8_t> anic = anic_file();
    uint32_t anic_base = 500;
    std::mutex m;
    int hosts_built = 0, full_built = 0, base_reads = 0;
    bool host_fails = false;
    std::atomic<bool> hold{false};  // the graph file, which only the host map reads, does not come yet

    struct Source final : shell::AnimSource {
        FakeArchive& a;
        explicit Source(FakeArchive& archive) : a(archive) {}
        std::vector<uint8_t> read_file(uint32_t id) override {
            std::lock_guard<std::mutex> lock(a.m);
            return a.files.reader()(id);
        }
        std::vector<uint8_t> read_base(uint32_t base) override {
            while (a.hold) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            std::lock_guard<std::mutex> lock(a.m);
            ++a.base_reads;
            return base == a.anic_base ? a.anic : std::vector<uint8_t>();
        }
        std::shared_ptr<ModelPreview> build_host(const std::vector<uint8_t>&) override {
            std::lock_guard<std::mutex> lock(a.m);
            ++a.hosts_built;
            return a.host_fails ? nullptr : make();
        }
        std::shared_ptr<ModelPreview> build_full(const std::vector<uint8_t>&) override {
            std::lock_guard<std::mutex> lock(a.m);
            ++a.full_built;
            auto p = make();
            p->animClipTokens = {1, 2, 3};
            return p;
        }
        static std::shared_ptr<ModelPreview> make() {
            auto p = std::make_shared<ModelPreview>();
            for (const char* n : {"root", "spine", "tail"}) {
                ModelJoint j;
                j.name = n;
                p->joints.push_back(j);
            }
            return p;
        }
    };
};

/// A session whose results wait in a queue until the test, as the UI thread, pumps them.
struct Harness {
    FakeArchive archive;
    std::mutex m;
    std::vector<std::function<void()>> posted;
    int changes = 0;
    std::unique_ptr<shell::AnimSession> session;

    Harness() {
        shell::AnimSession::Env env;
        env.open = [this] { return std::make_unique<FakeArchive::Source>(archive); };
        env.post = [this](std::function<void()> f) {
            std::lock_guard<std::mutex> lock(m);
            posted.push_back(std::move(f));
        };
        env.tpl = [] { return std::make_shared<const nlohmann::json>(animTemplate()); };
        env.changed = [this] { ++changes; };
        session = std::make_unique<shell::AnimSession>(std::move(env));
    }
    ~Harness() { archive.hold = false; }  // before the session joins its threads
    /// Lets the worker finish, then applies what it posted.
    void settle() {
        session->drain();
        pump();
    }
    /// Applies what is posted until @p done, while the host map may still be held.
    bool pump_until(const std::function<bool()>& done) {
        for (int i = 0; i < 5000; ++i) {
            pump();
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }
    void pump() {
        std::vector<std::function<void()>> run;
        {
            std::lock_guard<std::mutex> lock(m);
            run.swap(posted);
        }
        for (auto& f : run) f();
    }
    const shell::AnimState& s() const { return session->state(); }
    static std::shared_ptr<const std::vector<uint8_t>> bytes(std::vector<uint8_t> b) {
        return std::make_shared<const std::vector<uint8_t>>(std::move(b));
    }
};

CM_TEST(shell_anim, session_opens_a_clip_file_on_the_model_that_uses_it) {
    Harness h;
    h.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), h.archive.anic_base, 0);
    CHECK_EQ(h.s().kind, 1);
    CHECK(h.s().loading);
    CHECK_EQ(h.s().base, 900u);
    CHECK(h.s().file == nullptr);           // nothing is read on the calling thread
    const uint64_t host0 = h.s().host_serial, clip0 = h.s().clip_serial;
    h.settle();

    const shell::AnimState& s = h.s();
    CHECK_FALSE(s.loading);
    CHECK_FALSE(s.busy);
    CHECK_EQ(s.error, std::string());
    CHECK(s.file != nullptr);
    if (!s.file) return;
    CHECK_EQ(s.file->clips.size(), size_t(1));
    // The graph's bound models say who plays this file: the fixture model, by its "walk".
    CHECK(s.host != nullptr);
    CHECK_EQ(s.host_file, kModelFile);
    CHECK_FALSE(s.host_self);
    CHECK_FALSE(s.host_picked);
    CHECK_FALSE(s.host_searching);
    CHECK(s.host_candidates == (std::vector<uint32_t>{kModelFile}));
    CHECK(s.host_serial > host0);
    // A file that is one clip plays it without a click.
    CHECK(s.clip != nullptr);
    CHECK(s.clip_serial > clip0);
    CHECK_EQ(s.clip_index, 0);
    CHECK_EQ(s.clip_name, std::string("clip"));
    CHECK_EQ(s.duration, 2.0f);
    CHECK_EQ(s.fit.tracks, 7);
    CHECK_EQ(s.fit.matched, 2);
    if (s.clip) CHECK_EQ(s.clip->animClips.size(), size_t(1));
    CHECK_EQ(h.archive.base_reads, 1);
    CHECK(h.changes > 0);

    // A second animation file of the session reuses the map and the built host.
    const int built = h.archive.hosts_built;
    h.session->open_file(901, {kBankFile}, Harness::bytes(bank_file()), h.archive.anic_base, 0);
    h.settle();
    CHECK_EQ(h.archive.base_reads, 1);
    CHECK_EQ(h.archive.hosts_built, built);
    CHECK_EQ(h.s().host_file, kModelFile);
    CHECK(h.s().clip != nullptr);            // the bank's one clip, streamed from the clip file
    CHECK_EQ(h.s().clip_name, std::string("jump"));
    CHECK_EQ(h.s().clip_file, kClipFile);
}

CM_TEST(shell_anim, session_plays_the_clicked_clip_with_its_events) {
    Harness h;
    // The fixture model has no rig of its own and nothing binds a model to it (the
    // host map is keyed by the files a model uses, not by the model): no host.
    h.session->open_file(8, {kModelFile}, Harness::bytes(model_file()), h.archive.anic_base, 0);
    h.settle();
    CHECK(h.s().file != nullptr);
    CHECK(h.s().host == nullptr);
    CHECK(h.s().status.find("Pick one") != std::string::npos);
    CHECK(h.s().clip == nullptr);            // a bank waits for a click
    CHECK_FALSE(h.s().busy);

    uint64_t clip_serial = h.s().clip_serial;
    h.session->play_clip(0);
    CHECK(h.s().busy);
    h.settle();
    CHECK(h.s().clip != nullptr);
    CHECK(h.s().clip_serial > clip_serial);
    CHECK_EQ(h.s().clip_index, 0);
    CHECK_EQ(h.s().clip_name, std::string("idle"));
    CHECK_EQ(h.s().clip_token, tok("idle"));
    CHECK_EQ(h.s().events.size(), size_t(6));
    CHECK_EQ(h.s().fit.matched, 0);          // nothing to fit to
    for (size_t i = 1; i < h.s().events.size(); ++i) CHECK(h.s().events[i - 1].time <= h.s().events[i].time);

    // The streamed clip comes from its own file; the import's from its bank.
    h.session->play_clip(1);
    h.settle();
    CHECK_EQ(h.s().clip_name, std::string("walk"));
    CHECK_EQ(h.s().clip_file, kClipFile);
    CHECK(h.s().events.empty());
    h.session->play_clip(2);
    h.settle();
    CHECK_EQ(h.s().clip_name, std::string("jump"));
    CHECK_EQ(h.s().clip_index, 2);

    // Out of range: ignored.
    clip_serial = h.s().clip_serial;
    h.session->play_clip(3);
    h.session->play_clip(-1);
    h.settle();
    CHECK_EQ(h.s().clip_serial, clip_serial);

    // Two clicks in a row: only the last one arrives.
    h.session->play_clip(0);
    h.session->play_clip(1);
    h.settle();
    CHECK_EQ(h.s().clip_name, std::string("walk"));
    CHECK_FALSE(h.s().busy);

    // Picking a model shows the clip that was playing on it; 0 goes back to automatic.
    const uint64_t host_serial = h.s().host_serial;
    h.session->pick_host(kModelFile);
    h.settle();
    CHECK(h.s().host != nullptr);
    CHECK(h.s().host_picked);
    CHECK_EQ(h.s().host_file, kModelFile);
    CHECK(h.s().host_serial > host_serial);
    CHECK_EQ(h.s().clip_name, std::string("walk"));
    CHECK_EQ(h.s().fit.matched, 2);
    h.session->pick_host(404);               // no such file
    h.settle();
    CHECK(h.s().host == nullptr);
    CHECK(h.s().status.find("404") != std::string::npos);
    h.session->pick_host(0);
    h.settle();
    CHECK(h.s().host == nullptr);
    CHECK_FALSE(h.s().host_picked);

    h.session->clear_clip();
    CHECK(h.s().clip == nullptr);
    CHECK_EQ(h.s().clip_index, -1);
    CHECK_EQ(h.s().duration, 0.0f);

    // Every clip at once, as the classic window loads the entry.
    h.session->load_all_clips();
    CHECK(h.s().busy);
    h.settle();
    CHECK(h.s().host_full);
    CHECK(h.s().host_self);
    CHECK_EQ(h.archive.full_built, 1);
    if (h.s().host) CHECK_EQ(h.s().host->animClipTokens.size(), size_t(3));
}

CM_TEST(shell_anim, session_falls_back_to_the_remembered_model) {
    Harness h;
    // No graph is known (graphBase 0): the remembered pick is tried.
    h.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), 0, kModelFile);
    h.settle();
    CHECK(h.s().host != nullptr);
    CHECK_EQ(h.s().host_file, kModelFile);
    CHECK_FALSE(h.s().host_picked);
    CHECK(h.s().host_candidates.empty());
    CHECK_EQ(h.archive.base_reads, 0);
    CHECK(h.s().clip != nullptr);

    // Neither: the clip still loads, with nothing to play on.
    Harness bare;
    bare.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), 0, 0);
    bare.settle();
    CHECK(bare.s().host == nullptr);
    CHECK(bare.s().clip != nullptr);
    CHECK_EQ(bare.s().duration, 2.0f);
    CHECK(bare.s().status.find("No model is known") != std::string::npos);

    // Not a model at all: said, not thrown.
    Harness junk;
    junk.session->open_file(1, {1}, Harness::bytes({'P', 'F', 1, 0}), 0, 0);
    junk.settle();
    CHECK_FALSE(junk.s().loading);
    CHECK(junk.s().error.find("did not read as a model") != std::string::npos);
}

CM_TEST(shell_anim, session_drops_what_an_older_entry_still_owes) {
    Harness h;
    h.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), h.archive.anic_base, 0);
    h.session->open_graph(500, Harness::bytes(anic_file()), 0);
    h.settle();
    CHECK_EQ(h.s().kind, 2);
    CHECK(h.s().file == nullptr);
    CHECK(h.s().clip == nullptr);
    CHECK(h.s().graph != nullptr);

    // Results that were already queued for the UI thread when the entry changed.
    h.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), 0, kModelFile);
    h.session->drain();
    h.session->close();
    const uint64_t serial = h.s().serial;
    h.settle();
    CHECK_EQ(h.s().kind, 0);
    CHECK(h.s().file == nullptr);
    CHECK(h.s().host == nullptr);
    CHECK_EQ(h.s().serial, serial);

    // The session may go while results are still queued: they find it gone.
    h.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), 0, kModelFile);
    h.session->drain();
    std::vector<std::function<void()>> late;
    {
        std::lock_guard<std::mutex> lock(h.m);
        late.swap(h.posted);
    }
    CHECK_FALSE(late.empty());
    h.session.reset();
    const int changes = h.changes;
    for (auto& f : late) f();
    CHECK_EQ(h.changes, changes);
}

CM_TEST(shell_anim, session_plays_a_graph_sequence_on_the_machines_model) {
    Harness h;
    // A graph whose sequence chunk names the fixture model's "idle".
    const std::vector<uint8_t> anic = make_packfile(
        "anic", {{"mach", 1, mach_payload()}, {"seqn", 0, seqn_payload("idle")}, {"fall", 0, fall_payload()}, {"cnfg", 0, cnfg_payload()}});
    h.session->open_graph(500, Harness::bytes(anic), 0);
    h.settle();
    CHECK_EQ(h.s().kind, 2);
    CHECK(h.s().graph != nullptr);
    if (!h.s().graph) return;
    CHECK(h.s().graph->ok);
    CHECK(h.s().host == nullptr);            // nothing is loaded until something is played
    CHECK_EQ(h.archive.hosts_built, 0);

    // The machine's PlayAnimation template, its stance slot open: the model bound to
    // the machine has "idle".
    const uint64_t tmpl = tok("idle") & ~uint64_t(0x1F);
    h.session->play_sequence(tmpl, 0, true, 'u', -1);
    CHECK(h.s().busy);
    h.settle();
    CHECK_EQ(h.s().error, std::string());
    CHECK(h.s().host != nullptr);
    CHECK_EQ(h.s().host_file, kModelFile);
    CHECK(h.s().host_candidates == (std::vector<uint32_t>{kModelFile}));
    CHECK_EQ(h.s().stances, std::string("ijw"));   // idle, jump, walk: their first letters
    CHECK(h.s().clip != nullptr);
    CHECK_EQ(h.s().clip_name, std::string("idle"));
    CHECK_EQ(h.s().clip_index, -1);
    CHECK_EQ(h.s().fit.matched, 2);
    // The clip's own six events; the default variant of the sequence adds none.
    CHECK_EQ(h.s().events.size(), size_t(6));

    // Variant 0 of the sequence: two steps, two triggers and a charge stage on top.
    const int built = h.archive.hosts_built;
    const uint64_t host_serial = h.s().host_serial;
    h.session->play_sequence(tmpl, 0, true, 'u', 0);
    h.settle();
    CHECK_EQ(h.s().events.size(), size_t(11));
    int steps = 0, triggers = 0, charges = 0;
    for (const ex::AnimEvent& e : h.s().events) {
        steps += e.kind == ex::AnimEventKind::Step;
        triggers += e.kind == ex::AnimEventKind::SequenceTrigger;
        charges += e.kind == ex::AnimEventKind::ChargeStage;
        if (e.kind == ex::AnimEventKind::SequenceTrigger) CHECK_FALSE(e.proven);  // numbers 7 and 3
    }
    CHECK_EQ(steps, 2);
    CHECK_EQ(triggers, 2);
    CHECK_EQ(charges, 1);
    for (size_t i = 1; i < h.s().events.size(); ++i) CHECK(h.s().events[i - 1].time <= h.s().events[i].time);
    CHECK_EQ(h.archive.hosts_built, built);        // the same model stays on show
    CHECK_EQ(h.s().host_serial, host_serial);
    CHECK(h.s().skill == nullptr);                 // a machine's state plays its clip plainly

    // The same from the list of sequences: a skill, with the clip and what it keys.
    h.session->play_sequence(tok("idle"), -1, true, 'u', 0);
    h.settle();
    CHECK(h.s().clip != nullptr);
    CHECK(h.s().skill != nullptr);
    if (h.s().skill) {
        CHECK_EQ(h.s().skill->data.steps.size(), size_t(2));
        CHECK_NEAR(h.s().skill->clip.length, h.s().duration, 0.051);
        CHECK_EQ(h.s().skill->clip_events.size(), size_t(6));
    }
    h.session->clear_clip();
    CHECK(h.s().skill == nullptr);

    // A sequence the model has no clip for: said, and the model stays.
    h.session->play_sequence(tok("zzzz"), 0, true, 'u', -1);
    h.settle();
    CHECK(h.s().error.find("has no clip for zzzz") != std::string::npos);
    CHECK_FALSE(h.s().busy);
    CHECK(h.s().host != nullptr);

    // Nothing bound and nothing remembered: the first model of the graph plays the list.
    h.session->play_sequence(tok("walk"), -1, true, 'u', -1);
    h.settle();
    CHECK_EQ(h.s().clip_name, std::string("walk"));
    // A model that does not load.
    h.session->pick_host(404);
    h.settle();
    CHECK(h.s().error.find("404") != std::string::npos);
    h.session->pick_host(0);
    h.settle();
    CHECK_EQ(h.s().error, std::string());
    CHECK_EQ(h.s().clip_name, std::string("walk"));
}

// The host model goes up only for the entry on show: an archive entry the list also
// selected, or a loose file, which the list's old selection does not name.
CM_TEST(shell_anim, a_loose_file_is_current_whatever_the_list_selected) {
    CHECK(shell::anim_entry_current(42, 42, 42, false));
    CHECK_FALSE(shell::anim_entry_current(42, 42, 7, false));   // another row is selected
    CHECK_FALSE(shell::anim_entry_current(42, 7, 42, false));   // the pane moved on
    CHECK(shell::anim_entry_current(0, 0, 42, true));           // a loose file after row 42
    CHECK(shell::anim_entry_current(0, 0, 0, true));
    CHECK_FALSE(shell::anim_entry_current(0, 0, 42, false));    // no loose file on show
    CHECK_FALSE(shell::anim_entry_current(0, 42, 42, true));
}

} // namespace

// ----------------------------------------------------- proposed blend tree --

namespace {
shell::AnimBlend blend_of(const std::vector<std::pair<const char*, float>>& clips) {
    shell::AnimBlend b;
    for (const auto& [name, speed] : clips) {
        castlemist::ripper::BlendClip c;
        c.token = tok(name);
        c.name = cm::labelName64(c.token);
        c.seconds = 0.8f;
        c.speed = speed;
        b.clips.push_back(c);
    }
    b.tree = castlemist::ripper::propose_blend_tree(b.clips);
    return b;
}
const shell::AnimGraphRow* row_of(const std::vector<shell::AnimGraphRow>& rows, const std::string& text) {
    for (const shell::AnimGraphRow& r : rows)
        if (r.text == text) return &r;
    return nullptr;
}
} // namespace

// Stance by stance, as the tree groups them, each clip with its direction and its speed.
CM_TEST(shell_anim, clip_rows_are_grouped_by_stance_with_direction_and_speed) {
    ex::AnimFileView v;
    for (const auto& [name, speed] : std::vector<std::pair<const char*, float>>{
             {"chaira", 0.f}, {"wgmrun    f", 220.f}, {"ugmrun    l", 200.f}, {"ugmidle", 0.f}}) {
        ex::AnimClipInfo c;
        c.token = tok(name);
        c.name = cm::labelName64(c.token);
        c.moveSpeed = speed;
        v.clips.push_back(c);
    }
    auto rows = shell::anim_clip_rows(v, "");
    std::vector<int> clips;
    std::vector<std::string> heads;
    for (const auto& r : rows) {
        clips.push_back(r.clip);
        if (r.clip < 0) heads.push_back(r.name + ", " + r.detail);
    }
    CHECK_EQ(heads.size(), size_t(3));
    if (heads.size() != 3) return;
    const castlemist::ripper::BlendNode tree = shell::anim_blend_of(v)->tree;
    CHECK_EQ(tree.children.size(), size_t(3));
    for (size_t i = 0; i < 3 && i < tree.children.size(); ++i) CHECK(heads[i].rfind(tree.children[i].name + ", ", 0) == 0);
    CHECK_EQ(heads[0], std::string("Unarmed, 2 clips"));
    CHECK_EQ(heads[2], std::string("Other, 1 clip"));
    CHECK(clips == std::vector<int>({-1, 2, 3, -1, 1, -1, 0}));
    CHECK_EQ(rows[1].direction, std::string("Left"));
    CHECK_EQ(rows[1].speed, std::string("5.1 m/s"));
    CHECK_EQ(rows[2].direction, std::string());
    CHECK_EQ(rows[2].speed, std::string());

    // A filter leaves out the stances without a match, and their headings.
    rows = shell::anim_clip_rows(v, "run");
    CHECK_EQ(shell::anim_filter_summary(rows, v.clips.size()), std::string("2 of 4 clips"));   // headings are no clips
    CHECK_EQ(rows.size(), size_t(4));

    // An imported clip's speed comes with the tree, once its bank is read.
    shell::AnimBlend b = *shell::anim_blend_of(v);
    v.clips[1].moveSpeed = 0;
    CHECK_EQ(shell::anim_clip_rows(v, "wgmrun")[1].speed, std::string());
    CHECK_EQ(shell::anim_clip_rows(v, "wgmrun", &b)[1].speed, std::string("5.6 m/s"));
}

// A model with meshes lists its clips; one with the rest clip alone has none to list.
CM_TEST(shell_anim, a_model_with_meshes_and_clips_has_a_list) {
    ModelPreview m;
    m.animClips.resize(1);
    m.animClips[0].duration = 1.0f;
    m.animClipTokens = {shell::kAnimRestClipToken};
    CHECK(shell::anim_model_clips(m) == nullptr);   // no meshes
    m.meshes.resize(1);
    CHECK(shell::anim_model_clips(m) == nullptr);   // the rest clip only
    m.animClips.resize(3);
    m.animClips[1].duration = 0.8f;
    m.animClipTokens.push_back(tok("ugmrun    f"));
    m.animClipMoveSpeed = {0.f, 210.f};             // shorter than the clips: no speed for the last
    m.animClipBank = {0, 0, 77};
    const auto v = shell::anim_model_clips(m);
    CHECK(v != nullptr);
    if (!v) return;
    CHECK_EQ(v->clips.size(), size_t(3));
    CHECK_EQ(v->ownClips, size_t(2));
    CHECK(v->imports == std::vector<uint32_t>({77}));
    CHECK_EQ(v->clips[1].moveSpeed, 210.0f);
    CHECK_EQ(shell::anim_model_clips_summary(*v), std::string("3 clips, 1 from other files"));
    bool run = false;
    for (const auto& r : shell::anim_clip_rows(*v, "")) run |= r.clip == 1 && r.direction == "Forward" && r.speed == "5.3 m/s";
    CHECK(run);
}

// A model's own clips first, then the ones borrowed from a shared bank, told apart.
CM_TEST(shell_anim, a_models_own_clips_come_before_the_shared_ones) {
    ModelPreview m;
    m.meshes.resize(1);
    const std::vector<std::pair<uint64_t, uint32_t>> clips = {
        {shell::kAnimRestClipToken, 0}, {tok("ugmrun    f"), 77}, {tok("chaira"), 0}, {tok("chairb"), 77}, {tok("chairc"), 0}};
    for (const auto& [token, bank] : clips) {
        m.animClips.emplace_back().duration = 1.0f;
        m.animClipTokens.push_back(token);
        m.animClipBank.push_back(bank);
    }
    const auto told = [&](const std::string& filter) {
        std::vector<std::pair<int, std::string>> out;
        const auto v = shell::anim_model_clips(m);
        if (v)
            for (const auto& r : shell::anim_clip_rows(*v, filter, nullptr, true)) {
                out.push_back({r.clip, r.clip < 0 ? r.name : std::string()});
                CHECK_EQ(r.clip < 0 && r.tip.empty(), r.clip < 0 && r.name.rfind("Shared", 0) != 0);
            }
        return out;
    };
    using Rows = std::vector<std::pair<int, std::string>>;
    // The lines move; each still names its clip by the index the exports use.
    CHECK(told("") == Rows({{0, ""}, {2, ""}, {4, ""}, {-1, "Shared: Unarmed"}, {1, ""}, {-1, "Shared: Other"}, {3, ""}}));
    CHECK(told("chairb") == Rows({{-1, "Shared: Other"}, {3, ""}}));
    m.animClipTokens[1] = tok("chaird");   // one stance: no more than "Shared"
    CHECK(told("") == Rows({{0, ""}, {2, ""}, {4, ""}, {-1, "Shared"}, {1, ""}, {3, ""}}));
    // Only the rest clip is its own: nothing to tell apart.
    m.animClipBank = {0, 77, 77, 77, 77};
    CHECK(told("") == Rows({{0, ""}, {1, ""}, {2, ""}, {3, ""}, {4, ""}}));
    m.animClipBank = {0, 0, 0, 0, 0};
    CHECK(told("") == Rows({{0, ""}, {1, ""}, {2, ""}, {3, ""}, {4, ""}}));
}

CM_TEST(shell_anim, blend_rows_show_length_speed_and_what_a_filter_asks_for) {
    const shell::AnimBlend b = blend_of({{"ugmrun    f", 210}, {"ugmrun    l", 200}, {"ugmwalk   f", 80}, {"ugmidle", 0}, {"chaira", 0},
                                         {"wgmrun    f", 220}, {"ugaslash", 0}});
    // Open at first: the unarmed stance's moves.
    const std::set<uint64_t> open = shell::anim_blend_open(b);
    std::vector<shell::AnimGraphRow> rows = shell::anim_blend_rows(b, "", open);
    const shell::AnimGraphRow* run = row_of(rows, "ugmrun    f");
    CHECK(run != nullptr);
    if (!run) return;
    CHECK(run->kind == shell::AnimNodeKind::Clip && run->playable && !run->expandable);
    CHECK_EQ(run->clip, 0);
    CHECK_EQ(run->detail, std::string("Forward") + kDot + "0.80 s" + kDot + "5.3 m/s");
    CHECK_EQ(run->depth, 3);
    const shell::AnimGraphRow* moving = row_of(rows, "Moving");
    CHECK(moving && moving->kind == shell::AnimNodeKind::Group && moving->expanded && !moving->playable);
    if (moving) CHECK_EQ(moving->detail, std::string("3 clips") + kDot + "2.0-5.3 m/s" + kDot + "by speed");
    CHECK(row_of(rows, "wgmrun    f") == nullptr);  // its stance is closed
    CHECK(row_of(rows, "Other") != nullptr);
    CHECK_EQ(rows.back().text, std::string("Other"));
    std::set<uint64_t> keys;
    for (const shell::AnimGraphRow& r : rows) CHECK(keys.insert(r.key).second);
    // All closed: the stances and Other.
    CHECK_EQ(shell::anim_blend_rows(b, "", {}).size(), size_t(3));

    // A name opens what leads to it; a group's name keeps its own arrow.
    rows = shell::anim_blend_rows(b, "SLASH", {});
    CHECK_EQ(rows.size(), size_t(3));
    CHECK_EQ(rows.back().text, std::string("ugaslash"));
    rows = shell::anim_blend_rows(b, "standing", {});
    CHECK_EQ(rows.back().text, std::string("Standing"));
    // A sequence's template finds the clips it can play, in every stance.
    rows = shell::anim_blend_rows(b, shell::anim_sequence_label(tok("ugmrun    f") & ~uint64_t(0x1F)), {});
    CHECK(row_of(rows, "ugmrun    f") && row_of(rows, "wgmrun    f"));
    CHECK(!row_of(rows, "ugmrun    l") && !row_of(rows, "ugmwalk   f"));
    CHECK(shell::anim_blend_rows(b, "?zzz", {}).empty());

    CHECK_EQ(shell::anim_blend_summary(b), std::string("7 clips, 6 in groups, 1 in Other"));
    CHECK_EQ(shell::anim_blend_summary(b, "SLASH"), std::string("1 of 7 clips"));
    CHECK_EQ(shell::anim_blend_summary(b, "?zzz"), std::string("0 of 7 clips"));
}

CM_TEST(shell_anim, session_builds_the_tree_of_a_file_and_plays_from_it) {
    Harness h;
    h.session->build_blend(0);  // nothing is open: nothing to do
    CHECK_FALSE(h.s().blend_busy);
    h.session->open_file(8, {kModelFile}, Harness::bytes(model_file()), h.archive.anic_base, 0);
    h.settle();
    h.session->build_blend(0);
    CHECK(h.s().blend_busy);
    h.settle();
    CHECK_FALSE(h.s().blend_busy);
    CHECK(h.s().blend != nullptr);
    if (!h.s().blend) return;
    CHECK_EQ(h.s().blend->model, 0u);
    CHECK_EQ(h.s().blend->clips.size(), h.s().file->clips.size());
    for (size_t i = 0; i < h.s().blend->clips.size(); ++i) {
        CHECK_EQ(h.s().blend->clips[i].name, h.s().file->clips[i].name);
        CHECK(!castlemist::ripper::blend_path(h.s().blend->tree, static_cast<int>(i)).empty());
    }
    h.session->play_blend_clip(1);
    h.settle();
    CHECK_EQ(h.s().clip_index, 1);
    CHECK_EQ(h.s().clip_name, h.s().blend->clips[1].name);
    const uint64_t serial = h.s().clip_serial;
    h.session->play_blend_clip(99);
    h.session->play_blend_clip(-1);
    h.settle();
    CHECK_EQ(h.s().clip_serial, serial);
    // Another entry lets go of it.
    h.session->open_file(9, {kBankFile}, Harness::bytes(bank_file()), h.archive.anic_base, 0);
    CHECK(h.s().blend == nullptr);
    h.settle();
    CHECK(h.s().blend == nullptr);
}

// "spin" is three clips in a row: they come together, and what they key moves along.
CM_TEST(shell_anim, session_plays_a_skill_whose_clip_comes_in_parts) {
    Harness h;
    h.archive.files.files[kModelFile] = parts_file();
    const std::vector<uint8_t> anic = make_packfile(
        "anic", {{"mach", 1, mach_payload()}, {"seqn", 0, seqn_payload("spin")}, {"fall", 0, fall_payload()}, {"cnfg", 0, cnfg_payload()}});
    h.session->open_graph(500, Harness::bytes(anic), 0);
    h.settle();
    h.session->pick_host(kModelFile);
    h.settle();
    h.session->play_sequence(tok("spin"), -1, true, 'u', 0);
    h.settle();
    CHECK_EQ(h.s().error, std::string());
    CHECK(h.s().skill != nullptr);
    CHECK(h.s().clip != nullptr);
    if (!h.s().skill || !h.s().clip) return;
    CHECK_EQ(h.s().skill->data.steps.size(), size_t(2));
    CHECK_EQ(h.s().clip->animClips.size(), size_t(3));
    CHECK_EQ(h.s().parts.size(), size_t(3));
    if (h.s().parts.size() != 3) return;
    CHECK_NEAR(h.s().parts[0] + h.s().parts[1] + h.s().parts[2], h.s().duration, 1e-5);
    CHECK_NEAR(h.s().skill->clip.start, h.s().parts[0], 1e-5);
    CHECK_NEAR(h.s().skill->clip.loop, h.s().parts[1], 1e-5);
    CHECK_NEAR(h.s().skill->clip.length, h.s().duration, 1e-5);
    h.session->clear_clip();
    CHECK(h.s().parts.empty());
}

// The host map takes a minute on the real archive: what waits for it must not hold up
// anything else.
CM_TEST(shell_anim, session_stays_free_while_a_tree_waits_for_the_host_map) {
    Harness h;
    h.archive.hold = true;
    const auto looking = [&] { return h.s().status.find("Looking for a model") == 0; };
    h.session->open_graph(500, Harness::bytes(anic_file()), 0);
    CHECK(h.pump_until([&] { return h.s().graph != nullptr; }));
    h.session->build_blend(tok("zzzz"));  // no model has it: the map is asked
    CHECK(h.pump_until(looking));
    CHECK(h.s().blend_busy);

    // A sequence plays meanwhile, and the tree still waits.
    h.session->play_sequence(tok("idle"), -1, true, 'u', -1);
    CHECK(h.pump_until([&] { return h.s().clip != nullptr; }));
    CHECK(h.s().blend_busy && h.s().blend == nullptr);
    // A newer tree takes the older one's place, and its note goes.
    h.session->build_blend(0);
    CHECK(h.pump_until([&] { return h.s().blend != nullptr; }));
    CHECK_FALSE(h.s().blend_busy);
    CHECK_FALSE(looking());

    // A sequence that waits gives way to a click on a clip.
    h.session->play_sequence(tok("zzzz"), -1, true, 'u', -1);
    CHECK(h.pump_until(looking));
    const uint64_t serial = h.s().clip_serial;
    h.session->play_blend_clip(0);
    CHECK(h.pump_until([&] { return h.s().clip_serial > serial; }));
    CHECK_FALSE(looking());
    CHECK_FALSE(h.s().busy);

    // Another entry opens, with a tree on its way. It has no rig, so its model comes later.
    h.session->build_blend(tok("zzzz"));
    CHECK(h.pump_until(looking));
    h.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), 0, kModelFile);
    CHECK(h.pump_until([&] { return h.s().file != nullptr && h.s().host_searching; }));

    // The map comes: the file has its model, and nothing of what was dropped shows up.
    h.archive.hold = false;
    h.settle();
    CHECK_EQ(h.s().kind, 1);
    CHECK_EQ(h.s().host_file, kModelFile);
    CHECK_EQ(h.s().clip_name, std::string("clip"));
    CHECK(h.s().blend == nullptr);
    CHECK_EQ(h.s().status, std::string());
}

CM_TEST(shell_anim, session_goes_on_with_what_waited_when_the_host_map_is_there) {
    // A clip file with no rig, clicked while its model is looked for.
    Harness h;
    h.archive.hold = true;
    h.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), h.archive.anic_base, 0);
    CHECK(h.pump_until([&] { return h.s().host_searching; }));
    h.session->play_clip(0);
    h.archive.hold = false;
    h.settle();
    CHECK_FALSE(h.s().host_searching);
    CHECK_FALSE(h.s().busy);
    CHECK_EQ(h.s().host_file, kModelFile);
    CHECK(h.s().clip != nullptr);
    CHECK_EQ(h.s().fit.matched, 2);  // it was fitted to the model that was found

    // A model picked during the search stays, and shows at once.
    Harness p;
    p.archive.hold = true;
    p.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), p.archive.anic_base, 0);
    CHECK(p.pump_until([&] { return p.s().host_searching; }));
    p.session->pick_host(kModelFile);
    CHECK(p.pump_until([&] { return p.s().clip != nullptr; }));
    CHECK(p.s().host_picked && !p.s().host_searching);
    const uint64_t host = p.s().host_serial;
    p.archive.hold = false;
    p.settle();
    CHECK(p.s().host_picked);
    CHECK_EQ(p.s().host_serial, host);

    // A tree that waited for the map is built when it is there.
    Harness t;
    t.archive.hold = true;
    t.session->open_graph(500, Harness::bytes(anic_file()), 0);
    CHECK(t.pump_until([&] { return t.s().graph != nullptr; }));
    t.session->build_blend(tok("zzzz"));
    CHECK(t.pump_until([&] { return !t.s().status.empty() && t.s().blend_busy; }));
    t.archive.hold = false;
    t.settle();
    CHECK(t.s().blend != nullptr && !t.s().blend_busy);
    CHECK_EQ(t.s().status, std::string());

    // The session may go while something still waits.
    Harness gone;
    gone.archive.hold = true;
    gone.session->open_file(900, {kClipFile}, Harness::bytes(clip_file()), gone.archive.anic_base, 0);
    CHECK(gone.pump_until([&] { return gone.s().host_searching; }));
}

CM_TEST(shell_anim, session_builds_the_graphs_tree_on_a_model_that_plays_the_sequence) {
    Harness h;
    h.session->open_graph(500, Harness::bytes(anic_file()), 0);
    h.settle();
    h.session->build_blend(tok("idle") & ~uint64_t(0x1F));
    h.settle();
    CHECK(h.s().blend != nullptr);
    if (!h.s().blend) return;
    CHECK_EQ(h.s().blend->model, kModelFile);
    CHECK_EQ(h.s().host_file, kModelFile);        // its model is on show, at rest
    CHECK(h.s().clip == nullptr);
    int walk = -1;
    for (size_t i = 0; i < h.s().blend->clips.size(); ++i)
        if (h.s().blend->clips[i].name == "walk") walk = static_cast<int>(i);
    CHECK(walk >= 0);
    const int built = h.archive.hosts_built;
    h.session->play_blend_clip(walk);
    CHECK(h.s().busy);
    h.settle();
    CHECK_EQ(h.s().clip_name, std::string("walk"));
    CHECK_EQ(h.archive.hosts_built, built);       // the same model, not built again

    // A newer clip and a newer tree replace the older ones.
    h.session->play_blend_clip(walk);
    h.session->play_blend_clip(0);
    h.settle();
    CHECK_EQ(h.s().clip_name, h.s().blend->clips[0].name);

    // No model has it: the tree is there all the same, for the clips there are.
    h.session->build_blend(tok("zzzz"));
    h.settle();
    CHECK(h.s().blend != nullptr && !h.s().blend_busy);
    CHECK_EQ(h.s().status, std::string());

    // A picked model that does not load is said, and the older tree stays.
    h.session->clear_clip();
    h.session->pick_host(404);
    h.session->build_blend(0);
    h.settle();
    CHECK(h.s().error.find("404") != std::string::npos);
    CHECK_FALSE(h.s().blend_busy);
}
