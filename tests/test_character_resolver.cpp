/// @file
/// @brief Tests for resolving a character's equipment into a manifest
///        (resolver.h) and the end-to-end fetch_character() over the fixtures.

#include "test_framework.h"

#include "fake_http.h"

#include "castlemist/character/fetch.h"
#include "castlemist/character/manifest_json.h"
#include "castlemist/character/resolver.h"
#include "castlemist/format/composite.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>

using namespace castlemist::character;
using nlohmann::json;

namespace {

struct FakeAssets : AssetLookup {
    bool is_built = true;
    std::map<uint32_t, std::vector<uint32_t>> skins;
    std::map<uint32_t, uint32_t> item_skins;
    std::map<uint32_t, uint64_t> tokens;

    bool built() const override { return is_built; }
    std::vector<uint32_t> skin_assets(uint32_t skin_id) const override {
        auto it = skins.find(skin_id);
        return it == skins.end() ? std::vector<uint32_t>{} : it->second;
    }
    uint64_t skin_token(uint32_t skin_id) const override {
        auto it = tokens.find(skin_id);
        return it == tokens.end() ? 0 : it->second;
    }
    std::optional<uint32_t> item_skin(uint32_t item_id) const override {
        auto it = item_skins.find(item_id);
        if (it == item_skins.end()) return std::nullopt;
        return it->second;
    }
    std::map<uint32_t, std::vector<ManifestDye>> backs;
    std::vector<ManifestDye> back_dyes(uint32_t skin_id) const override {
        auto it = backs.find(skin_id);
        return it == backs.end() ? std::vector<ManifestDye>{} : it->second;
    }
    std::map<uint32_t, std::vector<uint32_t>> outfits;
    std::vector<uint32_t> outfit_skins(uint32_t id) const override {
        auto it = outfits.find(id);
        return it == outfits.end() ? std::vector<uint32_t>{} : it->second;
    }
    // Every skin: channels 0, 1 and 3, whose shift for a material has that material's number as its hue.
    std::vector<castlemist::cmap::SkinDye> outfit_dyes(uint32_t skin_id) const override {
        std::vector<castlemist::cmap::SkinDye> out;
        for (uint32_t slot : {0u, 1u, 3u}) {
            castlemist::cmap::SkinDye d{slot, skin_id * 10 + slot, {}};
            for (size_t m = 0; m < 4; ++m) d.shifts[m].hue = static_cast<float>(m);
            out.push_back(d);
        }
        return out;
    }
};

ManifestDye own_dye(int slot, uint32_t color, float hue) {
    ManifestDye d;
    d.slot = slot;
    d.color_id = color;
    d.material = "cloth";
    d.shift = DyeShift{0, 1, hue, 1, 1};
    return d;
}

CharacterCore core(const char* race = "Human", const char* gender = "Male") {
    return CharacterCore{"Tester", race, gender, "Warrior", 80};
}

EquipmentTab one(EquipmentEntry e) {
    EquipmentTab t;
    t.tab = 1;
    t.name = "Build";
    t.is_active = true;
    t.equipment.push_back(std::move(e));
    return t;
}

EquipmentEntry entry(uint32_t item, std::optional<uint32_t> skin = std::nullopt) {
    EquipmentEntry e;
    e.item_id = item;
    e.slot = "Coat";
    e.skin = skin;
    return e;
}

ApiItem item(uint32_t id, std::optional<uint32_t> default_skin) {
    return ApiItem{id, "Item " + std::to_string(id), "Armor", default_skin};
}

ApiColor color(uint32_t id, std::array<uint8_t, 3> cloth, std::array<uint8_t, 3> leather) {
    ApiColor c;
    c.id = id;
    c.name = "Color " + std::to_string(id);
    c.rgb["cloth"] = cloth;
    c.rgb["leather"] = leather;
    return c;
}

const ManifestPiece& only_piece(const CharacterManifest& m) {
    if (m.pieces.size() != 1) ::castlemist::test::fail(__FILE__, __LINE__, "expected exactly one piece");
    return m.pieces[0];
}

} // namespace

CM_TEST(resolver, transmute_override_wins) {
    FakeAssets a;
    a.skins[10] = {111};
    auto m = resolve_character(core(), one(entry(7, 10)), {{7, item(7, 20)}}, {}, {}, a);
    CHECK_EQ(only_piece(m).skin_id, 10u);
    CHECK(only_piece(m).status == PieceStatus::Ok);
    CHECK(only_piece(m).file_ids == std::vector<uint32_t>{111});
}

