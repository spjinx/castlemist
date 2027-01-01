// The short list of poses, and the weapon sets by name (castlemist/ui/char_poses.h, char_editor.h).

#include "test_framework.h"

#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_poses.h"
#include "castlemist/ui/shell_move.h"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace ce = castlemist::ui::char_editor;
using ce::Slot;

namespace {
int clip_of(const std::vector<ce::ReadyPose>& poses, const std::string& label) {
    const auto it = std::find_if(poses.begin(), poses.end(), [&](const ce::ReadyPose& p) { return p.label == label; });
    return it == poses.end() ? -1 : it->clip;
}
} // namespace

CM_TEST(char_poses, only_the_clips_the_race_has) {
    const std::vector<std::string> clips = {"ugewave", "ugmidle", "ggmalert", "wgmalert", "fgmalert", "bwmalert", "wwmalert", "heroic01"};
    const auto bare = ce::ready_poses(clips, std::nullopt, false);
    CHECK_EQ(bare.size(), size_t{3});
    CHECK_EQ(clip_of(bare, "Standing"), 1);
    CHECK_EQ(clip_of(bare, "Fists up"), 4);
    CHECK_EQ(clip_of(bare, "Waving"), 0);
    CHECK_EQ(clip_of(bare, "Hero"), -1);

    CHECK_EQ(clip_of(ce::ready_poses(clips, 6, false), "Weapon ready"), 2);    // a greatsword
    CHECK_EQ(clip_of(ce::ready_poses(clips, 1, false), "Weapon ready"), 3);    // a hammer has none here: one hand
    CHECK_EQ(clip_of(ce::ready_poses(clips, 6, true), "Weapon ready"), 6);
    CHECK(ce::ready_poses({}, 6, false).empty());
}

CM_TEST(char_poses, the_way_of_holding) {
    CHECK(ce::weapon_stance(0, false) == 'w');
    CHECK(ce::weapon_stance(6, false) == 'g');
    CHECK(ce::weapon_stance(12, false) == 's');
    CHECK(ce::weapon_stance(19, false) == 'l');   // a spear on land
    CHECK(ce::weapon_stance(19, true) == 'w');
    CHECK(ce::weapon_stance(-1, false) == 'w');
    CHECK(ce::weapon_stance(99, false) == 'w');
    CHECK_EQ(castlemist::ui::shell::stance_choice('l'), std::string("Spear"));
}

CM_TEST(char_poses, weapon_sets_by_key) {
    for (int set = 0; set < ce::kWeaponSets; ++set)
        for (const Slot s : {Slot::MainHand, Slot::OffHand, Slot::Shield}) {
            const std::string key = ce::weapon_key(set, s);
            CHECK_EQ(key.empty(), ce::is_water_set(set) && s != Slot::MainHand);   // a water weapon takes both hands
            if (key.empty()) continue;
            const auto back = ce::weapon_place(key);
            CHECK(back.has_value());
            if (back) CHECK(back->first == set && back->second == s);
        }
    CHECK(!ce::weapon_place("").has_value());
    CHECK(!ce::weapon_place("Chest").has_value());
    CHECK(!ce::is_water_set(1));
    CHECK(ce::is_water_set(2));
}
