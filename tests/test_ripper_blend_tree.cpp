/// @file
/// @brief Tests for the proposed blend tree (castlemist/ripper/blend_tree.h): what each
///        kind of clip name is grouped as, and that no clip is lost or listed twice.

#include "test_framework.h"

#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ripper/blend_tree.h"

#include <functional>
#include <string>
#include <vector>

using namespace castlemist::ripper;

namespace {

/// A clip by its padded name ("ugmrun    f") and part number.
BlendClip clip(const std::string& name, unsigned part = 0, float speed = 0) {
    BlendClip c;
    c.token = castlemist::model::tokenizeBoneName(name.c_str()) & 0x0FFFFFFFFFFFFFFFull;
    c.token |= uint64_t(part) << 60;
    c.name = castlemist::model::labelName64(c.token);
    c.seconds = 1;
    c.speed = speed;
    return c;
}
BlendClip plain(const std::string& name) {
    BlendClip c;
    c.name = name;
    return c;
}

std::string joined(const std::vector<std::string>& path) {
    std::string s;
    for (const std::string& p : path) s += (s.empty() ? "" : " > ") + p;
    return s;
}
const BlendNode* leaf(const BlendNode& n, int at) {
    if (n.clip == at) return &n;
    for (const BlendNode& c : n.children)
        if (const BlendNode* f = leaf(c, at)) return f;
    return nullptr;
}
std::vector<int> seen(const BlendNode& root, size_t clips) {
    std::vector<int> n(clips, 0);
    const std::function<void(const BlendNode&)> walk = [&](const BlendNode& at) {
        if (at.clip >= 0) ++n.at(static_cast<size_t>(at.clip));
        for (const BlendNode& c : at.children) walk(c);
    };
    walk(root);
    return n;
}

} // namespace