CM_TEST(resolver, default_skin_used_without_override) {
    FakeAssets a;
    a.skins[20] = {222};
    auto m = resolve_character(core(), one(entry(7)), {{7, item(7, 20)}}, {}, {}, a);
    CHECK_EQ(only_piece(m).skin_id, 20u);
    CHECK_EQ(only_piece(m).item_name, std::string("Item 7"));
}

CM_TEST(resolver, item_missing_from_api_uses_cmap_skin) {
    FakeAssets a;
    a.item_skins[7] = 30;
    a.skins[30] = {333};
    auto m = resolve_character(core(), one(entry(7)), {}, {}, {}, a);
    CHECK_EQ(only_piece(m).skin_id, 30u);
    CHECK(only_piece(m).item_name.empty());
    CHECK(only_piece(m).status == PieceStatus::Ok);
}

CM_TEST(resolver, trinket_is_no_skin) {
    FakeAssets a;
    auto m = resolve_character(core(), one(entry(7)), {{7, item(7, std::nullopt)}}, {}, {}, a);
    CHECK(only_piece(m).status == PieceStatus::NoSkin);
    CHECK(only_piece(m).file_ids.empty());
    CHECK(only_piece(m).dyes.empty());
}

CM_TEST(resolver, unresolved_and_no_content_map) {
    FakeAssets a;
    auto m = resolve_character(core(), one(entry(7, 10)), {}, {}, {}, a);
    CHECK(only_piece(m).status == PieceStatus::Unresolved);
    a.is_built = false;
    a.skins[10] = {111};
    m = resolve_character(core(), one(entry(7, 10)), {}, {}, {}, a);
    CHECK(only_piece(m).status == PieceStatus::NoContentMap);
    CHECK(only_piece(m).file_ids.empty());
}

CM_TEST(resolver, null_dye_falls_back_to_skin_default) {
    FakeAssets a;
    a.skins[10] = {111};
    ApiSkin s;
    s.id = 10;
    s.dye_default = {DyeSlot{5, "cloth"}, DyeSlot{6, "leather"}};
    EquipmentEntry e = entry(7, 10);
    e.dyes = {100u, std::nullopt, std::nullopt, std::nullopt};
    auto m = resolve_character(core(), one(e), {}, {{10, s}},
                               {{100, color(100, {1, 2, 3}, {4, 5, 6})}, {6, color(6, {7, 8, 9}, {10, 11, 12})}}, a);
    const auto& d = only_piece(m).dyes;
    CHECK_EQ(d.size(), size_t{2});
    CHECK_EQ(d[0].color_id, 100u);
    CHECK_EQ(d[0].material, std::string("cloth"));
    CHECK(d[0].rgb == (std::array<uint8_t, 3>{1, 2, 3}));
    CHECK(d[0].known);
    CHECK_EQ(d[1].color_id, 6u);
    CHECK_EQ(d[1].material, std::string("leather"));
    CHECK(d[1].rgb == (std::array<uint8_t, 3>{10, 11, 12}));
    CHECK_EQ(d[1].color_name, std::string("Color 6"));
}

CM_TEST(resolver, race_gender_override_slots) {
    FakeAssets a;
    a.skins[10] = {111};
    ApiSkin s;
    s.id = 10;
    s.dye_default = {DyeSlot{5, "cloth"}};
    s.dye_overrides["CharrFemale"] = {DyeSlot{9, "metal"}, std::nullopt};
    auto m = resolve_character(core("Charr", "Female"), one(entry(7, 10)), {}, {{10, s}}, {}, a);
    const auto& d = only_piece(m).dyes;
    CHECK_EQ(d.size(), size_t{1});  // the null override slot is skipped
    CHECK_EQ(d[0].color_id, 9u);
    CHECK_EQ(d[0].material, std::string("metal"));
}

CM_TEST(resolver, weapon_has_no_dyes) {
    FakeAssets a;
    a.skins[10] = {111};
    ApiSkin s;
    s.id = 10;
    s.type = "Weapon";
    EquipmentEntry e = entry(7, 10);
    e.dyes = {1u, 2u, 3u, 4u};
    auto m = resolve_character(core(), one(e), {}, {{10, s}}, {}, a);
    CHECK(only_piece(m).dyes.empty());
    CHECK(only_piece(m).status == PieceStatus::Ok);
}

