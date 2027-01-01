/// @file
/// @brief An NPC's clothes on a player's character (armor/npc_look.h), on made-up pieces and dyes.

#include "armor_dress_world.h"
#include "test_framework.h"

#include "castlemist/armor/npc_look.h"

#include <algorithm>
#include <string>
#include <vector>

namespace ar = castlemist::armor;
namespace ch = castlemist::character;
using castlemist::composite::CompositeFileData;

namespace {

ch::DyeShift shift(float brightness, float hue) {
    ch::DyeShift s;
    s.brightness = brightness, s.contrast = 1, s.hue = hue, s.saturation = 0.5f, s.lightness = 1;
    return s;
}

/// A second race that has the coat 100 with other materials, but no helm 110. Token 500 is a coat of NPCs
/// alone, with the mesh of 100; 501 a helm of NPCs alone; 900 and 901 are the outfit 17.
struct World : dress_world::World {
    ar::PieceIndex index;
    World() {
        auto& human = comp.races[0];
        const auto npc_piece = [&](uint64_t token, uint8_t type, uint32_t mesh) {
            CompositeFileData fd = human.file_data[100];
            fd.token = token, fd.type = type, fd.mesh_base = mesh;
            human.file_data[token] = fd;
        };
        npc_piece(500, 9, human.file_data[100].mesh_base), npc_piece(501, 11, 7001);
        for (const auto& [token, fd] : human.file_data) human.file_data_entries.push_back(fd);
        castlemist::composite::CompositeRace norn;
        norn.name = "NornMale";
        CompositeFileData coat = human.file_data[100];
        coat.mesh_base = 6100, coat.dye_flags = 2u;   // channel 0 is metal here, channel 1 cloth
        norn.file_data[100] = coat;
        CompositeFileData outfit = human.file_data[900];
        outfit.mesh_base = 6900;
        norn.file_data[900] = outfit;
        norn.file_data_entries = {coat, outfit};
        comp.races.push_back(norn);
        source.outfit_name = [](uint32_t id) { return id == 17 ? std::string("Test Outfit") : std::string(); };
        source.dye = [this](uint32_t color, int channel, int material) -> std::optional<ch::ManifestDye> {
            for (const auto& d : index.dyes)
                if (d.id == color) {
                    ch::ManifestDye out;
                    out.slot = channel, out.color_id = color, out.known = true, out.shift = d.shifts[(size_t)material];
                    out.material = material == 2 ? "metal" : "cloth";
                    return out;
                }
            return std::nullopt;
        };
        index.skins = {{100, {100}}, {101, {101}}, {110, {100, 110}}};   // 100 is a coat: no helm
        index.outfits = {{900, {17}}, {901, {17}}};
        index.dyes = {{31, {shift(10, 90), shift(11, 90), shift(12, 90), shift(13, 90)}},
                      {32, {shift(-40, 180), shift(-41, 180), shift(-42, 180), shift(-43, 180)}}};
    }
};

ch::CharacterManifest body(const char* race = "Human", const char* gender = "Female") {
    ch::CharacterManifest m;
    m.race = race, m.gender = gender, m.infusion = 0;
    return m;
}
ch::ManifestPiece armor(const char* slot, uint64_t token, std::vector<ch::DyeShift> dyes = {}) {
    ch::ManifestPiece p;
    p.slot = slot, p.skin_type = "Armor", p.skin_token = token, p.skin_name = "token";
    for (size_t i = 0; i < dyes.size(); ++i) {
        ch::ManifestDye d;
        d.slot = static_cast<int>(i), d.known = true, d.shift = dyes[i];
        p.dyes.push_back(d);
    }
    return p;
}
const ch::ManifestPiece* at(const ch::CharacterManifest& m, const char* slot) {
    for (const ch::ManifestPiece& p : m.pieces)
        if (p.slot == slot) return &p;
    return nullptr;
}

}  // namespace

CM_TEST(armor_npc_look, a_players_piece_gets_its_skin_and_its_dyes) {
    World w;
    auto npc = body();
    // As a look stores it: in bytes, so a little off the dye's own numbers.
    npc.pieces = {armor("Coat", 100, {shift(10.2f, 90.4f), shift(77, 5)}), armor("Helm", 110)};
    const auto worn = ar::wear_npc_look(npc, body(), w.index, w.source);
    CHECK_EQ(worn.words(), std::string());
    const auto* coat = at(worn.manifest, "Coat");
    const auto* helm = at(worn.manifest, "Helm");
    CHECK(coat && helm);
    if (!coat || !helm) return;
    CHECK_EQ(coat->skin_id, 100u);
    CHECK_EQ(coat->skin_name, std::string("Skin 100"));
    CHECK(coat->file_ids == (std::vector<uint32_t>{5100}));
    CHECK_EQ(coat->dyes.size(), size_t{2});
    CHECK_EQ(coat->dyes[0].color_id, 31u);
    CHECK_EQ(coat->dyes[1].color_id, 0u);   // no dye of players: the color stays as it is
    CHECK_EQ(coat->dyes[1].shift->brightness, 77.0f);
    CHECK_EQ(helm->skin_id, 110u);   // not the coat with the same token
}

