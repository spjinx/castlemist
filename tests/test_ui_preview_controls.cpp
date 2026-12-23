/// @file
/// @brief The Character Ripper preview's view controls (ui/preview_controls.h): which armor is
///        on show, the light's values, and the pose choice. No window, no archive.

#include "test_framework.h"

#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/preview_controls.h"

#include <cmath>
#include <limits>
#include <string>

namespace pv = castlemist::ui::preview;
namespace ch = castlemist::character;

namespace {

ch::CharacterManifest dressed() {
    ch::CharacterManifest m;
    m.name = "Test Character";
    for (const char* slot : {"HelmAquatic", "Helm", "Shoulders", "Coat", "Gloves", "Leggings", "Boots", "Backpack",
                             "WeaponA1", "WeaponA2"}) {
        ch::ManifestPiece p;
        p.slot = slot;
        m.pieces.push_back(p);
    }
    return m;
}

std::string slots(const ch::CharacterManifest& m) {
    std::string s;
    for (const ch::ManifestPiece& p : m.pieces) s += (s.empty() ? "" : " ") + p.slot;
    return s;
}

} // namespace

CM_TEST(preview_controls, armor_goes_off_and_on_by_slot_and_all_at_once) {
    const ch::CharacterManifest m = dressed();
    pv::ArmorToggles t;
    CHECK(t.all_shown());
    CHECK_EQ(slots(pv::without_hidden(m, t)), slots(m));

    t.set_shown(2, false);   // the coat
    CHECK(!t.shown(2) && t.shown(3) && !t.all_shown() && !t.none_shown());
    CHECK_EQ(slots(pv::without_hidden(m, t)),
             std::string("HelmAquatic Helm Shoulders Gloves Leggings Boots Backpack WeaponA1 WeaponA2"));
    t.set_shown(2, true);
    CHECK(t.all_shown());

    t.set_shown(0, false);   // the head: the aquabreather with it
    CHECK_EQ(slots(pv::without_hidden(m, t)), std::string("Shoulders Coat Gloves Leggings Boots Backpack WeaponA1 WeaponA2"));

    t.set_all(false);
    CHECK(t.none_shown());
    CHECK_EQ(slots(pv::without_hidden(m, t)), std::string("WeaponA1 WeaponA2"));   // weapons have their own switch
    CHECK_EQ(m.pieces.size(), size_t(10));                                          // the character's own list is untouched
    t.set_all(true);
    CHECK(t.all_shown());

    t.set_shown(-1, false);
    t.set_shown(99, false);
    CHECK(t.all_shown());
    CHECK(!t.shown(99));
}

// Each View slot takes something off a real manifest: the names are the manifest's own.
CM_TEST(preview_controls, every_armor_slot_is_one_the_manifest_uses) {
    const ch::CharacterManifest m = dressed();
    for (int i = 0; i < static_cast<int>(pv::kArmorSlots.size()); ++i) {
        pv::ArmorToggles t;
        t.set_shown(i, false);
        CHECK(pv::without_hidden(m, t).pieces.size() < m.pieces.size());
        CHECK(std::string(pv::armor_label(i)) != "");
        // Game 1:1 has a place for it too.
        CHECK(castlemist::ui::char_editor::slot_for_manifest(pv::kArmorSlots[static_cast<size_t>(i)]).has_value());
    }
    CHECK_FALSE(castlemist::ui::char_editor::slot_for_manifest("HelmAquatic").has_value());
    CHECK_FALSE(castlemist::ui::char_editor::slot_for_manifest("WeaponB1").has_value());
}

CM_TEST(preview_controls, the_light_keeps_to_its_range_and_resets) {
    pv::Light l;
    CHECK(l.is_default());
    pv::set_turn(l, 500.0f);
    CHECK_EQ(l.turn, 180.0f);
    CHECK(l.follow);           // a turned light goes with the camera
    pv::set_height(l, -3.0f);
    CHECK_EQ(l.height, 0.0f);
    l.brightness = 9.0f;
    l.ambient = std::numeric_limits<float>::quiet_NaN();
    l.clamp();
    CHECK_EQ(l.brightness, 4.0f);
    CHECK_EQ(l.ambient, pv::Light{}.ambient);
    CHECK(!l.is_default());
    l.reset();
    CHECK(l.is_default() && !l.follow);
}

CM_TEST(preview_controls, frames_and_times_agree) {
    CHECK_EQ(pv::frame_count(1.0f), 31);   // both ends
    CHECK_EQ(pv::frame_count(0.0f), 1);
    CHECK_EQ(pv::frame_at(pv::frame_time(17, 2.0f), 2.0f), 17);
    CHECK_EQ(pv::frame_time(9999, 1.0f), 1.0f);
    CHECK_EQ(pv::frame_time(-4, 1.0f), 0.0f);
    CHECK_EQ(pv::frame_at(std::nanf(""), 1.0f), 0);
}

CM_TEST(preview_controls, the_pose_is_bind_a_playing_clip_or_a_held_frame) {
    using Kind = pv::Pose::Kind;
    CHECK(pv::bind_pose().kind == Kind::Bind);
    CHECK(pv::play(-1).kind == Kind::Bind);
    const pv::Pose p = pv::play(3);
    CHECK(p.kind == Kind::Playing && p.clip == 3 && p.time == 0.0f);
    const pv::Pose held = pv::pause(p, 0.5f);
    CHECK(held.kind == Kind::Paused && held.clip == 3 && held.time == 0.5f);
    CHECK(pv::pause(pv::bind_pose(), 0.5f).kind == Kind::Bind);
    const pv::Pose frame = pv::pause_on_frame(p, 15, 2.0f);
    CHECK(frame.kind == Kind::Paused && std::fabs(frame.time - 0.5f) < 1e-5f);
    CHECK(pv::pause_on_frame(pv::bind_pose(), 15, 2.0f).kind == Kind::Bind);
}

CM_TEST(preview_controls, the_idle_is_the_unarmed_stand_first) {
    CHECK_EQ(pv::idle_clip({}), -1);
    CHECK_EQ(pv::idle_clip({"walk", "run"}), -1);
    CHECK_EQ(pv::idle_clip({"walk", "swordidle", "UGMIdle02", "ugmidle"}), 3);
    CHECK_EQ(pv::idle_clip({"walk", "swordidle", "idle"}), 2);
}
