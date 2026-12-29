/// @file
/// @brief A dress-up look on a character (castlemist::armor::dress): the slot rules, reset, dyes and
///        what the manifest says, on made-up skins.

#include "test_framework.h"

#include "castlemist/armor/dress.h"
#include "castlemist/character/manifest_json.h"

#include <map>
#include <string>

namespace ar = castlemist::armor;
namespace ch = castlemist::character;
namespace cmap = castlemist::cmap;
namespace composite = castlemist::composite;

namespace {

struct Assets final : ch::AssetLookup {
    bool built() const override { return true; }
    std::vector<uint32_t> skin_assets(uint32_t) const override { return {1}; }
    std::optional<uint32_t> item_skin(uint32_t) const override { return std::nullopt; }
    uint64_t skin_token(uint32_t skin) const override { return skin; }
    std::vector<ch::ManifestDye> back_dyes(uint32_t skin) const override {
        ch::ManifestDye d;
        d.slot = 1, d.color_id = 70, d.material = "metal";
        return skin == 300 ? std::vector<ch::ManifestDye>{d} : std::vector<ch::ManifestDye>{};
    }
    std::vector<uint32_t> outfit_skins(uint32_t id) const override { return id == 17 ? std::vector<uint32_t>{900, 901} : std::vector<uint32_t>{}; }
    std::vector<cmap::SkinDye> outfit_dyes(uint32_t) const override {
        cmap::SkinDye d{};
        d.slot = 0, d.color_id = 60;
        return {d};
    }
};

// Skins 100.. are coats and helms with tokens of their own number, 200.. weapons, 300 a back item.
struct World {
    composite::Composite comp;
    Assets assets;
    std::map<uint32_t, ar::DressSkin> skins;
    ar::DressSource source;

    void piece(uint64_t token, unsigned type, bool dye) {
        composite::CompositeFileData fd{};
        fd.token = token, fd.type = static_cast<decltype(fd.type)>(type), fd.mesh_base = 5000 + static_cast<uint32_t>(token);
        if (dye) fd.mask_dye = {11, 12, 0, 0}, fd.dye_flags = 2u << 2;   // channel 0 cloth, channel 1 metal
        comp.races[0].file_data[token] = fd;
    }
    World() {
        comp.races.resize(1);
        comp.races[0].name = "HumanFemale";
        const auto add = [&](uint32_t id, uint8_t type, uint8_t part, uint8_t weight) {
            ar::DressSkin s;
            s.name = "Skin " + std::to_string(id);
            s.facts = {type, part, weight};
            s.token = id;
            s.files = {id * 10, id * 10 + 1};
            s.default_dyes = {50, 0, 0, 0};
            skins[id] = s;
        };
        using F = cmap::SkinFacts;
        add(100, F::kArmor, 0, 3), add(101, F::kArmor, 0, 1), add(102, F::kArmor, 0, 2);   // coats
        add(110, F::kArmor, 3, 2);                                                           // a helm
        add(200, F::kWeapon, 0, 0), add(201, F::kWeapon, 6, 0), add(202, F::kWeapon, 16, 0); // sword, greatsword, shield
        add(203, F::kWeapon, 21, 0);                                                         // a trident
        add(300, F::kBack, 0, 0);
        piece(100, 9, true), piece(101, 9, true), piece(110, 11, false), piece(900, 9, true), piece(901, 11, true);
        source.comp = &comp;
        source.assets = &assets;
        source.skin = [this](uint32_t id) { return skins.count(id) ? std::optional(skins[id]) : std::nullopt; };
        source.dye = [](uint32_t color, int channel, int material) -> std::optional<ch::ManifestDye> {
            if (color >= 1000) return std::nullopt;
            ch::ManifestDye d;
            d.slot = channel, d.color_id = color, d.material = material == 2 ? "metal" : "cloth", d.known = true;
            return d;
        };
    }
};

// Wears coat 100 (dyes 7 and 8), sword 200 and shield 202.
ch::CharacterManifest worn() {
    ch::CharacterManifest m;
    m.name = "Aria Test", m.race = "Human", m.gender = "Female";
    const auto add = [&](const char* slot, uint32_t skin, const char* type) {
        ch::ManifestPiece p;
        p.slot = slot, p.skin_id = skin, p.skin_token = skin, p.skin_type = type, p.file_ids = {skin * 10};
        p.status = ch::PieceStatus::Ok;
        m.pieces.push_back(p);
    };
    add("Coat", 100, "Armor");
    add("WeaponA1", 200, "Weapon");
    add("WeaponA2", 202, "Weapon");
    ch::ManifestDye a, b;
    a.slot = 0, a.color_id = 7, a.material = "cloth";
    b.slot = 1, b.color_id = 8, b.material = "metal";
    m.pieces[0].dyes = {a, b};
    return m;
}

std::string text(const ch::CharacterManifest& m) { return ch::manifest_to_json(m).dump(); }

}  // namespace

