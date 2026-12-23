/// @file
/// @brief Tests for resolving a GW2 animation machine to clips (ripper/animator.h),
///        on hand-built machines and clip lists.

#include "test_framework.h"

#include "castlemist/ripper/animator.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace castlemist::ripper;
using castlemist::model::AnimMachine;
using castlemist::model::AnimMachineAction;
using castlemist::model::AnimMachineState;
using castlemist::model::AnimMachineTransition;
using castlemist::model::tokenizeBoneName;

namespace {

// Templates and clip names pack the same way: letters 1..26, anything else 0
// (a space in a clip name, '_' here for an empty template slot).
uint64_t tok(const std::string& s) { return tokenizeBoneName(s); }

AnimMachineAction play(const std::string& tmpl, float in, float out = 0, uint32_t flags = 0) {
    AnimMachineAction a;
    a.kind = AnimMachineAction::PlayAnimation;
    a.sequence = tok(tmpl);
    a.blendInTime = in;
    a.blendOutTime = out;
    a.flags = flags;
    return a;
}

AnimMachineAction rotate_z(float degrees) {
    AnimMachineAction a;
    a.kind = AnimMachineAction::SetRotation;
    const float h = degrees * 3.14159265f / 360.0f;
    a.rotation[2] = std::sin(h);
    a.rotation[3] = std::cos(h);
    return a;
}

}  // namespace

CM_TEST(animator, fills_the_stance_slot_only_when_empty) {
    CHECK_EQ(fill_stance(tok("_gmrun____f"), 'u'), tok("ugmrun____f"));
    CHECK_EQ(fill_stance(tok("wgmrun____f"), 'u'), tok("wgmrun____f"));
}

CM_TEST(animator, empty_template_slots_match_any_letter) {
    CHECK(sequence_matches(tok("ugmrun____f"), tok("ugmrun    f ")));
    CHECK(!sequence_matches(tok("ugmrun____f"), tok("ugmrun    b ")));
    CHECK(sequence_matches(tok("_gmrun____f"), tok("wgmrun    f ")));
    // the variant nibble (a two-digit suffix) does not take part
    CHECK(sequence_matches(tok("ugmidle"), tok("ugmidle") | (4ull << 60)));
}

CM_TEST(animator, find_clip_prefers_the_stance_then_unarmed_then_variant_zero) {
    const std::vector<uint64_t> clips = {tok("wgmrun    f "), tok("ugmrun    f ") | (4ull << 60), tok("ugmrun    f "),
                                         tok("hgmidle")};
    CHECK_EQ(find_clip(tok("_gmrun____f"), clips, 'w'), 0);
    CHECK_EQ(find_clip(tok("_gmrun____f"), clips, 'g'), 2);  // no 'g' clip: unarmed, variant 0
    CHECK_EQ(find_clip(tok("_gmidle"), clips, 'g'), 3);      // no g, no u: anything
    CHECK_EQ(find_clip(tok("_gmwalk___f"), clips, 'u'), -1);
    CHECK_EQ(find_clip(0, clips, 'u'), -1);
}

