/// @file
/// @brief A wardrobe link on a character and back (armor/wardrobe_look.h), on made-up skins.

#include "armor_dress_world.h"
#include "test_framework.h"

#include "castlemist/armor/wardrobe_look.h"

#include <string>
#include <vector>

namespace ar = castlemist::armor;
namespace ch = castlemist::character;
namespace chat = castlemist::chat;
using chat::LookLink;

namespace {

enum At { Breather, Back, Chest, Boots, Gloves, Helm, Leggings, Shoulders, Outfit, Water1, Water2, A1, A2, B1, B2 };

/// The made-up skins, with a coat that has all four channels (103), another helm (111) and one no race has (104).
struct World : dress_world::World {
    World() {
        const auto add = [&](uint32_t id, uint8_t part, bool made) {
            ar::DressSkin s;
            s.name = "Skin " + std::to_string(id);
            s.facts = {castlemist::cmap::SkinFacts::kArmor, part, 3};
            s.token = id;
            s.files = {id * 10};
            s.default_dyes = {50, 51, 52, 53};
            skins[id] = s;
            if (!made) return;
            castlemist::composite::CompositeFileData fd{};
            fd.token = id, fd.type = part == 0 ? 9 : 11, fd.mesh_base = 5000 + id;
            fd.mask_dye = {11, 12, 13, 14}, fd.dye_flags = 1u | 2u << 2 | 1u << 4 | 2u << 6;
            comp.races[0].file_data[id] = fd;
        };
        add(103, 0, true), add(104, 0, false), add(111, 3, true);
    }
};

ch::CharacterManifest body() {
    ch::CharacterManifest m;
    m.race = "Human", m.gender = "Female", m.infusion = 0;
    return m;
}
LookLink link() {
    LookLink l;
    l.slots.resize(ar::kWardrobeSlots.size());
    l.shown = 0x7fff;
    return l;
}
void hide(LookLink& l, At at) { l.shown &= static_cast<uint16_t>(~(1u << at)); }
std::vector<uint32_t> dyes(const ch::ManifestPiece* p) {
    std::vector<uint32_t> out(4);
    if (p)
        for (const ch::ManifestDye& d : p->dyes) out[static_cast<size_t>(d.slot)] = d.color_id;
    return out;
}
uint32_t skin(const ch::CharacterManifest& m, const char* slot) {
    const ch::ManifestPiece* p = ar::worn_piece(m, slot);
    return p ? p->skin_id : 0;
}
using Ids = std::vector<uint32_t>;

}  // namespace

CM_TEST(armor_wardrobe_look, the_slots_are_the_chat_links_own) {
    const auto slots = chat::look_slots(chat::kWardrobeLink);
    CHECK_EQ(slots.size(), ar::kWardrobeSlots.size());
    CHECK_FALSE(ar::can_hide("Coat") || ar::can_hide("Leggings") || ar::can_hide("Boots"));
    CHECK(ar::can_hide("Helm") && ar::can_hide("Shoulders") && ar::can_hide("Gloves") && ar::can_hide(ar::kOutfitSlot));
}

CM_TEST(armor_wardrobe_look, each_dye_goes_on_its_own_channel) {
    World w;
    LookLink l = link();
    l.slots[Chest] = {103, {31, 1, 33, 34}};
    l.slots[Helm] = {111, {41, 42, 43, 44}};
    const ar::WardrobeLook worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK_EQ(worn.words(), std::string());
    CHECK(dyes(ar::worn_piece(worn.manifest, "Coat")) == (Ids{31, 51, 33, 34}));   // Dye Remover: the skin's own
    CHECK(dyes(ar::worn_piece(worn.manifest, "Helm")) == (Ids{41, 42, 43, 44}));
    CHECK_EQ(worn.manifest.race, std::string("Human"));
    CHECK(worn.outfit.hidden.empty() && worn.outfit.helm);
}