CM_TEST(resolver, unknown_color_is_marked) {
    FakeAssets a;
    a.skins[10] = {111};
    ApiSkin s;
    s.id = 10;
    s.dye_default = {DyeSlot{5, "cloth"}};
    auto m = resolve_character(core(), one(entry(7, 10)), {}, {{10, s}}, {}, a);
    CHECK_EQ(only_piece(m).dyes.size(), size_t{1});
    CHECK_FALSE(only_piece(m).dyes[0].known);
    CHECK(only_piece(m).status == PieceStatus::Ok);
}

CM_TEST(resolver, collect_ids_dedup_sorted) {
    EquipmentTab t;
    EquipmentEntry r1 = entry(50), r2 = entry(50), coat = entry(9, 300);
    coat.dyes = {7u, std::nullopt, 3u, std::nullopt};
    t.equipment = {r1, coat, r2};
    CHECK(collect_item_ids(t) == (std::vector<uint32_t>{9, 50}));

    FakeAssets a;
    a.item_skins[50] = 400;
    CHECK(collect_skin_ids(t, {{9, item(9, 200)}}, a) == (std::vector<uint32_t>{300, 400}));

    ApiSkin s;
    s.id = 300;
    s.dye_default = {DyeSlot{12, "cloth"}, DyeSlot{3, "metal"}};
    CHECK(collect_color_ids(t, {{300, s}}) == (std::vector<uint32_t>{3, 7, 12}));
}

// /v2/skins gives no dye_slots for backs: the skin's own dyes come from the dat, and a dye the player chose for a
// channel still wins.
CM_TEST(resolver, a_back_item_wears_the_chosen_dyes_else_its_own) {
    FakeAssets a;
    a.skins[10084] = {2478807, 2478835};
    a.backs[10084] = {own_dye(0, 137, 180), own_dye(1, 315, 40), own_dye(3, 67, 20)};
    EquipmentEntry e = entry(9, 10084);
    e.slot = "Backpack";
    ApiSkin s;
    s.id = 10084;
    s.type = "Back";
    ApiColor chosen;
    chosen.id = 12;
    chosen.name = "Sky";
    chosen.rgb["cloth"] = {1, 2, 3};
    chosen.shift["cloth"] = DyeShift{0, 1, 77, 1, 1};

    CHECK(collect_color_ids(one(e), {{10084, s}}, &a) == (std::vector<uint32_t>{67, 137, 315}));
    auto m = resolve_character(core("Norn", "Female"), one(e), {}, {{10084, s}}, {}, a);
    CHECK_EQ(m.pieces[0].dyes.size(), size_t{3});
    CHECK_EQ(m.pieces[0].dyes[0].color_id, 137u);
    CHECK(m.pieces[0].dyes[0].shift && m.pieces[0].dyes[0].shift->hue == 180.0f);   // no API colour needed

    e.dyes = {std::nullopt, 12u, std::nullopt, 500u};   // 500: a colour nobody knows
    m = resolve_character(core("Norn", "Female"), one(e), {}, {{10084, s}}, {{12, chosen}}, a);
    CHECK_EQ(m.pieces[0].dyes.size(), size_t{3});
    CHECK_EQ(m.pieces[0].dyes[0].color_id, 137u);
    CHECK_EQ(m.pieces[0].dyes[1].color_id, 12u);
    CHECK_EQ(m.pieces[0].dyes[1].color_name, std::string("Sky"));
    CHECK(m.pieces[0].dyes[1].shift && m.pieces[0].dyes[1].shift->hue == 77.0f);
    CHECK_EQ(m.pieces[0].dyes[2].color_id, 500u);
    CHECK_FALSE(m.pieces[0].dyes[2].shift.has_value());   // not the default colour's

    // A skin the API does not know keeps the chosen dye too.
    const auto unknown = resolve_character(core("Norn", "Female"), one(e), {}, {}, {{12, chosen}}, a);
    CHECK_EQ(unknown.pieces[0].dyes.size(), size_t{3});
    CHECK_EQ(unknown.pieces[0].dyes[1].color_id, 12u);

    // A saved manifest with no dyes gets the skin's own; one with dyes, and any other slot, stays.
    CharacterManifest old = m;
    add_back_dyes(old, a);
    CHECK_EQ(old.pieces[0].dyes[1].color_id, 12u);
    old.pieces[0].dyes.clear();
    ManifestPiece coat = old.pieces[0];
    coat.slot = "Coat";
    old.pieces.push_back(coat);
    add_back_dyes(old, a);
    CHECK_EQ(old.pieces[0].dyes.size(), size_t{3});
    CHECK(old.pieces[1].dyes.empty());
}