CM_TEST(animator, plans_states_rotations_and_transition_clips) {
    AnimMachine m;
    AnimMachineState idle;
    idle.name = "Ground Idle";
    idle.actions = {play("_gmidle", 0.25f)};
    AnimMachineTransition start;
    start.targetStateName = "Ground Run Forward";
    start.actions = {play("_gtidlerunf", 0.0f, 0.1f, 16)};
    AnimMachineTransition mount;  // to a state the plan drops
    mount.targetStateName = "Mount Ground Idle";
    idle.transitions = {start, mount};
    AnimMachineState run;
    run.name = "Ground Run Forward";
    run.actions = {play("_gmrun____f", 0.05f)};
    AnimMachineState diag;
    diag.name = "Ground Run Forward Left";
    diag.actions = {rotate_z(30.0f), play("_gmrun____f", 0.25f)};
    AnimMachineState mounted;
    mounted.name = "Mount Ground Idle";
    mounted.actions = {play("_wmidle", 0.1f)};
    m.states = {idle, run, diag, mounted};

    const std::vector<uint64_t> clips = {tok("ugmidle"), tok("ugmrun    f "), tok("ugtidlerunf")};
    const AnimatorPlan p = plan_animator(m, clips, 'u', is_locomotion_state);

    CHECK_EQ(p.states.size(), 3u);
    CHECK_EQ(p.states[0].clip, 0);
    CHECK_NEAR(p.states[0].blendIn, 0.25f, 1e-6f);
    CHECK_EQ(p.states[2].clip, 1);  // the diagonal plays the straight clip...
    CHECK_NEAR(p.states[2].yawDegrees, 30.0f, 1e-3f);  // ...turned
    CHECK_EQ(p.transitions.size(), 1u);  // the one into Mount Ground Idle is dropped
    CHECK_EQ(p.transitions[0].clip, 2);
    CHECK_NEAR(p.transitions[0].blendOut, 0.1f, 1e-6f);
    CHECK(p.clips == (std::vector<int>{0, 1, 2}));
    CHECK(p.missing.empty());
}

CM_TEST(animator, a_looping_state_takes_the_loop_part_a_one_shot_the_intro) {
    const std::vector<uint64_t> clips = {tok("uamfall") | (4ull << 60), tok("uamfall") | (8ull << 60), tok("uamfall") | (12ull << 60)};
    CHECK_EQ(find_clip(tok("_amfall"), clips, 'u', true), 1);
    CHECK_EQ(find_clip(tok("_amfall"), clips, 'u', false), 0);
}

CM_TEST(animator, reports_templates_no_clip_matches) {
    AnimMachine m;
    AnimMachineState s;
    s.name = "Ground Walk Forward";
    s.actions = {play("_gmwalk___f", 0.1f)};
    m.states = {s};
    const AnimatorPlan p = plan_animator(m, {tok("ugmidle")}, 'u');
    CHECK_EQ(p.states[0].clip, -1);
    CHECK(p.missing == (std::vector<std::string>{"_gmwalk___f"}));
}

CM_TEST(animator, locomotion_states_leave_out_mounts_and_combat) {
    CHECK(is_locomotion_state("Ground Idle"));
    CHECK(is_locomotion_state("Ground Walk Backward Left"));
    CHECK(is_locomotion_state("Ground Sprint Forward Right"));
    CHECK(is_locomotion_state("Air Jump Prepare Forward"));
    CHECK(is_locomotion_state("Air Fall"));
    CHECK(is_locomotion_state("Ground Alert"));
    CHECK(is_locomotion_state("Water Swim Up Forward Left"));
    CHECK(is_locomotion_state("Water Surface Swim Backward"));
    CHECK(!is_locomotion_state("Water Limp Forward"));
    CHECK(!is_locomotion_state("Water Death"));
    CHECK(!is_locomotion_state("Mount Ground Idle"));
    CHECK(!is_locomotion_state("Ground Death Fire"));
    CHECK(!is_locomotion_state("Air Fall Tumble"));
}

CM_TEST(animator, character_states_are_everything_but_mounts) {
    CHECK(is_character_state("Ground Evade Backward"));
    CHECK(is_character_state("Air Glide Boost Left"));
    CHECK(is_character_state("Ground Death Fire"));
    CHECK(!is_character_state("Mount Air Jump"));
}

CM_TEST(animator, emote_labels_name_player_emotes_only) {
    CHECK_EQ(emote_label("ugesit04"), std::string("Sit"));
    CHECK_EQ(emote_label("ugedance    "), std::string("Dance"));
    CHECK_EQ(emote_label("thumbsup04"), std::string("Thumbs Up"));
    CHECK_EQ(emote_label("Emote_Stretch"), std::string("Stretch"));
    CHECK(emote_label("udtalive").empty());   // the revive, not an emote
    CHECK(emote_label("umewave").empty());    // a mounted variant
}