CM_TEST(ripper_blend_tree, a_clip_goes_where_the_games_states_put_it) {
    struct Want {
        const char* name;
        const char* path;   // under "Unarmed"
        const char* part;
    };
    const Want wants[] = {
        {"ugmidle", "Standing", "Idle"},
        {"ugmalert", "Standing", "Ready"},
        {"ugtalrtidle", "Standing", "Ready to idle"},
        {"ugmrun    f", "Moving > Run", "Forward"},
        {"ugmwalk   b", "Moving > Walk", "Backward"},
        {"ugmsprint f", "Moving > Sprint", "Forward"},
        {"ugmlimp   f", "Moving > Limp", "Forward"},
        {"ugmrunb   f", "Moving > Run", "Forward, version b"},
        {"ugmturn   l", "Turning on the spot", "Left"},
        {"ugtidlerunf", "Start moving", "Run forward, from idle"},
        {"ugtrunfidl", "Stop moving", "Run forward to idle"},
        {"ugtrunlrunr", "Change direction or speed", "Run left to run right"},
        {"uatgidljmp", "Jump and fall > Get ready to jump", "From idle"},
        {"uatgrunjmpf", "Jump and fall > Get ready to jump", "From a run, forward"},
        {"uamjump   f", "Jump and fall > Jump", "Forward"},
        {"uamfall", "Jump and fall > Fall", "Straight"},
        {"uamland    s", "Jump and fall > Land", "Soft"},
        {"uamland   fs", "Jump and fall > Land", "Soft, forward"},
        {"uamland   f", "Jump and fall > Land", "Hard, forward"},
        {"uamland    l", "Jump and fall > Land", "Splat"},
        {"uamgfall  l", "Glide", "Glide, left"},
        {"ugmevade  b", "Dodge and slide", "Evade, backward"},
        {"ugmdash   f", "Dodge and slide", "Dash, forward"},
        {"umtdown", "Down and death", "Go down"},
        {"ugmdraw", "Draw and put away", "Draw"},
        {"uwmswim   f", "In water > Moving > Swim", "Forward"},
        {"uwtidleswmb", "In water > Start moving", "Swim backward, from idle"},
        {"uwtswmsswmf", "In water > Change direction or speed", "Swim at the surface to swim forward"},
        {"uwtdrown", "Down and death", "Drown"},
        {"ummrun    f", "On a mount > Moving > Run", "Forward"},
        {"ummjumpb  f", "On a mount > Jump and fall > Jump", "Forward, version b"},
        {"umtidlerunf", "On a mount > Start moving", "Run forward, from idle"},
        {"ughhit     l", "Hits", "Large hit"},
        {"ughpush   b", "Hits", "Knocked back, backward"},
        {"ughgetup  f", "Hits", "Get up, forward"},
        {"ugddeath", "Down and death", "Death"},
        {"udmalert", "Down and death", "Downed, ready"},
        {"ugaslash", "Attacks", ""},
        {"ugesit", "Emotes", "Sit"},
        {"ugihammer", "Pick up and use", ""},
        {"ugmunlurk f", "More moves", ""},
        {"ugmwalkslo", "More moves", ""},
        // The ways between forward, backward, left and right.
        {"uwmswim   q", "In water > Moving > Swim", "Forward left"},
        {"uwmswim   e", "In water > Moving > Swim", "Forward right"},
        {"uwmswim   z", "In water > Moving > Swim", "Backward left"},
        {"uwmswim   c", "In water > Moving > Swim", "Backward right"},
        {"uwmswim   s", "In water > Moving > Swim", "At the surface"},
        // On land only beside the four straight ways; else the letter is a version.
        {"ugmrun    b", "Moving > Run", "Backward"},
        {"ugmrun    l", "Moving > Run", "Left"},
        {"ugmrun    r", "Moving > Run", "Right"},
        {"ugmrun    e", "Moving > Run", "Forward right"},
        {"ugmsprint e", "Moving > Sprint", "version e"},
        {"ugmevade  br", "Dodge and slide", "Evade, backward right"},
        // Versions of the clips at rest, and a letter that stands apart.
        {"ummidleb", "On a mount > Standing", "Idle, version b"},
        {"ummidlelong", "On a mount > Standing", "Idle, long"},
        {"ummfidgetj", "On a mount > Standing", "Fidget, version j"},
        {"ugmfidget c", "Standing", "Fidget, version c"},
        {"uwmidle   s", "In water > Standing", "Idle, at the surface"},
        {"ummdash b", "On a mount > Dodge and slide", "Dash, version b"},
        {"ummwalk f", "On a mount > Moving > Walk", "Forward"},
        {"ummturn l", "On a mount > Turning on the spot", "Left"},
        {"ummunmount c", "On a mount > More moves", ""},
        // The r of "run" is not a way to go.
        {"ugtrunrun fx", "Change direction or speed", "Run to run forward, version x"},
        {"ugtrunlimp", "Change direction or speed", "Run to limp"},
        {"ugtrunrrunl", "Change direction or speed", "Run right to run left"},
        {"umtsprintrun", "On a mount > Change direction or speed", "Sprint to run"},
    };
    std::vector<BlendClip> clips = {clip("wgmidle")};  // a second stance, so that the stances show
    for (const Want& w : wants) clips.push_back(clip(w.name));
    const BlendNode tree = propose_blend_tree(clips);
    for (size_t i = 0; i < std::size(wants); ++i) {
        const int at = static_cast<int>(i) + 1;
        CHECK_EQ(joined(blend_path(tree, at)), std::string("Unarmed > ") + wants[i].path);
        const BlendNode* n = leaf(tree, at);
        CHECK(n != nullptr);
        if (n) CHECK_EQ(n->part, std::string(wants[i].part));
        if (n) CHECK_EQ(n->name, clips[static_cast<size_t>(at)].name);
    }
}