CM_TEST(resolver, an_outfit_goes_over_the_armor_in_the_races_own_pieces) {
    namespace cp = castlemist::composite;
    cp::Composite comp;
    const auto piece = [](cp::CompositeRace& r, uint64_t token, uint8_t type, uint32_t mesh, uint32_t dye_flags) {
        cp::CompositeFileData fd;
        fd.token = token;
        fd.type = type;
        fd.mesh_base = mesh;
        fd.dye_flags = dye_flags;
        fd.mask_dye = {1, 1, 1, 0};   // no channel 4
        r.file_data[token] = fd;
    };
    cp::CompositeRace male, female;
    male.name = "CharrMale";
    female.name = "CharrFemale";
    for (size_t i = 0; i < 9; ++i) female.variant_ref_race |= static_cast<uint64_t>("charrmale"[i] - 'a' + 1) << (5 * i);
    piece(male, 0xC, 9, 100, 0x9);        // channel 1 leather, channel 2 metal
    piece(male, 0xD, 13, 101, 0);
    piece(female, 0xD, 11, 201, 0x3);     // channel 1 fur
    comp.races = {male, female};
    FakeAssets a;
    a.outfits[7] = {71, 70, 72};          // the helm first, then the coat, then leggings no race has
    a.outfits[8] = {71};                  // no coat
    a.tokens = {{70, 0xC}, {71, 0xD}, {72, 0xE}};

    CHECK(outfit_pieces(7, comp, "HumanMale", a).empty());
    CHECK(outfit_pieces(8, comp, "CharrMale", a).empty());
    CHECK(outfit_pieces(9, comp, "CharrMale", a).empty());
    const std::vector<ManifestPiece> o = outfit_pieces(7, comp, "CharrFemale", a);
    for (const ManifestPiece& p : o) CHECK_EQ(p.skin_name, std::string("outfit_7"));
    CHECK_EQ(outfit_pieces(7, comp, "CharrFemale", a, "Ninja Outfit").front().skin_name, std::string("Ninja Outfit"));
    CHECK_EQ(o.size(), size_t{2});
    CHECK_EQ(o[0].slot, std::string("Coat"));
    CHECK_EQ(o[0].skin_id, 70u);
    CHECK_EQ(o[0].file_ids[0], 100u);     // the male's: she has none of her own
    CHECK_EQ(o[1].slot, std::string("Helm"));
    CHECK_EQ(o[1].file_ids[0], 201u);     // her own
    CHECK_EQ(o[0].dyes.size(), size_t{2});
    CHECK_EQ(o[0].dyes[0].color_id, 700u);
    CHECK_EQ(o[0].dyes[0].material, std::string("leather"));
    CHECK(o[0].dyes[0].shift && o[0].dyes[0].shift->hue == 1.0f);
    CHECK_EQ(o[0].dyes[1].material, std::string("metal"));
    CHECK_EQ(o[1].dyes[0].material, std::string("fur"));

    const auto slots = [&](bool helm) {
        CharacterManifest m;
        for (const char* s : {"HelmAquatic", "Helm", "Shoulders", "Coat", "Gloves", "Leggings", "Boots", "Backpack", "WeaponA1"}) {
            ManifestPiece p;
            p.slot = s;
            m.pieces.push_back(p);
        }
        wear_outfit(m, o, helm);
        std::string out;
        for (const ManifestPiece& p : m.pieces) out += p.slot + (p.skin_id ? "* " : " ");
        return out;
    };
    CHECK_EQ(slots(true), std::string("HelmAquatic Backpack WeaponA1 Coat* Helm* "));
    CHECK_EQ(slots(false), std::string("HelmAquatic Backpack WeaponA1 Coat* "));
    CharacterManifest m;
    m.pieces.resize(1);
    m.pieces[0].slot = "Coat";
    wear_outfit(m, {}, true);             // no outfit: as it is
    CHECK_EQ(m.pieces.size(), size_t{1});
}

