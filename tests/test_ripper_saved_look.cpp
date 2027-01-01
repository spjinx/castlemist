/// @file
/// @brief The game's 45 look numbers as the ripper's options and back (ripper/saved_look.h), on a
///        small made-up race; the real races' ready-made looks are in test_armor_stand_figure.cpp.

#include "test_framework.h"

#include "castlemist/ripper/look.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/saved_look.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>
#include <vector>

namespace rp = castlemist::ripper;
namespace lk = castlemist::look;
namespace lb = castlemist::look::look_byte;
namespace cp = castlemist::composite;
namespace cmap = castlemist::cmap;
namespace face = castlemist::face;

namespace {

struct Made {
    cp::CompositeRace race;
    face::SliderSet sliders;
    cmap::Palette palette, other;
    rp::LookLists lists;

    explicit Made(const std::string& name = "HumanMale") {
        race.name = name;
        race.faces = {11, 12, 13};
        race.hair_styles = {21, 22, 23, 24};
        race.ears = {31, 32};
        race.beards = {41, 42};
        race.skin_patterns.resize(3);
        race.skin_styles.resize(2);
        race.body_bone_scale_files = {"thin", "wide"};
        sliders.race = name;
        sliders.bodies = {{"wide", 7, 1}, {"thin", 9, 0}};
        face::Slider s;
        s.name = "Nose";
        s.option = 10;   // any slider of the game's
        sliders.sliders.push_back(s);
        for (int i = 0; i < 6; ++i) {
            const float l = 0.4f + 0.2f * static_cast<float>(i);
            palette.colors.push_back({static_cast<uint32_t>(i + 1), {{0, 1, 0, 1, l}}});
            other.colors.push_back({static_cast<uint32_t>(i + 50), {{5, 1, 0, 0.5f, l}}});
        }
        palette.colors[4] = palette.colors[1];   // the game's skin palettes hold a colour twice
        lists.race = &race;
        lists.sliders = &sliders;
        lists.palette = [this](uint32_t uid) { return uid == 51 || uid == 52 ? &other : &palette; };
    }
    Made(const Made&) = delete;
};

lk::SavedLook look_of(uint8_t race, uint8_t sex) {
    lk::SavedLook s;
    for (size_t i = 0; i < s.bytes.size(); ++i) s.bytes[i] = static_cast<uint8_t>(200 + i);   // past every list's end
    s.bytes[lb::kRace] = race;
    s.bytes[lb::kSex] = sex;
    s.bytes[lb::kBody] = 7;
    s.bytes[lb::kSkinColor] = 4;
    s.bytes[lb::kHeight] = 15;
    return s;
}

} // namespace

CM_TEST(ripper_saved_look, numbers_become_choices) {
    Made m;
    lk::SavedLook s = look_of(2, 0);
    s.bytes[lb::kFace] = 4;      // 4 of 3: the second
    s.bytes[lb::kHair] = 3;
    s.bytes[lb::kBeard] = 0;
    s.bytes[lb::kPattern] = 2;
    s.bytes[lb::kHairColor2] = 3;
    s.bytes[static_cast<size_t>(lk::look_byte_of_option(10))] = 51;
    rp::AssemblyOptions o;
    std::vector<std::string> left;
    rp::apply_saved_look(o, s, m.lists, &left);
    CHECK_EQ(o.face, 1);
    CHECK_EQ(o.hair, 3);
    CHECK_EQ(o.beard, -1);
    CHECK_EQ(o.pattern, 1);
    CHECK_EQ(o.physique, 1);
    CHECK_EQ(o.skin_style, 1);
    CHECK(o.skin_tint && o.skin_tint->lightness == m.palette.colors[4].materials[0].lightness);
    CHECK(o.hair_tint2 && o.hair_tint2->brightness == 5);
    CHECK(std::fabs(o.face_sliders.at("Nose") - 0.2f) < 1e-4f);
    CHECK(left == std::vector<std::string>{"the height"});
    s.bytes[lb::kHairColor2] = 200;   // past the palette: not coloured, unlike the others
    rp::apply_saved_look(o, s, m.lists);
    CHECK(!o.hair_tint2);
}