CM_TEST(ripper_blend_tree, every_known_stance_has_water_and_air) {
    const std::vector<BlendClip> clips = {clip("ugmidle"), clip("cgmidle"), clip("agmidle"), clip("sgmidle"),  // c, a and s stand
                                          clip("cwmidle"), clip("cwmswim   f"), clip("pwmalert"), clip("pwaslash"), clip("qamfall   f"),
                                          clip("qatgidljmp"), clip("cwmswimfstf"),
                                          clip("awalk"), clip("swarm"), clip("swing"), clip("damage"), clip("campfire"), clip("jaminto")};
    const BlendNode tree = propose_blend_tree(clips);
    const char* paths[] = {"Stance c > In water > Standing", "Stance c > In water > Moving > Swim", "Stance p > In water > Standing",
                           "Stance p > In water > Attacks", "Stance q > Jump and fall > Fall", "Stance q > Jump and fall > Get ready to jump",
                           "Stance c > In water > More moves"};
    for (size_t i = 0; i < std::size(paths); ++i) CHECK_EQ(joined(blend_path(tree, static_cast<int>(i) + 4)), std::string(paths[i]));
    for (int i = 11; i < static_cast<int>(clips.size()); ++i) CHECK_EQ(joined(blend_path(tree, i)), std::string("Other"));
}

CM_TEST(ripper_blend_tree, words_that_only_look_like_codes_stay_plain) {
    // "damage" is not stance d in the air, "gathering" not the step of something.
    const std::vector<BlendClip> clips = {clip("ugmidle"), clip("dgmidle"),  clip("ggmidle"),   clip("agmidle"),     clip("cgmidle"),
                                          clip("damage"),  clip("campfire"), clip("gathering"), clip("awalk"),       clip("chaira"),
                                          clip("eatnoodles"), clip("igathing"), clip("zeropose"), plain("Swoop"), clip("umbrella")};
    const BlendNode tree = propose_blend_tree(clips);
    for (int i = 5; i < static_cast<int>(clips.size()); ++i) CHECK_EQ(joined(blend_path(tree, i)), std::string("Other"));
    CHECK_EQ(tree.children.back().name, std::string("Other"));
    CHECK_EQ(leaf(tree, 13)->name, std::string("Swoop"));
}

CM_TEST(ripper_blend_tree, gaits_go_by_speed_and_directions_in_order) {
    const std::vector<BlendClip> clips = {clip("ugmsprint f"), clip("ugmrun    r"), clip("ugmrun    l"), clip("ugmrun    f"),
                                          clip("ugmwalk   b"), clip("ugmwalk   f")};
    const BlendNode tree = propose_blend_tree(clips);
    // One stance: its groups are at the top.
    CHECK_EQ(tree.children.size(), size_t(1));
    const BlendNode& moving = tree.children.front();
    CHECK_EQ(moving.name, std::string("Moving"));
    CHECK_EQ(moving.rule, std::string("by speed"));
    CHECK_EQ(moving.children.size(), size_t(3));
    if (moving.children.size() != 3) return;
    CHECK_EQ(moving.children[0].name, std::string("Walk"));
    CHECK_EQ(moving.children[1].name, std::string("Run"));
    CHECK_EQ(moving.children[2].name, std::string("Sprint"));
    CHECK_EQ(moving.children[1].rule, std::string("by direction"));
    CHECK(moving.children[1].children.size() == 3 && moving.children[1].children[0].clip == 3 && moving.children[1].children[1].clip == 2 &&
          moving.children[1].children[2].clip == 1);
}

CM_TEST(ripper_blend_tree, start_loop_and_end_make_a_branch) {
    const std::vector<BlendClip> clips = {clip("uamfall   f", 8), clip("uamfall   f"), clip("uamfall   f", 4),  // a branch
                                          clip("ugaleap", 12), clip("ugaleap", 4), clip("ugaleap", 8),
                                          clip("ugaswipe"), clip("ugaswipe", 1),                                 // versions: no branch
                                          clip("ugaclaw", 8),                                                    // a loop alone
                                          plain("castStart"), plain("castLoop"), plain("Swoop"), plain("onlyEnd")};
    const BlendNode tree = propose_blend_tree(clips);
    CHECK_EQ(joined(blend_path(tree, 0)), std::string("Jump and fall > Fall > uamfall   f"));
    CHECK_EQ(leaf(tree, 0)->part, std::string("Loop"));
    CHECK_EQ(leaf(tree, 1)->part, std::string("Whole"));
    CHECK_EQ(leaf(tree, 2)->part, std::string("Start"));
    CHECK_EQ(joined(blend_path(tree, 3)), std::string("Attacks > ugaleap"));
    CHECK_EQ(leaf(tree, 3)->part, std::string("End"));
    CHECK_EQ(joined(blend_path(tree, 7)), std::string("Attacks"));
    CHECK_EQ(leaf(tree, 7)->part, std::string("Version 1"));
    CHECK_EQ(joined(blend_path(tree, 8)), std::string("Attacks"));
    CHECK_EQ(leaf(tree, 8)->part, std::string("Loop"));
    CHECK_EQ(joined(blend_path(tree, 9)), std::string("Other > cast"));
    CHECK_EQ(leaf(tree, 10)->name, std::string("castLoop"));
    CHECK_EQ(leaf(tree, 10)->part, std::string("Loop"));
    CHECK_EQ(joined(blend_path(tree, 12)), std::string("Other"));
}