CM_TEST(resolver, header_fields_copied) {
    FakeAssets a;
    auto m = resolve_character(core("Asura", "Female"), one(entry(7)), {}, {}, {}, a);
    CHECK_EQ(m.name, std::string("Tester"));
    CHECK_EQ(m.race, std::string("Asura"));
    CHECK_EQ(m.gender, std::string("Female"));
    CHECK_EQ(m.profession, std::string("Warrior"));
    CHECK_EQ(m.level, 80);
    CHECK_EQ(m.tab_id, 1);
    CHECK_EQ(m.tab_name, std::string("Build"));
    CHECK_EQ(only_piece(m).slot, std::string("Coat"));
}

// ---- fetch_character over the captured fixtures -------------------------------

namespace {

// Every route fetch_character requests, served from the fixtures; the batched
// ids= lookups answer with the whole fixture regardless of the id list.
FakeHttpClient fetch_client() {
    const std::string base = kApiBase;
    FakeHttpClient f;
    f.routes[base + "/v2/characters/Test%20Character/core"] = {200, read_fixture("core.json"), ""};
    f.routes[base + "/v2/characters/Test%20Character/equipmenttabs?tabs=all"] = {
        200, read_fixture("equipmenttabs.json"), ""};
    f.prefix_routes[base + "/v2/items?ids="] = {200, read_fixture("items.json"), ""};
    f.prefix_routes[base + "/v2/skins?ids="] = {200, read_fixture("skins.json"), ""};
    f.prefix_routes[base + "/v2/colors?ids="] = {200, read_fixture("colors.json"), ""};
    return f;
}

} // namespace

CM_TEST(fetch, fetch_character_end_to_end) {
    FakeAssets a;
    json skins = json::parse(read_fixture("skins.json"));
    for (const json& s : skins) a.skins[s["id"].get<uint32_t>()] = {1};
    FakeHttpClient f = fetch_client();
    Gw2Api api(f, "KEY");
    FetchResult r = fetch_character(api, "Test Character", std::nullopt, a);

    json tabs = json::parse(read_fixture("equipmenttabs.json"));
    json active;
    for (const json& t : tabs) if (t["is_active"].get<bool>()) active = t;
    CHECK_EQ(r.manifest.name, std::string("Test Character"));
    CHECK_EQ(r.manifest.tab_id, active["tab"].get<int>());
    CHECK_EQ(r.manifest.pieces.size(), active["equipment"].size());
    CHECK_EQ(r.tabs.size(), tabs.size());
    size_t ok = 0;
    for (const ManifestPiece& p : r.manifest.pieces) {
        CHECK(p.status != PieceStatus::NoContentMap);
        if (p.status == PieceStatus::Ok) ++ok;
    }
    CHECK(ok > 0);
    // Of the tab that is read: the active one has none that shows, the other has one in its helm.
    CHECK(r.infusions == std::vector<uint32_t>({87218, 49433, 49428}));
    CHECK_EQ(fetch_character(api, "Test Character", 2, a).infusions.front(), 101199u);
}