CM_TEST(animator, clean_clip_names_have_no_spaces) {
    CHECK_EQ(clean_clip_name("ugmrun    f "), std::string("ugmrun_f"));
    CHECK_EQ(clean_clip_name("wgrthrow   l08"), std::string("wgrthrow_l08"));
    CHECK_EQ(clean_clip_name("zeropose"), std::string("zeropose"));
    CHECK_EQ(clean_clip_name("   "), std::string("clip"));
}

CM_TEST(animator, select_clips_keeps_and_renames_with_parallel_data) {
    ModelPreview m;
    for (const char* n : {"a", "b", "c"}) {
        castlemist::granny::Anim a;
        a.name = n;
        m.animClips.push_back(a);
    }
    m.animClipTokens = {10, 20, 30};
    m.animClipBank = {1, 2, 3};
    m.animClipMoveSpeed = {0.0f, 150.0f, 294.0f};
    select_clips(m, {{30, "Run"}, {10, "Idle"}});
    CHECK_EQ(m.animClips.size(), 2u);
    CHECK_EQ(m.animClips[0].name, std::string("Idle"));  // model order is kept
    CHECK_EQ(m.animClips[1].name, std::string("Run"));
    CHECK(m.animClipBank == (std::vector<uint32_t>{1, 3}));
    CHECK_EQ(m.animClipMoveSpeed.size(), 2u);
    CHECK_NEAR(m.animClipMoveSpeed[1], 294.0f, 1e-6f);
}

CM_TEST(animator, json_scales_ground_speed_to_metres) {
    AnimatorPlan p;
    AnimatorState s;
    s.name = "Ground Run Forward";
    s.clip = 0;
    p.states = {s};
    p.clips = {0};
    const nlohmann::json j = animator_json(p, {"ugmrun_f"}, {1.2f}, {100.0f}, true);
    CHECK_EQ(j["clips"][0]["name"].get<std::string>(), std::string("ugmrun_f"));
    CHECK_NEAR(j["clips"][0]["moveSpeed"].get<double>(), 2.54, 1e-6);
    CHECK_EQ(j["states"][0]["clip"].get<std::string>(), std::string("ugmrun_f"));
    CHECK_EQ(j["units"].get<std::string>(), std::string("metres"));
}

// ---- Which clips a plain model export keeps ----

namespace {

ModelPreview clip_model(const std::vector<std::string>& names) {
    ModelPreview m;
    m.hasAnimation = true;
    for (size_t i = 0; i < names.size(); ++i) {
        castlemist::granny::Anim a;
        a.name = names[i];
        a.duration = 1.0f;
        m.animClips.push_back(a);
        m.animClipTokens.push_back(1000 + i);
        m.animClipBank.push_back(static_cast<uint32_t>(i));
        m.animClipMoveSpeed.push_back(static_cast<float>(i));
        m.animClipVis.emplace_back();
        m.animClipConsts.emplace_back();
        m.animClipUvs.emplace_back();
        m.animClipEffectTracks.emplace_back();
    }
    return m;
}

// `basic` basic clips first, then fillers up to `total`.
ModelPreview big_model(size_t total, size_t basic) {
    std::vector<std::string> names;
    for (size_t i = 0; i < total; ++i)
        names.push_back(i < basic ? "ugmwalk   f" + std::to_string(10 + i) : "wgaslash" + std::to_string(i));
    return clip_model(names);
}

}  // namespace