CM_TEST(ripper_saved_look, an_npcs_body_is_close_to_the_one_before_and_goes_with_a_code) {
    Made m;
    const lk::SavedLook s = look_of(2, 0);
    rp::AssemblyOptions o;
    rp::apply_saved_look(o, s, m.lists);
    o.physique = -1, o.npc_build = 7;
    std::vector<std::string> close;
    CHECK(rp::saved_look_of(o, m.lists, s, &close) == s);
    CHECK(close == std::vector<std::string>{"the body type"});
    rp::apply_saved_look(o, s, m.lists);
    CHECK(o.npc_build == -1 && o.physique == 1);
}

CM_TEST(ripper_saved_look, a_body_type_brings_its_skin) {
    Made m;
    CHECK_EQ(rp::skin_style_of(&m.sliders, m.race, 1, -1), 1);   // "wide", which has the second skin
    CHECK_EQ(rp::skin_style_of(&m.sliders, m.race, 0, -1), 0);
    CHECK_EQ(rp::skin_style_of(&m.sliders, m.race, -1, -1), 0);
    CHECK_EQ(rp::skin_style_of(&m.sliders, m.race, 7, -1), 0);   // no such type
    CHECK_EQ(rp::skin_style_of(nullptr, m.race, 1, -1), 0);
    CHECK_EQ(rp::skin_style_of(&m.sliders, m.race, 1, 0), 0);    // the one asked for
    m.sliders.bodies.push_back({"thin", 3, 1});                   // the same size again, with the other skin
    CHECK_EQ(rp::skin_style_of(&m.sliders, m.race, 0, -1), 0);

    // Back into a saved look: a type picked by its size alone is that type, not "close to".
    const lk::SavedLook s = look_of(2, 0);
    rp::AssemblyOptions o;
    rp::apply_saved_look(o, s, m.lists);
    for (const auto& [physique, style, number] : {std::tuple(0, -1, 9), std::tuple(0, 1, 3), std::tuple(1, -1, 7)}) {
        o.physique = physique;
        o.skin_style = style;
        std::vector<std::string> close_to;
        CHECK_EQ(rp::saved_look_of(o, m.lists, s, &close_to).bytes[lb::kBody], number);
        CHECK(close_to.empty());
    }
}

CM_TEST(ripper_saved_look, an_untouched_look_keeps_every_number) {
    for (const auto& [name, race, sex] : {std::tuple("HumanMale", 2, 0), std::tuple("NornFemale", 3, 1), std::tuple("SylvariFemale", 4, 1)}) {
        Made m(name);
        for (int beard : {0, 1, 255}) {
            lk::SavedLook s = look_of(static_cast<uint8_t>(race), static_cast<uint8_t>(sex));
            s.bytes[lb::kBeard] = static_cast<uint8_t>(beard);
            rp::AssemblyOptions o;
            rp::apply_saved_look(o, s, m.lists);
            std::vector<std::string> close_to;
            CHECK(rp::saved_look_of(o, m.lists, s, &close_to) == s);
            CHECK(close_to.empty());
        }
    }
}

CM_TEST(ripper_saved_look, a_change_moves_its_number_alone) {
    Made m;
    const lk::SavedLook s = look_of(2, 0);
    rp::AssemblyOptions o;
    rp::apply_saved_look(o, s, m.lists);
    const auto changed = [&](const rp::AssemblyOptions& to) {
        const lk::SavedLook now = rp::saved_look_of(to, m.lists, s);
        std::vector<size_t> at;
        for (size_t i = 0; i < s.bytes.size(); ++i)
            if (now.bytes[i] != s.bytes[i]) at.push_back(i);
        rp::AssemblyOptions again;
        rp::apply_saved_look(again, now, m.lists);
        CHECK_EQ(again.face, to.face);
        CHECK_EQ(again.beard, to.beard);
        CHECK_EQ(again.physique, to.physique);
        return at;
    };
    rp::AssemblyOptions t = o;
    t.face = (o.face + 1) % 3;
    CHECK(changed(t) == std::vector<size_t>{lb::kFace});
    t.face_variant = 0;   // the last face's variant goes with it
    CHECK(changed(t) == (std::vector<size_t>{lb::kFace, lb::kFaceVariant}));
    t = o;
    t.beard = -1;
    CHECK(changed(t) == std::vector<size_t>{lb::kBeard});
    t = o;
    t.physique = 0, t.skin_style = 0;
    CHECK(changed(t) == std::vector<size_t>{lb::kBody});
    t = o;
    t.face_sliders["Nose"] = 1.0f;
    CHECK(changed(t) == std::vector<size_t>{static_cast<size_t>(lk::look_byte_of_option(10))});
    t = o;
    t.skin_tint = rp::to_dye_shift(m.palette.colors[2].materials[0]);
    CHECK(changed(t) == std::vector<size_t>{lb::kSkinColor});
}