CM_TEST(armor_dress, no_look_changes_nothing) {
    World w;
    const ar::Dressed d = ar::dress(worn(), {}, w.source, "Night");
    CHECK_EQ(text(d.manifest), text(worn()));
    CHECK(text(worn()).find("dress_up") == std::string::npos);
    CHECK(d.notes.empty());
}

CM_TEST(armor_dress, the_manifest_wears_the_look_and_says_so) {
    World w;
    ch::DressLook look;
    ar::pick_skin(look, worn(), "Coat", 101, w.source);      // light on a heavy wearer
    ar::pick_dye(look, worn(), "Coat", 1, 33);
    ar::pick_skin(look, worn(), "Helm", 110, w.source);      // a slot that was empty
    ar::pick_skin(look, worn(), "Backpack", 300, w.source);
    const ar::Dressed d = ar::dress(worn(), look, w.source, "Night");
    CHECK(d.notes.empty());
    const ch::ManifestPiece* coat = ar::worn_piece(d.manifest, "Coat");
    CHECK(coat);
    if (!(coat)) return;
    CHECK_EQ(coat->skin_id, 101u);
    CHECK_EQ(coat->skin_token, uint64_t(101));
    CHECK_EQ(coat->weight_class, std::string("Light"));
    CHECK_EQ(coat->item_id, 0u);
    CHECK(coat->dyes.size() == 2);
    if (!(coat->dyes.size() == 2)) return;
    CHECK_EQ(coat->dyes[0].color_id, 50u);                   // the skin's own
    CHECK_EQ(coat->dyes[1].color_id, 33u);
    CHECK_EQ(coat->dyes[1].material, std::string("metal"));
    CHECK_EQ(d.manifest.pieces.front().slot, std::string("Helm"));
    CHECK(ar::worn_piece(d.manifest, "Backpack"));
    if (!(ar::worn_piece(d.manifest, "Backpack"))) return;
    CHECK_EQ(ar::worn_piece(d.manifest, "Backpack")->dyes.front().color_id, 70u);
    CHECK_EQ(d.manifest.look, std::string("Night"));
    CHECK_EQ(d.manifest.look_slots.size(), size_t(3));
    const ch::CharacterManifest back = ch::manifest_from_json(ch::manifest_to_json(d.manifest));
    CHECK_EQ(back.look, std::string("Night"));
    CHECK(back.look_slots == d.manifest.look_slots);
}

