/// @file
/// @brief The closet of Character Creation (castlemist/ui/char_closet.h) without game data: a look taken from a
///        character and put on again, its name, the search, what differs, and two cameras that go together.
///        On the real archive: test_ui_char_editor_dat.cpp.

#include "test_framework.h"

#include "castlemist/format/composite.h"
#include "castlemist/ui/char_closet.h"
#include "castlemist/ui/character_view.h"

#include <string>
#include <vector>

namespace cc = castlemist::character;
namespace ce = castlemist::ui::char_editor;
using castlemist::composite::Composite;
using castlemist::composite::CompositeRace;
using castlemist::ui::CharacterView;
using cc::ClosetLook;

namespace {

Composite two_races() {
    Composite c;
    CompositeRace human;
    human.name = "HumanMale";
    human.faces = {100, 101, 102};
    human.hair_styles = {200, 201, 202};
    human.ears = {300};
    human.beards = {400, 401};
    human.skin_styles.resize(3);
    human.skin_patterns.resize(2);
    human.body_bone_scales.resize(4);
    CompositeRace charr = human;
    charr.name = "CharrFemale";
    c.races = {human, charr};
    return c;
}

cc::ManifestPiece piece(const char* slot, uint32_t skin, uint32_t file, std::vector<cc::ManifestDye> dyes = {}) {
    cc::ManifestPiece p;
    p.slot = slot;
    p.skin_id = skin;
    p.file_ids = {file};
    p.skin_token = skin * 1000ull;
    p.dyes = std::move(dyes);
    p.status = cc::PieceStatus::Ok;
    return p;
}

cc::ManifestDye dye(int slot, uint32_t id) {
    cc::ManifestDye d;
    d.slot = slot;
    d.color_id = id;
    d.known = true;
    return d;
}

ClosetLook look_of_a_character(const Composite& comp) {
    cc::CharacterManifest m;
    m.name = "Somebody's name";
    m.race = "Human";
    m.gender = "Male";
    m.infusion = 81761;
    m.emblem = {2, 40, {473, 673, 71}, 1};
    m.pieces = {piece("Coat", 809, 11, {dye(0, 473), dye(2, 1)}), piece("Helm", 810, 12), piece("WeaponA1", 4047, 13), piece("Aquabreather", 5, 6)};
    castlemist::ripper::AssemblyOptions o;
    o.face = 2;
    o.hair = 1;
    o.beard = 1;
    o.physique = 3;
    o.pattern = 1;
    o.skin_style = 2;
    o.face_sliders = {{"Jaw Width", 0.75f}};
    o.hair_tint = cc::DyeShift{-15, 1.25f, 210, 0.5f, 1.1f};
    cc::WornOutfit over;
    over.id = 9;
    over.helm = false;
    over.hidden = {"Helm"};
    over.dyes["Coat"] = {dye(1, 1653)};
    return ce::closet_look_of(m, o, over, comp);
}

} // namespace

