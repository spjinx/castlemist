/// @file
/// @brief Tests for the versions of a weapon in one model file (item_versions.h) and which one shows (carried_item.h).

#include "test_framework.h"

#include "castlemist/extract/carried_item.h"
#include "castlemist/extract/item_versions.h"
#include "castlemist/native/gw2model.hpp"

#include <string>
#include <vector>

using castlemist::Carry;
using castlemist::extract::ClipVisTracks;
using castlemist::extract::item_versions;

namespace {

// A bone's name as the files keep it: 5 bits a letter.
uint64_t bone(const std::string& name) {
    uint64_t t = 0;
    for (size_t i = 0; i < name.size() && i < 12; ++i) t |= static_cast<uint64_t>(name[i] - 'a' + 1) << (5 * i);
    return t;
}

struct Weapon {
    std::vector<std::string> names;
    std::vector<ClipVisTracks> clips;
    std::vector<uint64_t> bones;

    // A clip that shows the parts on these bones and no other.
    Weapon& clip(const std::string& name, const std::vector<std::string>& shows) {
        ClipVisTracks t;
        for (const uint64_t b : bones) {
            bool on = b == 0;
            for (const std::string& s : shows) on = on || bone(s) == b;
            if (!on) t.push_back({b, {0.0f}});
        }
        names.push_back(name);
        clips.push_back(std::move(t));
        return *this;
    }
    std::string list() const {
        std::string out;
        for (const auto& v : item_versions(clips, names, bones)) out += (out.empty() ? "" : ", ") + v.name + "=" + v.letter;
        return out;
    }
    std::string look(Carry carry, char version) const {
        const int at = castlemist::carried_look_clip(clips, [&](size_t i) { return std::string_view(names[i]); }, carry, bones, version);
        return at < 0 ? "" : names[static_cast<size_t>(at)];
    }
    std::string pose(Carry carry, char version) const {
        const int at = castlemist::carried_clip(clips, [&](size_t i) { return std::string_view(names[i]); }, carry, bones, version);
        return at < 0 ? "" : names[static_cast<size_t>(at)];
    }
};

Weapon with(std::vector<std::string> bones) {
    Weapon w;
    for (const std::string& b : bones) w.bones.push_back(bone(b));
    return w;
}

} // namespace

CM_TEST(item_versions, four_colors_with_the_plain_one_first) {
    Weapon w = with({"swordred", "swordgreen", "swordblue", "swordbase", ""});
    w.clip("zeropose", {"swordbase"}).clip("DrawnA", {"swordred"}).clip("DrawnB", {"swordgreen"}).clip("DrawnC", {"swordblue"});
    w.clip("DrawnD", {"swordbase"}).clip("StowedA", {"swordred"}).clip("StowedD", {"swordbase"});
    CHECK_EQ(w.list(), std::string("Plain=d, Red=a, Green=b, Blue=c"));
    CHECK_EQ(w.pose(Carry::InHand, 0), std::string("DrawnD"));
    CHECK_EQ(w.pose(Carry::InHand, 'b'), std::string("DrawnB"));
    CHECK_EQ(w.pose(Carry::InHand, 'x'), std::string("DrawnD"));   // a letter the file does not have
    CHECK_EQ(w.look(Carry::PutAway, 'a'), std::string("StowedA"));
    CHECK_EQ(w.look(Carry::PutAway, 'b'), std::string("DrawnB"));  // no clip for it put away: its parts all the same
}

CM_TEST(item_versions, a_name_can_be_cut_off_or_missing) {
    // A bone's name has at most 12 letters.
    Weapon cut = with({"greatswordre", "greatswordgr", "greatswordbl"});
    cut.clip("drawna08", {"greatswordre"}).clip("drawnb08", {"greatswordgr"}).clip("drawnc08", {"greatswordbl"});
    CHECK_EQ(cut.list(), std::string("Red=a, Green=b, Blue=c"));
    // Only the night has a word: the other is the day.
    Weapon day = with({"hammer", "nighthammer"});
    day.clip("DrawnA", {"hammer"}).clip("DrawnB", {"nighthammer"});
    CHECK_EQ(day.list(), std::string("Day=a, Night=b"));
    // No word, one word for two, or a color beside a time: numbers.
    Weapon none = with({"bladeone", "bladetwo"});
    none.clip("DrawnA", {"bladeone"}).clip("DrawnB", {"bladetwo"});
    CHECK_EQ(none.list(), std::string("Version 1=a, Version 2=b"));
    Weapon twice = with({"redone", "redtwo"});
    twice.clip("DrawnA", {"redone"}).clip("DrawnB", {"redtwo"});
    CHECK_EQ(twice.list(), std::string("Version 1=a, Version 2=b"));
    Weapon mixed = with({"axered", "axenight"});
    mixed.clip("DrawnA", {"axered"}).clip("DrawnB", {"axenight"});
    CHECK_EQ(mixed.list(), std::string("Version 1=a, Version 2=b"));
}

CM_TEST(item_versions, one_look_is_no_choice) {
    Weapon w = with({"sheath", "blade"});
    CHECK_EQ(w.list(), std::string());
    w.clip("zeropose", {"sheath", "blade"}).clip("DrawnA", {"blade"}).clip("StowedA", {"sheath", "blade"});
    CHECK_EQ(w.list(), std::string());   // one letter
    w.clip("DrawnB", {"blade"});
    CHECK_EQ(w.list(), std::string());   // two that show the same
    w.clip("DrawnC", {});
    CHECK_EQ(w.list(), std::string());   // one that shows nothing
    w.clip("DrawnD", {"sheath"});
    CHECK_EQ(w.list(), std::string("Version 1=a, Version 2=d"));
    // Put away only.
    Weapon back = with({"packred", "packblue"});
    back.clip("stoweda04", {"packblue"}).clip("stoweda08", {"packred"}).clip("stowedb08", {"packblue"});
    CHECK_EQ(back.list(), std::string("Red=a, Blue=b"));
}