CM_TEST(armor_npc_look, another_race_wears_its_own_model_in_the_same_dye) {
    World w;
    auto npc = body();
    npc.pieces = {armor("Coat", 100, {shift(10, 90)}), armor("Helm", 110), armor("Gloves", 777)};
    const auto worn = ar::wear_npc_look(npc, body("Norn", "Male"), w.index, w.source);
    CHECK_EQ(worn.manifest.race, std::string("Norn"));
    CHECK_EQ(worn.manifest.pieces.size(), size_t{1});
    const auto* coat = at(worn.manifest, "Coat");
    if (coat) {
        CHECK(coat->file_ids == (std::vector<uint32_t>{6100}));
        CHECK_EQ(coat->dyes.at(0).color_id, 31u);
        CHECK_EQ(coat->dyes.at(0).shift->brightness, 12.0f);   // on metal, as this race's coat is
    }
    std::printf("  %s\n", worn.words().c_str());
    CHECK_EQ(worn.left_out.size(), size_t{2});
    CHECK_EQ(worn.words(), std::string("Not made for Norn Male: helm (Skin 110). Only NPCs have these, and not for Norn Male: gloves."));
    // Back on a human the helm is there again; a slot that has something now keeps it.
    CHECK_EQ(worn.kept.size(), size_t{2});
    const auto back = ar::wear_on_race(worn.manifest, worn.outfit, worn.kept, body(), w.index, w.source);
    CHECK(at(back.manifest, "Helm") && at(back.manifest, "Helm")->skin_id == 110u);
    auto changed = worn.manifest;
    changed.pieces.push_back(armor("Helm", 111));
    CHECK(at(ar::wear_on_race(changed, {}, worn.kept, body(), w.index, w.source).manifest, "Helm") == nullptr);
}

CM_TEST(armor_npc_look, a_piece_only_npcs_have_goes_on_and_is_named) {
    World w;
    auto npc = body();
    npc.pieces = {armor("Coat", 500), armor("Helm", 501)};
    const auto worn = ar::wear_npc_look(npc, body(), w.index, w.source);
    CHECK_EQ(worn.manifest.pieces.size(), size_t{2});
    CHECK_EQ(worn.manifest.pieces[0].skin_id, 0u);
    CHECK_EQ(worn.manifest.pieces[0].skin_token, uint64_t{500});
    CHECK_EQ(worn.words(), std::string("Only NPCs have: chest (same shape as Skin 100), helm."));
}

CM_TEST(armor_npc_look, a_whole_outfit_is_worn_as_one) {
    World w;
    auto npc = body();
    npc.pieces = {armor("Coat", 900, {shift(10, 90)}), armor("Helm", 901)};
    auto worn = ar::wear_npc_look(npc, body("Norn", "Male"), w.index, w.source);
    CHECK_EQ(worn.words(), std::string());
    CHECK_EQ(worn.outfit.id, 17u);
    CHECK(worn.outfit.helm);
    CHECK(worn.manifest.pieces.empty());
    CHECK_EQ(worn.outfit.dyes.at("Coat").at(0).color_id, 31u);
    npc.pieces.pop_back();   // without its headgear
    worn = ar::wear_npc_look(npc, body(), w.index, w.source);
    CHECK_EQ(worn.outfit.id, 17u);
    CHECK_FALSE(worn.outfit.helm);
    // With a helm of its own it is no outfit, but its coat goes on all the same.
    npc.pieces.push_back(armor("Helm", 110));
    worn = ar::wear_npc_look(npc, body(), w.index, w.source);
    CHECK_EQ(worn.outfit.id, 0u);
    CHECK_EQ(worn.manifest.pieces.size(), size_t{2});
    CHECK_EQ(worn.words(), std::string("Players have these only in an outfit: chest (Test Outfit)."));
}

CM_TEST(armor_npc_look, weapons_go_along_and_the_infusion_is_the_bodys) {
    World w;
    auto npc = body();
    ch::ManifestPiece sword;
    sword.slot = "WeaponA1", sword.skin_type = "Weapon", sword.skin_id = 200, sword.file_ids = {2000};
    npc.pieces = {sword};
    auto on = body("Norn", "Male");
    on.infusion = 5;
    on.pieces = {armor("Coat", 100)};
    const auto worn = ar::wear_npc_look(npc, on, w.index, w.source);
    CHECK_EQ(worn.manifest.infusion, 5u);
    CHECK_EQ(worn.manifest.pieces.size(), size_t{1});   // what was worn goes
    CHECK_EQ(worn.manifest.pieces.at(0).skin_id, 200u);
}

CM_TEST(armor_npc_look, a_color_that_is_no_dye_gets_the_nearest_for_a_link) {
    World w;
    auto worn = body();
    worn.pieces = {armor("Coat", 100, {shift(-38, 178)})};
    ch::WornOutfit outfit;
    CHECK(ar::name_dyes(worn, outfit, w.index, w.source));
    CHECK_EQ(worn.pieces[0].dyes[0].color_id, 32u);
    worn.pieces = {armor("Coat", 100, {shift(10, 90)})};
    CHECK_FALSE(ar::name_dyes(worn, outfit, w.index, w.source));   // exactly that dye
    CHECK_EQ(worn.pieces[0].dyes[0].color_id, 31u);
}