CM_TEST(armor_wardrobe_look, hidden_pieces_stay_in_the_look) {
    World w;
    LookLink l = link();
    l.slots[Chest] = {103, {1, 1, 1, 1}};
    l.slots[Helm] = {111, {1, 1, 1, 1}};
    l.slots[Back] = {300, {1, 1, 1, 1}};
    hide(l, Chest), hide(l, Helm), hide(l, Back), hide(l, Shoulders);
    const ar::WardrobeLook worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK_EQ(skin(worn.manifest, "Helm"), 111u);
    CHECK_EQ(skin(worn.manifest, "Backpack"), 300u);
    CHECK(worn.outfit.hidden == (std::set<std::string>{"Backpack", "Helm"}));   // the chest always shows; no shoulders
    CHECK_EQ(worn.hidden_words(), std::string("Hidden: back item and helm."));
}

CM_TEST(armor_wardrobe_look, an_outfit_is_over_the_armor_in_its_dyes) {
    World w;
    LookLink l = link();
    l.slots[Chest] = {103, {31, 32, 33, 34}};
    l.slots[Outfit] = {17, {21, 22, 1, 1}};
    ar::WardrobeLook worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK_EQ(skin(worn.manifest, "Coat"), 103u);   // under it
    CHECK_EQ(worn.outfit.id, 17u);
    CHECK_EQ(worn.outfit.dyes.at("Coat").at(0).color_id, 21u);
    CHECK_EQ(worn.outfit.dyes.at("Coat").size(), size_t{1});   // this outfit has the one channel
    CHECK_EQ(worn.outfit.dyes.at("Helm").at(0).color_id, 21u);
    hide(l, Helm);   // the outfit's own helm
    worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK_FALSE(worn.outfit.helm);
    CHECK_EQ(worn.hidden_words(), std::string("Hidden: helm."));
    hide(l, Outfit);
    worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK(worn.outfit.hidden == (std::set<std::string>{ar::kOutfitSlot}));
    CHECK_EQ(worn.hidden_words(), std::string("Hidden: outfit."));
}

CM_TEST(armor_wardrobe_look, what_cannot_go_on_is_said_and_the_rest_goes_on) {
    World w;
    LookLink l = link();
    l.slots[Chest] = {104, {1, 1, 1, 1}};
    l.slots[Helm] = {111, {1, 1, 1, 1}};
    l.slots[Shoulders] = {9999, {1, 1, 1, 1}};
    l.slots[Outfit] = {18, {1, 1, 1, 1}};
    const ar::WardrobeLook worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK_EQ(skin(worn.manifest, "Helm"), 111u);
    CHECK_EQ(skin(worn.manifest, "Coat"), 0u);
    CHECK_EQ(worn.outfit.id, 0u);
    CHECK_EQ(worn.left_out.size(), size_t{3});
    std::printf("  %s\n", worn.words().c_str());
    CHECK(worn.words().find("Skin 104") != std::string::npos);
    CHECK(worn.words().find("9999") != std::string::npos);
}

CM_TEST(armor_wardrobe_look, every_weapon_set_goes_on_and_the_first_is_held) {
    World w;
    LookLink l = link();
    l.slots[A1].skin = 200, l.slots[A2].skin = 202, l.slots[B1].skin = 201, l.slots[Water1].skin = 203, l.slots[Breather].skin = 111;
    ar::WardrobeLook worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK_EQ(worn.set, 1);
    CHECK_EQ(skin(worn.manifest, "WeaponA1"), 200u);
    CHECK_EQ(skin(worn.manifest, "WeaponA2"), 202u);
    CHECK_EQ(skin(worn.manifest, "WeaponB1"), 201u);
    CHECK_EQ(skin(worn.manifest, "WeaponAquaticA"), 203u);
    CHECK_EQ(worn.manifest.pieces.size(), size_t{4});
    CHECK_EQ(worn.words(), std::string("In the link, but not shown here: the breather."));
    CHECK(ar::wardrobe_link_of(worn.manifest, worn.outfit, &l, w.source) == l);
    l = link();
    l.slots[B1].skin = 200;
    worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK_EQ(worn.set, 2);
    CHECK_EQ(skin(worn.manifest, "WeaponB1"), 200u);
    CHECK_EQ(worn.words(), std::string("Weapon set 1 is empty, so set 2 is in the hands."));
    CHECK(ar::wardrobe_link_of(worn.manifest, worn.outfit, &l, w.source) == l);   // back in set 2
    l.slots[B1].skin = 201, l.slots[B2].skin = 202;   // a greatsword and a shield
    worn = ar::wear_wardrobe_link(l, body(), w.source);
    CHECK_EQ(skin(worn.manifest, "WeaponB1"), 201u);
    CHECK_EQ(skin(worn.manifest, "WeaponB2"), 0u);
    CHECK_EQ(worn.left_out.size(), size_t{1});
    CHECK(ar::wardrobe_link_of(worn.manifest, worn.outfit, &l, w.source) == l);
}