CM_TEST(armor_dress, dyes_on_the_worn_piece) {
    World w;
    ch::DressLook look;
    ar::pick_dye(look, worn(), "Coat", 0, 33);
    ar::pick_dye(look, worn(), "Coat", 3, 33);               // the coat has no channel 4
    ar::pick_dye(look, worn(), "WeaponA1", 0, 33);           // weapons take no dye
    ar::Dressed d = ar::dress(worn(), look, w.source);
    CHECK_EQ(ar::worn_piece(d.manifest, "Coat")->dyes.size(), size_t(2));
    CHECK_EQ(ar::worn_piece(d.manifest, "Coat")->dyes[0].color_id, 33u);
    CHECK_EQ(ar::worn_piece(d.manifest, "Coat")->dyes[1].color_id, 8u);
    CHECK(ar::worn_piece(d.manifest, "WeaponA1")->dyes.empty());
    ar::pick_dye(look, worn(), "Coat", 0, ch::kDyeOwnColor);
    d = ar::dress(worn(), look, w.source);
    CHECK_EQ(ar::worn_piece(d.manifest, "Coat")->dyes[0].color_id, 50u);
    ar::pick_dye(look, worn(), "Coat", 0, 7);                // what it wears: no change
    ar::pick_dye(look, worn(), "Coat", 1, 2000);             // no such dye
    d = ar::dress(worn(), look, w.source);
    CHECK_EQ(ar::worn_piece(d.manifest, "Coat")->dyes[0].color_id, 7u);
    CHECK_EQ(ar::worn_piece(d.manifest, "Coat")->dyes[1].color_id, 8u);
    CHECK_EQ(d.notes.size(), size_t(1));
}

CM_TEST(armor_dress, what_does_not_fit_leaves_the_worn_piece_on) {
    World w;
    ch::DressLook look;
    for (uint32_t skin : {12345u, 102u, 110u}) {             // unknown, not made for the race, a helm
        look.set("Coat", {skin, {}});
        const ar::Dressed d = ar::dress(worn(), look, w.source, "Night");
        CHECK_EQ(d.notes.size(), size_t(1));
        CHECK_EQ(text(d.manifest), text(worn()));
    }
}

CM_TEST(armor_dress, slot_rules) {
    World w;
    const auto fits = [&](const char* slot, uint32_t skin) { return ar::fits_slot(slot, w.skins.at(skin).facts); };
    CHECK(fits("WeaponA1", 200) && fits("WeaponB2", 200) && !fits("WeaponAquaticA", 200));
    CHECK(fits("WeaponA1", 201) && !fits("WeaponA2", 201));
    CHECK(!fits("WeaponA1", 202) && fits("WeaponA2", 202));
    CHECK(!fits("WeaponA1", 203) && fits("WeaponAquaticB", 203));
    CHECK(fits("Backpack", 300) && !fits("Coat", 300) && !fits("Helm", 100));

    ch::DressLook look;
    ar::pick_skin(look, worn(), "WeaponA1", 201, w.source);  // two hands: the shield goes
    ar::Dressed d = ar::dress(worn(), look, w.source);
    CHECK(!ar::worn_piece(d.manifest, "WeaponA2"));
    ar::pick_skin(look, worn(), "WeaponA2", 202, w.source);  // the shield again: the greatsword goes
    d = ar::dress(worn(), look, w.source);
    CHECK(!ar::worn_piece(d.manifest, "WeaponA1"));
    CHECK_EQ(ar::worn_piece(d.manifest, "WeaponA2")->skin_id, 202u);
    ar::pick_skin(look, worn(), "WeaponB1", 201, w.source);  // the other set is its own
    d = ar::dress(worn(), look, w.source);
    CHECK_EQ(ar::worn_piece(d.manifest, "WeaponA2")->skin_id, 202u);
}

CM_TEST(armor_dress, reset) {
    World w;
    ch::DressLook look;
    ar::pick_skin(look, worn(), "Coat", 101, w.source);
    ar::pick_dye(look, worn(), "Coat", 0, 33);
    ar::pick_skin(look, worn(), "WeaponA2", 0, w.source);
    ar::reset_slot(look, worn(), "Coat", w.source);
    CHECK_EQ(look.slots.size(), size_t(1));
    ar::pick_skin(look, worn(), "WeaponA2", 202, w.source);  // the worn skin picked by hand
    CHECK(look.empty());
    CHECK_EQ(text(ar::dress(worn(), look, w.source).manifest), text(worn()));
}