CM_TEST(char_closet, a_character_and_back) {
    const Composite comp = two_races();
    ClosetLook l = look_of_a_character(comp);
    CHECK_EQ(l.race_key(), std::string("HumanMale"));
    CHECK(l.name.empty());   // never the character's own name
    CHECK_EQ(l.pieces.size(), size_t{3});   // the breather is no slot of the window
    CHECK_EQ(l.hair.token, uint64_t{201});
    CHECK(l.pieces[1].hidden);

    // Through the file.
    l.name = "A look";
    ClosetLook read;
    std::string error;
    CHECK(cc::read_closet_look(cc::closet_look_to_json(l), read, error));
    CHECK(ce::closet_differences(l, read).empty());

    const ce::ClosetChange to = ce::with_closet_look(read, comp);
    CHECK_EQ(to.error, std::string());
    CHECK(to.left_out.empty());
    CHECK_EQ(to.manifest.race, std::string("Human"));
    CHECK_EQ(to.manifest.infusion, 81761u);
    CHECK((to.manifest.emblem == cc::GuildEmblem{2, 40, {473, 673, 71}, 1}));
    ClosetLook plain = l;
    plain.emblem = {};
    CHECK_EQ(ce::closet_differences(l, plain).size(), size_t{1});
    CHECK_EQ(to.manifest.pieces.size(), size_t{3});
    CHECK_EQ(to.manifest.pieces[0].skin_id, 809u);
    CHECK_EQ(to.manifest.pieces[0].dyes.size(), size_t{2});
    CHECK_EQ(to.manifest.pieces[0].dyes[1].slot, 2);
    CHECK_EQ(to.options.face, 2);
    CHECK_EQ(to.options.hair, 1);
    CHECK_EQ(to.options.beard, 1);
    CHECK_EQ(to.options.physique, 3);
    CHECK_EQ(to.options.pattern, 1);
    CHECK_EQ(to.options.skin_style, 2);
    CHECK_NEAR(to.options.face_sliders.at("Jaw Width"), 0.75f, 0.001f);
    CHECK(to.options.hair_tint.has_value());
    CHECK_EQ(to.outfit.id, 9u);
    CHECK_FALSE(to.outfit.helm);
    CHECK_EQ(to.outfit.hidden.count("Helm"), size_t{1});
    CHECK(to.extras != nullptr);
    // The same look again.
    CHECK(ce::closet_differences(l, ce::closet_look_of(to.manifest, to.options, to.outfit, comp)).empty());
}

// A game update can move a hair style to another place, or take it away.
CM_TEST(char_closet, a_hair_style_is_found_where_it_is_now) {
    const Composite comp = two_races();
    const ClosetLook l = look_of_a_character(comp);
    Composite later = comp;
    later.races[0].hair_styles = {999, 200, 201, 202};
    later.races[0].faces = {100, 101};
    later.races[0].body_bone_scales.resize(1);
    const ce::ClosetChange to = ce::with_closet_look(l, later);
    CHECK_EQ(to.error, std::string());
    CHECK_EQ(to.options.hair, 2);
    CHECK_EQ(to.options.face, 0);
    CHECK_EQ(to.options.physique, -1);
    CHECK((to.left_out == std::vector<std::string>{"the face", "the body type"}));

    ClosetLook gone = l;
    gone.gender = "Female";
    CHECK(!ce::with_closet_look(gone, comp).error.empty());
}

CM_TEST(char_closet, a_new_look_has_a_name_of_its_own) {
    ClosetLook l;
    l.race = "Charr";
    l.gender = "Female";
    CHECK_EQ(ce::closet_name_for(l, {}), std::string("Charr Female"));
    ClosetLook a = l, b = l;
    a.name = "Charr Female";
    b.name = "Charr Female 2";
    CHECK_EQ(ce::closet_name_for(l, {b}), std::string("Charr Female"));
    CHECK_EQ(ce::closet_name_for(l, {a, b}), std::string("Charr Female 3"));
}

CM_TEST(char_closet, looked_for_by_name_race_and_clothes) {
    const Composite comp = two_races();
    ClosetLook a = look_of_a_character(comp), b;
    a.name = "Night Watch";
    b.name = "\xC3\x89t\xC3\xA9 in the hills";   // "Été": letters of any kind, big or small
    b.race = "Charr";
    b.gender = "Female";
    const std::vector<ClosetLook> looks = {a, b};
    using At = std::vector<size_t>;
    CHECK((ce::find_in_closet(looks, "") == At{0, 1}));
    CHECK((ce::find_in_closet(looks, " \t") == At{0, 1}));
    CHECK((ce::find_in_closet(looks, "watch NIGHT") == At{0}));
    CHECK((ce::find_in_closet(looks, "charr") == At{1}));
    CHECK((ce::find_in_closet(looks, "\xC3\xA9t\xC3\xA9") == At{1}));
    CHECK((ce::find_in_closet(looks, "night charr") == At{}));
}