CM_TEST(armor_wardrobe_look, a_look_nobody_changed_is_the_same_link) {
    World w;
    LookLink l = link();
    l.slots[Breather] = {8117, {1, 1, 1, 1}};      // not on: stays as it is
    l.slots[Back] = {300, {1, 1, 1, 1}};
    l.slots[Chest] = {103, {31, 1, 33, 9}};
    l.slots[Helm] = {110, {5, 6, 7, 8}};           // no channels: the dyes do nothing, and stay
    l.slots[Leggings] = {104, {3, 1, 1, 1}};       // cannot go on
    l.slots[Outfit] = {17, {21, 1, 1, 1}};
    l.slots[A1].skin = 200, l.slots[B1].skin = 201;
    hide(l, Helm), hide(l, Outfit), hide(l, Gloves), hide(l, Breather);
    const ar::WardrobeLook worn = ar::wear_wardrobe_link(l, body(), w.source);
    std::vector<std::string> lost;
    const LookLink back = ar::wardrobe_link_of(worn.manifest, worn.outfit, &l, w.source, &lost);
    CHECK_EQ(chat::encode_look(back), chat::encode_look(l));
    CHECK(lost.empty());
}

CM_TEST(armor_wardrobe_look, a_changed_look_gives_its_own_link) {
    World w;
    LookLink l = link();
    l.slots[Chest] = {103, {31, 32, 33, 34}};
    l.slots[Helm] = {111, {41, 1, 1, 1}};
    l.slots[Back] = {300, {1, 1, 1, 1}};
    ar::WardrobeLook worn = ar::wear_wardrobe_link(l, body(), w.source);
    ch::CharacterManifest m = worn.manifest;
    std::erase_if(m.pieces, [](const ch::ManifestPiece& p) { return p.slot == "Helm"; });   // taken off
    for (ch::ManifestPiece& p : m.pieces) {
        if (p.slot == "Coat") p.dyes[1].color_id = 99;
        if (p.slot == "Backpack") p.skin_id = 70000;   // more than a link can say
    }
    worn.outfit.hidden = {"Backpack"};
    std::vector<std::string> lost;
    const LookLink now = ar::wardrobe_link_of(m, worn.outfit, &l, w.source, &lost);
    CHECK((now.slots[Chest] == LookLink::Slot{103, {31, 99, 33, 34}}));
    CHECK(now.slots[Helm] == LookLink::Slot{});
    CHECK_EQ(now.slots[Back].skin, uint16_t{0});
    CHECK(lost == (std::vector<std::string>{"back item"}));
    // Without a link before it: only what is worn, a dye that is the skin's own as "none".
    ch::CharacterManifest fresh = ar::wear_wardrobe_link(l, body(), w.source).manifest;
    const LookLink made = ar::wardrobe_link_of(fresh, {}, nullptr, w.source);
    CHECK((made.slots[Chest] == LookLink::Slot{103, {31, 32, 33, 34}}));
    CHECK((made.slots[Helm] == LookLink::Slot{111, {41, 1, 1, 1}}));
    CHECK_EQ(made.shown, uint16_t{0x7fff});
    CHECK(chat::decode(chat::encode_look(made)).ok);
}