CM_TEST(ripper_saved_look, a_colour_the_palette_has_not_goes_to_the_nearest) {
    Made m;
    const lk::SavedLook s = look_of(2, 0);
    rp::AssemblyOptions o;
    rp::apply_saved_look(o, s, m.lists);
    o.skin_tint = castlemist::character::DyeShift{0, 1, 0, 1, 0.62f};
    std::vector<std::string> close_to;
    const lk::SavedLook now = rp::saved_look_of(o, m.lists, s, &close_to);
    CHECK_EQ(int(now.bytes[lb::kSkinColor]), 1);
    CHECK(close_to == std::vector<std::string>{"the skin color"});
}

CM_TEST(ripper_saved_look, a_sylvari_glows) {
    Made m("SylvariMale");
    lk::SavedLook s = look_of(4, 0);
    s.bytes[lb::kBeard] = 255;
    s.bytes[lb::kGlowColor] = 2;
    s.bytes[lb::kHairColor2] = 3;
    rp::AssemblyOptions o;
    rp::apply_saved_look(o, s, m.lists);
    CHECK_EQ(o.beard, -1);   // the number is the glow's
    CHECK(o.glow_rgb.has_value());
    CHECK(std::fabs(o.glow_intensity - 2.0f) < 1e-5f);
    CHECK(o.hair_tint && o.hair_tint->lightness == m.palette.colors[3].materials[0].lightness);
    o.glow_intensity = 1.0f;
    lk::SavedLook now = rp::saved_look_of(o, m.lists, s);
    CHECK_EQ(int(now.bytes[lb::kBeard]), 128);
    CHECK_EQ(int(now.bytes[lb::kGlowColor]), 2);
    o.glow_rgb.reset();
    now = rp::saved_look_of(o, m.lists, s);
    CHECK_EQ(int(now.bytes[lb::kBeard]), 0);
}

CM_TEST(ripper_saved_look, says_what_it_cannot_show) {
    Made m;
    rp::LookLists bare;
    bare.race = &m.race;
    bare.palette = [](uint32_t) -> const cmap::Palette* { return nullptr; };   // no content map
    rp::AssemblyOptions o;
    std::vector<std::string> left;
    rp::apply_saved_look(o, look_of(2, 0), bare, &left);
    for (const char* what : {"the skin color", "the eye color", "the hair color", "the body type", "the face sliders", "the height"})
        CHECK(std::find(left.begin(), left.end(), what) != left.end());
    CHECK(!o.skin_tint);
    // A race with empty lists, and none at all: nothing to divide by.
    cp::CompositeRace empty;
    empty.name = "CharrMale";
    bare.race = &empty;
    rp::apply_saved_look(o, look_of(1, 0), bare, &left);
    CHECK_EQ(o.face, 0);
    bare.race = nullptr;
    rp::apply_saved_look(o, look_of(1, 0), bare, &left);
    CHECK(rp::saved_look_of(o, bare, look_of(1, 0)) == look_of(1, 0));
}

CM_TEST(ripper_saved_look, a_plain_look_is_of_the_race) {
    Made m("NornFemale");
    const lk::SavedLook s = rp::a_saved_look(m.lists);
    CHECK_EQ(s.race_key(), std::string("NornFemale"));
    m.sliders.looks.push_back(look_of(3, 1).bytes);
    CHECK(rp::a_saved_look(m.lists) == look_of(3, 1));
}
