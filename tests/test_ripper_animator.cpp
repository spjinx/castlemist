/// @file
/// @brief Tests for resolving a GW2 animation machine to clips (ripper/animator.h),
///        on hand-built machines and clip lists.

#include "test_framework.h"

#include "ripper_real_data.h"

#include "castlemist/db/index_db.h"
#include "castlemist/ripper/animator.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <set>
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

CM_TEST(animator, find_clip_asks_the_games_stand_ins_before_it_guesses) {
    const std::vector<uint64_t> clips = {tok("ugmrun____f"), tok("wgmrun____f"), tok("cgmidle")};
    const std::vector<castlemist::model::AnimFallback> falls = {
        {tok("cgmrun____f"), {tok("zgmrun____f"), tok("wgmrun____f"), tok("ugmrun____f")}},
        {tok("cgmidle"), {tok("ugmrun____f")}}};
    uint64_t used = 1;
    CHECK_EQ(find_clip(tok("_gmrun____f"), clips, 'c', true, falls, &used), 1);  // the first one the model has
    CHECK_EQ(used, tok("wgmrun____f"));
    CHECK_EQ(find_clip(tok("_gmrun____f"), clips, 'c'), 0);                      // without the list: a guess
    CHECK_EQ(find_clip(tok("_gmidle"), clips, 'c', true, falls, &used), 2);      // it has the clip itself
    CHECK_EQ(used, uint64_t(0));
    CHECK_EQ(find_clip(tok("_gmrun____f"), clips, 'g', true, falls, &used), 0);  // not in the list: the guess stays
    CHECK_EQ(used, uint64_t(0));
    CHECK_EQ(find_clip(tok("_gmwalk"), clips, 'c', true, falls), -1);
}

CM_TEST(animator, a_clip_with_more_letters_is_another_clip) {
    // The empty letters of a template count: "jump" is not "jump forward", even when that comes first.
    const std::vector<uint64_t> clips = {tok("gamjump___f"), tok("gamjump"), tok("gamland____s"), tok("wamland")};
    const std::vector<castlemist::model::AnimFallback> falls = {{tok("gamland"), {tok("wamland")}}};
    CHECK_EQ(find_clip(tok("_amjump"), clips, 'g'), 1);
    ClipMatch m = match_clip(tok("_amland"), clips, 'g', false, falls);
    CHECK_EQ(m.clip, 3);
    CHECK(m.from == ClipFrom::Game);
    CHECK_EQ(m.standIn, tok("wamland"));
    m = match_clip(tok("_amland"), clips, 'g', false, {});  // no list: the near one, as a guess
    CHECK_EQ(m.clip, 2);
    CHECK(m.from == ClipFrom::Guess);
}

CM_TEST(animator, a_clip_split_in_parts_is_there_under_its_name) {
    // The bank names an intro, a loop and an outro as one animation without a variant.
    const uint64_t intro = 4ull << 60, loop = 8ull << 60;
    const std::vector<uint64_t> clips = {tok("wamfall") | intro, tok("wamfall") | loop, tok("uamfall")};
    const std::vector<castlemist::model::AnimFallback> falls = {{tok("gamfall"), {tok("wamfall"), tok("uamfall")}},
                                                                {tok("hamfall"), {tok("wamfall") | loop}},
                                                                {tok("samfall"), {tok("wamfall") | (12ull << 60), tok("uamfall")}}};
    CHECK_EQ(match_clip(tok("_amfall"), clips, 'w', true, falls).clip, 1);
    CHECK(match_clip(tok("_amfall"), clips, 'w', true, falls).from == ClipFrom::Own);
    CHECK_EQ(match_clip(tok("_amfall"), clips, 'g', true, falls).clip, 1);   // the stand-in's loop
    CHECK_EQ(match_clip(tok("_amfall"), clips, 'g', false, falls).clip, 0);  // or its intro
    CHECK_EQ(match_clip(tok("_amfall"), clips, 'h', false, falls).clip, 1);  // the list names the part
    CHECK_EQ(match_clip(tok("_amfall"), clips, 's', true, falls).clip, 2);   // that part is not there: the next name
}