CM_TEST(ripper_blend_tree, every_clip_is_there_exactly_once) {
    // Every shape a name can have around the known words, twins included.
    std::vector<BlendClip> clips;
    for (const char* head : {"ugm", "wgm", "ugt", "uwt", "uwm", "uam", "uat", "umm", "umt", "udt", "zgm", "ugz", "abc"})
        for (const char* word : {"", "idle", "run", "runfidl", "idlerun", "land", "fall", "jump", "gland", "sswmf", "turn", "zzzzzzzzz"})
            for (const char* tail : {"", " ", "f", "  s", "     l"})
                for (unsigned part : {0u, 4u, 8u, 9u, 12u}) clips.push_back(clip((std::string(head) + word + tail).substr(0, 12), part));
    clips.push_back(clips.front());
    clips.push_back({});
    clips.push_back(plain(""));
    clips.push_back(plain("Loop"));
    const BlendNode tree = propose_blend_tree(clips);
    size_t wrong = 0;
    for (int n : seen(tree, clips.size())) wrong += n != 1;
    CHECK_EQ(wrong, size_t(0));
    CHECK(propose_blend_tree({}).children.empty());
    CHECK(blend_path(tree, static_cast<int>(clips.size())).empty());
    CHECK(blend_path(tree, -1).empty());
}

CM_TEST(ripper_blend_tree, stances_are_named_as_the_unity_export_names_them) {
    std::string cs;
    {
        FILE* f = std::fopen(CM_TEST_DATA_DIR "/../../tools/unity/CastlemistAvatar/Editor/GW2Animator.cs", "rb");
        CHECK(f != nullptr);
        if (!f) return;
        char b[4096];
        for (size_t n; (n = std::fread(b, 1, sizeof b, f)) > 0;) cs.append(b, n);
        std::fclose(f);
    }
    for (char s : {'u', 'w', 'g', 'h', 's'})
        CHECK(cs.find(std::string("case \"") + s + "\": return \"" + stance_label(s) + "\";") != std::string::npos);
    CHECK_EQ(stance_label('q'), std::string("Stance q"));
}

// What the clip list shows of a name is the tree's own reading of it.
CM_TEST(ripper_blend_tree, tags_say_the_trees_group_and_the_direction) {
    const std::vector<BlendClip> clips = {clip("ugmrun    f"), clip("wgmrun    b"), clip("ugmturn   l"), clip("ugmwalk   r"), clip("ugmidle"),
                                          plain("chaira")};
    const std::vector<BlendTag> tags = blend_tags(clips);
    CHECK_EQ(tags.size(), clips.size());
    if (tags.size() != clips.size()) return;
    const char* directions[] = {"Forward", "Backward", "Left", "Right", "", ""};
    for (size_t i = 0; i < tags.size(); ++i) CHECK_EQ(tags[i].direction, std::string(directions[i]));
    // The groups and their order are the tree's.
    const BlendNode tree = propose_blend_tree(clips);
    CHECK_EQ(tree.children.size(), size_t(3));
    CHECK_EQ(tags[0].stance, tree.children[0].name);
    CHECK_EQ(tags[1].stance, tree.children[1].name);
    CHECK_EQ(tags[5].stance, std::string(kBlendOther));
    CHECK(tags[0].order < tags[1].order && tags[1].order < tags[5].order);
    CHECK(blend_tags({}).empty());
}