CM_TEST(fetch, the_guild_is_asked_only_for_what_shows_its_emblem) {
    const std::string guild = "01234567-89AB-CDEF-0123-456789ABCDEF", at = std::string(kApiBase) + "/v2/guild/" + guild;
    json core = json::parse(read_fixture("core.json")), tabs = json::parse(read_fixture("equipmenttabs.json"));
    core["guild"] = guild;
    const auto client = [&](bool guild_gear) {
        FakeHttpClient f = fetch_client();
        f.routes[std::string(kApiBase) + "/v2/characters/Test%20Character/core"] = {200, core.dump(), ""};
        json t = tabs;
        if (guild_gear)
            for (json& tab : t)
                for (json& e : tab["equipment"])
                    if (e["slot"] == "Backpack") e["skin"] = 9051;   // the guild cape
        f.routes[std::string(kApiBase) + "/v2/characters/Test%20Character/equipmenttabs?tabs=all"] = {200, t.dump(), ""};
        f.routes[at] = {200, R"({"id":"x","name":"Made Up","tag":"MU","emblem":{"background":{"id":2,"colors":[473]},"foreground":{"id":40,"colors":[673,71]},"flags":[]}})", ""};
        return f;
    };
    const auto asked = [&](const FakeHttpClient& f) {
        size_t n = 0;
        for (const auto& [url, headers] : f.calls)
            if (url.find("/v2/guild") != std::string::npos) {
                ++n;
                CHECK_EQ(url, at);
                CHECK(headers.empty());   // no key: anyone may ask this
            }
        return n;
    };
    FakeAssets a;
    FakeHttpClient plain = client(false), cape = client(true), off = client(true), gone = client(true);
    Gw2Api p(plain, "KEY"), c(cape, "KEY"), o(off, "KEY"), g(gone, "KEY");
    CHECK_FALSE(fetch_character(p, "Test Character", std::nullopt, a).manifest.emblem.any());
    CHECK_EQ(asked(plain), size_t{0});
    const FetchResult r = fetch_character(c, "Test Character", std::nullopt, a);
    CHECK((r.manifest.emblem == GuildEmblem{2, 40, {473, 673, 71}, 0}));
    CHECK_EQ(asked(cape), size_t{1});
    const std::string said = manifest_to_json(r.manifest).dump();
    CHECK(said.find("Made Up") == std::string::npos && said.find(guild) == std::string::npos);
    CHECK_FALSE(fetch_character(o, "Test Character", std::nullopt, a, false).manifest.emblem.any());   // turned off
    CHECK_EQ(asked(off), size_t{0});
    gone.routes.erase(at);
    CHECK_FALSE(fetch_character(g, "Test Character", std::nullopt, a).manifest.emblem.any());   // no answer: the rest is there
}

CM_TEST(fetch, worn_infusions_leaves_out_what_does_not_show) {
    EquipmentTab t;
    const auto put = [&](const char* slot, std::vector<uint32_t> ids) {
        EquipmentEntry e;
        e.slot = slot;
        e.infusions = std::move(ids);
        t.equipment.push_back(e);
    };
    put("HelmAquatic", {1}), put("Coat", {5, 6}), put("WeaponA1", {7}), put("WeaponB1", {2}), put("WeaponAquaticA", {3}), put("Ring1", {5, 8});
    CHECK(worn_infusions(t) == std::vector<uint32_t>({5, 6, 7, 8}));
}

CM_TEST(fetch, fetch_missing_tab_throws) {
    FakeAssets a;
    FakeHttpClient f = fetch_client();
    Gw2Api api(f, "KEY");
    bool threw = false;
    try {
        fetch_character(api, "Test Character", 99, a);
    } catch (const ApiError& e) {
        threw = true;
        CHECK(std::string(e.what()).find("no equipment tab 99") != std::string::npos);
    }
    CHECK(threw);
}

CM_TEST(resolver, dye_slot_index_survives_null_slots) {
    FakeAssets a;
    a.skins[10] = {111};
    ApiSkin s;
    s.id = 10;
    s.dye_default = {DyeSlot{5, "cloth"}, std::nullopt, DyeSlot{7, "metal"}};
    auto m = resolve_character(core(), one(entry(7, 10)), {}, {{10, s}}, {}, a);
    const auto& d = only_piece(m).dyes;
    CHECK_EQ(d.size(), size_t{2});
    CHECK_EQ(d[0].slot, 0);
    CHECK_EQ(d[1].slot, 2);  // metal is dye channel 2, not 1
    CHECK_EQ(d[1].material, std::string("metal"));
}

CM_TEST(resolver, piece_carries_token_type_and_shift) {
    FakeAssets a;
    a.skins[10] = {111};
    a.tokens[10] = 0x00000348C28A32A3ull;
    ApiSkin s;
    s.id = 10;
    s.type = "Armor";
    s.dye_default = {DyeSlot{5, "cloth"}};
    ApiColor c = color(5, {1, 2, 3}, {4, 5, 6});
    c.shift["cloth"] = DyeShift{15, 1.25f, 38, 0.28125f, 1.44531f};
    auto m = resolve_character(core(), one(entry(7, 10)), {}, {{10, s}}, {{5, c}}, a);
    const ManifestPiece& p = only_piece(m);
    CHECK_EQ(p.skin_token, 0x00000348C28A32A3ull);
    CHECK_EQ(p.skin_type, std::string("Armor"));
    CHECK(p.dyes[0].shift.has_value());
    CHECK_NEAR(p.dyes[0].shift->contrast, 1.25, 1e-6);
}