namespace {

// A stance 'c' machine: idle (its own clip), run (the game's list), kneel (nothing in the list),
// swim (no clip at all), and a landing on the way to idle.
AnimMachine stand_in_machine(uint32_t land_flags) {
    AnimMachine m;
    const auto state = [](const char* name, const char* tmpl) {
        AnimMachineState s;
        s.name = name;
        s.actions = {play(tmpl, 0.1f)};
        return s;
    };
    m.states = {state("Ground Idle", "_gmidle"), state("Ground Run Forward", "_gmrun____f"),
                state("Ground Run Forward Left", "_gmrun____f"), state("Ground Kneel", "_gmkneel"), state("Water Idle", "_wmidle")};
    AnimMachineTransition land;
    land.targetStateName = "Ground Idle";
    land.actions = {play("_amland", 0.0f, 0.1f, land_flags)};
    m.states[1].transitions = {land};
    return m;
}
const uint64_t kIntro = 4ull << 60, kLoop = 8ull << 60;
std::vector<uint64_t> stand_in_clips() {
    return {tok("cgmidle"), tok("ugmrun____f"), tok("wgmrun____f"), tok("ugmkneel"),
            tok("wamland") | kIntro, tok("wamland") | kLoop, tok("wgmdraw"), tok("cgmalert")};
}
std::vector<castlemist::model::AnimFallback> stand_in_list() {
    return {{tok("cgmrun____f"), {tok("wgmrun____f"), tok("ugmrun____f")}}, {tok("camland"), {tok("wamland"), tok("ugmrun____f")}},
            {tok("cgmdraw"), {tok("wgmdraw"), tok("cgmalert")}}, {tok("cgmstow"), {tok("cgmalert")}}};
}

}  // namespace

CM_TEST(animator, the_plan_takes_the_games_stand_ins_and_marks_its_own_guesses) {
    const std::vector<uint64_t> clips = stand_in_clips();
    AnimatorPlan p = plan_animator(stand_in_machine(0x10), clips, 'c', {}, stand_in_list());
    add_stance_extras(p, clips, stand_in_list());
    CHECK_EQ(p.states[0].clip, 0);
    CHECK(p.states[0].from == ClipFrom::Own);
    CHECK_EQ(p.states[1].clip, 2);  // the first name of the list the model has, not the unarmed run
    CHECK(p.states[1].from == ClipFrom::Game);
    CHECK_EQ(p.states[3].clip, 3);  // not in the list: still a clip, but ours
    CHECK(p.states[3].from == ClipFrom::Guess);
    CHECK_EQ(p.states[4].clip, -1);
    CHECK(p.states[4].from == ClipFrom::None);
    CHECK_EQ(p.transitions[0].clip, 4);
    CHECK(p.transitions[0].clipFrom == ClipFrom::Game);
    CHECK(p.extras == (std::vector<std::pair<std::string, int>>{{"draw", 6}, {"stow", -1}}));  // a pose is no stow
    CHECK(p.clips == (std::vector<int>{0, 2, 3, 4, 6}));  // every stand-in is among the clips to export
    CHECK_EQ(p.standIns.size(), 4u);
    CHECK(p.standIns[0].states == (std::vector<std::string>{"Ground Run Forward", "Ground Run Forward Left"}));

    std::vector<std::string> names;
    for (uint64_t t : clips) names.push_back(clip_name_of(t));
    const nlohmann::json j = animator_json(p, names, {}, {}, true);
    CHECK_EQ(j["states"][0]["source"].get<std::string>(), std::string("own"));
    CHECK_EQ(j["states"][1]["source"].get<std::string>(), std::string("game"));
    CHECK_EQ(j["states"][1]["clip"].get<std::string>(), std::string("wgmrun_f"));
    CHECK_EQ(j["states"][3]["source"].get<std::string>(), std::string("guess"));
    CHECK(j["states"][4]["source"].is_null());
    CHECK_EQ(j["transitions"][0]["source"].get<std::string>(), std::string("game"));
    CHECK_EQ(j["standIns"].size(), 3u);
    CHECK_EQ(j["guesses"].size(), 1u);
    CHECK_EQ(j["guesses"][0]["wanted"].get<std::string>(), std::string("cgmkneel"));
    CHECK_EQ(j["guesses"][0]["clip"].get<std::string>(), std::string("ugmkneel"));
    const nlohmann::json r = animator_stance_report({{"stances", {j}}});
    CHECK_EQ(r[0]["game_stand_ins"].get<int>(), 3);
    CHECK_EQ(r[0]["guesses"][0]["states"][0].get<std::string>(), std::string("Ground Kneel"));
}