CM_TEST(armor_dress, reset_gives_both_hands_back) {
    World w;
    for (const char* slot : {"WeaponA1", "WeaponA2"}) {      // a greatsword over sword and shield
        ch::DressLook look;
        ar::pick_skin(look, worn(), "WeaponA1", 201, w.source);
        ar::reset_slot(look, worn(), slot, w.source);
        CHECK(look.empty());
        CHECK_EQ(text(ar::dress(worn(), look, w.source).manifest), text(worn()));
    }
    ch::CharacterManifest big = worn();                      // a shield over a worn greatsword
    big.pieces[1].skin_id = 201;
    big.pieces.pop_back();
    ch::DressLook look;
    ar::pick_skin(look, big, "WeaponA2", 202, w.source);
    CHECK(!ar::worn_piece(ar::dress(big, look, w.source).manifest, "WeaponA1"));
    ar::reset_slot(look, big, "WeaponA2", w.source);
    CHECK(look.empty());

    look = {};                                               // what fits beside the worn one stays
    ar::pick_skin(look, worn(), "WeaponA2", 200, w.source);
    ar::pick_skin(look, worn(), "WeaponA1", 0, w.source);
    ar::reset_slot(look, worn(), "WeaponA1", w.source);
    CHECK_EQ(look.change("WeaponA2").skin.value_or(0), 200u);
    look = {};                                               // and so does a hand emptied on purpose
    ar::pick_skin(look, worn(), "WeaponA2", 0, w.source);
    ar::pick_skin(look, worn(), "WeaponA1", 0, w.source);
    ar::reset_slot(look, worn(), "WeaponA1", w.source);
    CHECK_EQ(look.change("WeaponA2").skin.value_or(1), 0u);
}

CM_TEST(armor_dress, an_outfit_goes_over_the_armor) {
    World w;
    ch::DressLook look;
    ar::pick_skin(look, worn(), ar::kOutfitSlot, 17, w.source);
    ar::pick_dye(look, worn(), ar::kOutfitSlot, 0, 33);
    ar::Dressed d = ar::dress(worn(), look, w.source);
    CHECK(ar::worn_piece(d.manifest, "Coat"));
    if (!(ar::worn_piece(d.manifest, "Coat"))) return;
    CHECK_EQ(ar::worn_piece(d.manifest, "Coat")->skin_id, 900u);
    CHECK_EQ(ar::worn_piece(d.manifest, "Coat")->dyes.front().color_id, 33u);
    CHECK(ar::worn_piece(d.manifest, "Helm"));
    CHECK(ar::worn_piece(d.manifest, "WeaponA1"));
    CHECK_EQ(ar::worn_piece(d.under, "Coat")->skin_id, 100u);
    look.outfit_helm = false;
    d = ar::dress(worn(), look, w.source);
    CHECK(!ar::worn_piece(d.manifest, "Helm"));
}

CM_TEST(armor_dress, an_infusion_goes_on_whatever_is_worn) {
    World w;
    const ch::CharacterManifest worn = {};
    ch::DressLook look;
    CHECK_EQ(ar::dress(worn, look, w.source, "").manifest.infusion, 0u);
    look.infusion = 7;
    w.source.infusion_name = [](uint32_t id) { return "Infusion " + std::to_string(id); };
    const ar::Dressed d = ar::dress(worn, look, w.source, "Glow");
    CHECK_EQ(d.manifest.infusion, 7u);
    CHECK_EQ(d.under.infusion, 7u);   // Game 1:1 gets this one
    CHECK_EQ(d.manifest.infusion_name, std::string("Infusion 7"));
    // The character's own: on without a change, off with one.
    ch::CharacterManifest own = worn;
    own.infusion = 9;
    own.infusion_name = "Own";
    CHECK_EQ(ar::dress(own, {}, w.source, "").manifest.infusion, 9u);
    CHECK_EQ(ar::dress(own, look, w.source, "").manifest.infusion, 7u);
    look.infusion = 0;
    const ar::Dressed off = ar::dress(own, look, w.source, "");
    CHECK_EQ(off.manifest.infusion, 0u);
    CHECK_EQ(off.under.infusion, 0u);
    CHECK(off.manifest.infusion_name.empty());
    CHECK(d.manifest.look_slots == std::vector<std::string>{ar::kInfusionSlot});
    CHECK_EQ(d.manifest.look, std::string("Glow"));
}