CM_TEST(clip_pick, a_rig_with_unarmed_moves_keeps_those) {
    const std::vector<std::string> names = {
        "ugmidle     ", "ugmrun    f ", "uamjump     ", "uwmswim   f ", "ugmSlide", "UGMWALK   F ",   // kept
        "wgmrun    f ", "wgmidle     ", "ugeslash", "zeropose", "ug", "", "walkpose", "ummglide  f ", "ummleanrunl "};
    const std::vector<char> keep = basic_clips(names);
    CHECK_EQ(keep.size(), names.size());
    for (size_t i = 0; i < keep.size(); ++i) CHECK_EQ(int(keep[i]), i < 6 ? 1 : 0);
    // A rider: the mounted idle, walk and run as well, not the rest of the riding.
    CHECK(basic_clips({"ugmidle     ", "ugmrun    f ", "ummidle     ", "ummwalk   f ", "ummrun    f ", "ummglide  f "}) ==
          (std::vector<char>{1, 1, 1, 1, 1, 0}));
}

// Names of real rigs, which kept none, one or two clips under the rule "ugm, uam, uwm only".
namespace {
std::vector<std::string> kept_names(const std::vector<std::string>& names) {
    const std::vector<char> keep = basic_clips(names);
    std::vector<std::string> out;
    for (size_t i = 0; i < names.size(); ++i) if (keep[i]) out.push_back(names[i]);
    return out;
}
bool holds(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
}  // namespace

CM_TEST(clip_pick, a_mount_keeps_its_own_moves) {   // 1875131
    const auto k = kept_names({"zeropose", "ummsprint f ", "ummleansptl ", "ummwalk   b ", "ummidle     ", "umtrunfidl  ",
                               "ummwalk   f ", "ummrun    f ", "ummglide  f ", "umaengage   ", "walkpose", "ummidlelong", "roost"});
    CHECK_EQ(k.size(), size_t{8});
    for (const char* n : {"ummidle     ", "ummwalk   f ", "ummrun    f ", "ummsprint f ", "ummglide  f "}) CHECK(holds(k, n));
}

CM_TEST(clip_pick, a_creature_keeps_the_stance_it_stands_and_walks_in) {
    // 25238: many stances and one unarmed clip, a pick up. One stance goes in whole, the unarmed one too.
    auto k = kept_names({"zeropose", "rgmidle     ", "rgmalert    ", "rgmrun    f ", "wgmidle     ", "wgmwalk   f ",
                         "wgmrun    f ", "wgmdraw     ", "wgmalert    ", "ugmpickup   ", "wgaslash    ", "qgmwalk   f "});
    CHECK_EQ(k.size(), size_t{6});
    for (const char* n : {"wgmidle     ", "wgmwalk   f ", "wgmrun    f ", "wgmdraw     ", "ugmpickup   "}) CHECK(holds(k, n));
    // 2037526: only get-up clips are unarmed.
    k = kept_names({"zeropose", "wgmrun    f ", "wwmalert    ", "wwmswim   f ", "wwmidle      ", "wgmidle     ", "wgmwalk   f ",
                    "ugmgetup  b ", "ugmgetup  f  ", "ughhit      "});
    for (const char* n : {"wgmidle     ", "wgmrun    f ", "wwmswim   f ", "ugmgetup  b "}) CHECK(holds(k, n));
    CHECK(!holds(k, "ughhit      "));
    // An unarmed idle, but the walk and run are another stance's (2758626).
    k = kept_names({"ugmidle     ", "sgmalert    ", "sgmrun    f ", "sgmwalk   f ", "ggmalert    "});
    CHECK(holds(k, "sgmrun    f ") && holds(k, "ugmidle     ") && !holds(k, "ggmalert    "));
    // An unarmed idle and only a walk in the air (1749179): the walk and run on the ground are a stance's.
    k = kept_names({"wgmrun    f ", "wgmidle     ", "uamWalk   f ", "ugmidle     ", "rgmalert    "});
    CHECK(holds(k, "wgmrun    f ") && holds(k, "ugmidle     ") && !holds(k, "rgmalert    "));
    // The idle in one stance, the run in another: both.
    k = kept_names({"xgmidle     ", "jgmrun    f ", "wgaslash    "});
    CHECK_EQ(k.size(), size_t{2});
    // No idle and no walk anywhere (3442694): what comes nearest, ready and swimming.
    k = kept_names({"lgaslash    ", "wwmalert04", "wwmswim   f ", "wgmdashb  f "});
    CHECK_EQ(k.size(), size_t{3});
    // Nothing of the kind.
    CHECK(kept_names({"wguDrink", "StatueSalute", "teaidle", "wgmdraw     "}).empty());
}

CM_TEST(clip_pick, the_note_names_only_the_moves_that_were_kept) {
    ClipPick basic;
    basic.choice = ClipChoice::Basic;
    auto note = [&](const std::vector<std::string>& names) { return plan_clip_pick(clip_model(names), basic).note; };
    CHECK_EQ(note({"ugmidle     ", "ugmrun    f ", "wgaslash"}), std::string("Exported 2 of 3 animations (idle, run and the like)."));
    CHECK_EQ(note({"wwmswim   f ", "wgaslash"}), std::string("Exported 1 of 2 animations (swim and the like)."));
    CHECK_EQ(note({"ugmpickup   ", "wgaslash"}),
             std::string("Exported 1 of 2 animations (the basic moves; none is an idle, walk or run)."));
    CHECK_EQ(note({"wgaslash", "wgaspin"}), std::string("Exported none of the 2 animations: none is an idle, walk or run."));
}

CM_TEST(clip_pick, the_question_fits_a_yes_no_box) {
    std::vector<std::string> names = {"ugmidle     ", "ugmwalk   f ", "ugmrun    f "};
    for (int i = 0; i < 97; ++i) names.push_back("wgaslash" + std::to_string(i));
    CHECK_EQ(clip_question(clip_model(names)),
             std::string("Export all 100 animations? This takes a long time and a lot of disk space.\n\n"
                         "No exports only the 3 basic ones (idle, walk, run and the like)."));
    names.erase(names.begin(), names.begin() + 3);
    CHECK_EQ(clip_question(clip_model(names)),
             std::string("Export all 97 animations? This takes a long time and a lot of disk space.\n\n"
                         "No exports the model without animations: none of them is an idle, walk or run."));
}

CM_TEST(clip_pick, names_that_match_nothing_are_an_error) {
    ClipPick p;
    CHECK(parse_clip_pick("nosuch,neither", p));
    const ModelPreview m = big_model(20, 2);
    CHECK_EQ(clip_pick_error(m, plan_clip_pick(m, p)).rfind(
                 "No animation starts with nosuch or neither. This model has 20: ugmwalk_f10, ugmwalk_f11, wgaslash2, ", 0), size_t{0});
    CHECK(clip_pick_error(m, plan_clip_pick(m, p)).find("and more.") != std::string::npos);
    CHECK(parse_clip_pick("nosuch,wgaslash3", p));
    CHECK(clip_pick_error(m, plan_clip_pick(m, p)).empty());   // one matched; the note names the other
    CHECK(clip_pick_error(m, plan_clip_pick(m, {})).empty());
    const ModelPreview none = clip_model({});
    CHECK(clip_pick_error(none, plan_clip_pick(none, p)).empty());
    CHECK_EQ(plan_clip_pick(none, p).note, std::string("The model has no animations."));
}

CM_TEST(clip_pick, parses_the_choice_words_and_names) {
    ClipPick p;
    CHECK(parse_clip_pick("auto", p) && p.choice == ClipChoice::Auto);
    CHECK(parse_clip_pick("None", p) && p.choice == ClipChoice::None);
    CHECK(parse_clip_pick("basic", p) && p.choice == ClipChoice::Basic);
    CHECK(parse_clip_pick(" ALL ", p) && p.choice == ClipChoice::All);
    CHECK(parse_clip_pick("ugmidle, ugmrun_f", p) && p.choice == ClipChoice::Picked);
    CHECK_EQ(p.names.size(), size_t{2});
    CHECK_EQ(p.names[1], std::string("ugmrun_f"));
    CHECK(!parse_clip_pick("", p));
    CHECK(!parse_clip_pick(" , ", p));
}

CM_TEST(clip_pick, a_model_with_few_clips_keeps_all_and_says_nothing) {
    const ModelPreview m = big_model(kManyClips, 3);
    const ClipPickResult r = plan_clip_pick(m, {});
    CHECK(r.used == ClipChoice::All);
    CHECK_EQ(r.kept, kManyClips);
    CHECK(r.note.empty());
    CHECK(plan_clip_pick(clip_model({}), {}).note.empty());
}

CM_TEST(clip_pick, a_model_with_many_clips_keeps_the_basic_ones_and_says_so) {
    const ModelPreview m = big_model(648, 12);
    const ClipPickResult r = plan_clip_pick(m, {});
    CHECK(r.used == ClipChoice::Basic);
    CHECK_EQ(r.total, size_t{648});
    CHECK_EQ(r.kept, size_t{12});
    CHECK_EQ(r.note, std::string("Exported 12 of 648 animations (walk and the like)."));
}

CM_TEST(clip_pick, nothing_is_left_out_without_a_line) {
    const ModelPreview m = big_model(100, 0);
    CHECK_EQ(plan_clip_pick(m, {}).note,
             std::string("Exported none of the 100 animations: none is an idle, walk or run."));
    ClipPick none;
    none.choice = ClipChoice::None;
    CHECK_EQ(plan_clip_pick(big_model(5, 1), none).note,
             std::string("Exported none of the 5 animations."));
    ClipPick all;
    all.choice = ClipChoice::All;
    const ClipPickResult r = plan_clip_pick(big_model(100, 4), all);
    CHECK_EQ(r.kept, size_t{100});
    CHECK_EQ(r.note, std::string("Exported all 100 animations."));
}

CM_TEST(clip_pick, picked_names_match_clean_names_from_the_start) {
    const ModelPreview m = clip_model({"ugmidle     ", "ugmrun    f ", "ugmrun    l ", "wgaslash"});
    ClipPick p;
    CHECK(parse_clip_pick("UGMRUN_f,ugmidle,nosuch", p));
    const ClipPickResult r = plan_clip_pick(m, p);
    CHECK_EQ(r.kept, size_t{2});
    CHECK(r.keep[0] && r.keep[1] && !r.keep[2] && !r.keep[3]);
    CHECK_EQ(r.unmatched.size(), size_t{1});
    CHECK_EQ(r.note, std::string("Exported 2 of 4 animations. No animation starts with: nosuch."));
}

CM_TEST(clip_pick, keep_clips_moves_every_parallel_list) {
    ModelPreview m = clip_model({"a", "ugmidle", "b", "ugmrun"});
    ClipPick basic;
    basic.choice = ClipChoice::Basic;
    keep_clips(m, plan_clip_pick(m, basic).keep);
    CHECK_EQ(m.animClips.size(), size_t{2});
    CHECK_EQ(m.animClips[0].name, std::string("ugmidle"));
    CHECK_EQ(m.animClips[1].name, std::string("ugmrun"));
    CHECK_EQ(m.animClipTokens.size(), size_t{2});
    CHECK_EQ(m.animClipTokens[1], uint64_t{1003});
    CHECK_EQ(m.animClipBank[0], uint32_t{1});
    CHECK_EQ(m.animClipMoveSpeed.size(), size_t{2});
    CHECK_EQ(m.animClipVis.size(), size_t{2});
    CHECK_EQ(m.animClipConsts.size(), size_t{2});
    CHECK_EQ(m.animClipUvs.size(), size_t{2});
    CHECK_EQ(m.animClipEffectTracks.size(), size_t{2});
}