CM_TEST(char_closet, a_weapons_version_is_kept) {
    const Composite comp = two_races();
    const ClosetLook plain = look_of_a_character(comp);
    ClosetLook red = plain;
    red.pieces[2].version = 'a';
    const auto all = ce::closet_differences(plain, red);
    CHECK_EQ(all.size(), size_t{1});
    CHECK_EQ(all[0].what, std::string("Main hand, version"));
    const ce::ClosetChange to = ce::with_closet_look(red, comp);
    CHECK_EQ(to.manifest.pieces[2].version, 'a');
    CHECK_EQ(to.manifest.pieces[0].version, 0);
    CHECK(ce::closet_differences(red, ce::closet_look_of(to.manifest, to.options, to.outfit, comp)).empty());
}

CM_TEST(char_closet, what_differs) {
    const Composite comp = two_races();
    const ClosetLook a = look_of_a_character(comp);
    CHECK(ce::closet_differences(a, a).empty());
    const auto of = [](const std::vector<ce::ClosetDifference>& all, const std::string& what) {
        for (const auto& d : all)
            if (d.what == what) return d;
        return ce::ClosetDifference{};
    };
    ClosetLook b = a;
    b.pieces[0].dyes = {};
    b.pieces[1].hidden = false;
    b.pieces.pop_back();
    b.outfit = 0;
    b.hair = {2, 202};
    b.hair_tint.reset();
    b.sliders["Jaw Width"] = 0.1f;
    const auto all = ce::closet_differences(a, b);
    CHECK_EQ(all.size(), size_t{7});
    CHECK(all.front().what == "Outfit");   // the clothes first
    CHECK_EQ(of(all, "Outfit").right, std::string("nothing"));
    CHECK_EQ(of(all, "Chest dyes").right, std::string("no dyes"));
    CHECK(of(all, "Head").left.ends_with(" (hidden)"));
    CHECK_FALSE(of(all, "Head").right.ends_with(" (hidden)"));
    CHECK_EQ(of(all, "Main hand").right, std::string("nothing"));
    CHECK_EQ(of(all, "Hair").left, std::string("number 2"));
    CHECK_EQ(of(all, "Hair").right, std::string("number 3"));
    CHECK(of(all, "Hair color").left.empty());
    CHECK_EQ(of(all, "Face settings").what, std::string("Face settings"));

    // Another race: the same skin is the same piece, whatever its model; faces are not compared.
    ClosetLook c = a;
    c.race = "Charr";
    c.gender = "Female";
    c.pieces[0].file = 77;
    c.face = {0, 100};
    const auto races = ce::closet_differences(a, c);
    CHECK_EQ(races.size(), size_t{1});
    CHECK_EQ(races[0].right, std::string("Charr Female"));
}

CM_TEST(char_closet, two_cameras_turn_and_zoom_together) {
    CharacterView a, b;
    a.set_race("HumanMale");
    b.set_race("CharrFemale");
    int moved_a = 0, moved_b = 0;
    a.on_moved = [&] {
        ++moved_a;
        b.follow(a, 10);
    };
    b.on_moved = [&] {
        ++moved_b;
        a.follow(b, 20);
    };
    const auto home_a = a.place(1, 9), home_b = b.place(1, 9);
    a.drag(100, 10);
    a.wheel(2, 10);
    CHECK_EQ(moved_a, 2);
    CHECK_EQ(moved_b, 0);   // to follow is no move of its own: they would go round and round
    const auto pa = a.place(1, 11), pb = b.place(1, 11);
    CHECK_NEAR(pa.turn, -0.3f, 0.0001f);
    CHECK_NEAR(pb.turn, pa.turn, 0.0001f);
    // Each in its own race's frame, by the same factor.
    CHECK_NEAR((pb.top - pb.bottom) / (home_b.top - home_b.bottom), (pa.top - pa.bottom) / (home_a.top - home_a.bottom), 0.001f);
    b.drag(50, 20);
    CHECK_EQ(moved_b, 1);
    CHECK_NEAR(a.place(1, 21).turn, b.place(1, 21).turn, 0.0001f);
    a.set_camera(CharacterView::Camera::Face);
    CHECK(b.camera() == CharacterView::Camera::Face);
}