CM_TEST(animator, without_a_list_every_stand_in_is_a_guess) {
    const AnimatorPlan p = plan_animator(stand_in_machine(0x10), stand_in_clips(), 'c');
    CHECK_EQ(p.states[1].clip, 1);  // the unarmed run, as before
    CHECK(p.states[1].from == ClipFrom::Guess);
    CHECK_EQ(p.transitions[0].clip, 4);
    CHECK(p.transitions[0].clipFrom == ClipFrom::Guess);
    CHECK(p.missing == (std::vector<std::string>{"_wmidle"}));
}

CM_TEST(animator, the_plan_and_its_uses_name_the_same_clips) {
    const std::vector<uint64_t> clips = stand_in_clips();
    for (uint32_t flags : {0u, 0x10u}) {
        AnimatorPlan p = plan_animator(stand_in_machine(flags), clips, 'c', {}, stand_in_list());
        add_stance_extras(p, clips, stand_in_list());
        std::vector<int> exported = p.clips;
        for (int c : research_extra_clips(p)) exported.push_back(c);
        CHECK(research_extra_clips(p) == (flags ? std::vector<int>{} : std::vector<int>{5}));  // the stand-in's loop part
        std::vector<uint64_t> used;
        for (const AnimatorClipUse& u : animator_clip_uses(p, clips)) {
            used.push_back(u.token);
            CHECK_EQ(u.exactStance, u.name == "Ground Idle");
            CHECK(u.from != ClipFrom::None);
        }
        for (int c : exported) CHECK(std::find(used.begin(), used.end(), clips[static_cast<size_t>(c)]) != used.end());
        for (uint64_t t : used)
            CHECK(std::any_of(exported.begin(), exported.end(), [&](int c) { return clips[static_cast<size_t>(c)] == t; }));
    }
}

// One stance alone: the greatsword of the human female swims with the one-handed clips, as in the
// game, and the export holds every clip the plan names, also those of other stances.
CM_TEST(animator, one_real_stance_exports_all_its_stand_ins) {
    const char* path = castlemist::test_ripper::real_dat();
    const char* index = std::getenv("GW2_TEST_INDEX_DB");
    if (!index || !*index) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    if (!castlemist::db::open(std::filesystem::path(index).wstring(), err)) SKIP_NO_DATA(err);
    Gw2Dat dat;
    load_dat_file(dat, path);
    const CharacterAnimator an = plan_character_animator(dat, "HumanFemale", "g", true);
    castlemist::db::close();
    CHECK_EQ(an.error, std::string());
    CHECK(an.ok);
    if (!an.ok) return;
    CHECK(an.json["standInList"].get<size_t>() > 1000);
    std::set<std::string> exported;
    for (const auto& [token, name] : an.clipSelect) exported.insert(name);
    const nlohmann::json& g = an.json["stances"][0];
    size_t game = 0, guess = 0;
    for (const char* list : {"states", "transitions"})
        for (const nlohmann::json& s : g[list]) {
            if (s["clip"].is_null()) continue;
            CHECK(exported.count(s["clip"].get<std::string>()));
            game += s["source"] == "game";
            guess += s["source"] == "guess";
            if (list[0] == 's' && s["name"] == "Water Swim Forward") {
                CHECK_EQ(s["clip"].get<std::string>(), std::string("wwmswim_f"));
                CHECK_EQ(s["source"].get<std::string>(), std::string("game"));
            }
        }
    CHECK(game > 50);
    CHECK(guess > 0);
    std::set<uint64_t> tokens;
    for (const auto& [token, name] : an.clipSelect) tokens.insert(token);
    for (const auto& [token, name] : an.researchClipSelect) tokens.insert(token);
    for (const AnimatorClipUse& u : an.uses) CHECK(tokens.count(u.token));
}

CM_TEST(animator, a_picked_clip_the_model_lacks_brings_the_games_stand_in) {
    const std::vector<uint64_t> clips = stand_in_clips();
    const auto got = stand_ins_for({"cgmrun", "cgmidle", "cam"}, clips, stand_in_list());
    CHECK_EQ(got.size(), 2u);  // the idle is there itself
    CHECK_EQ(got[0].first, tok("cgmrun____f"));
    CHECK(got[0].second == (std::vector<int>{2}));
    CHECK(got[1].second == (std::vector<int>{4, 5}));  // all the parts
    CHECK(stand_ins_for({"cgmrun"}, clips, {}).empty());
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
