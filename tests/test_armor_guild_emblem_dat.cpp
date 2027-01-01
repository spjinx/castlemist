/// @file
/// @brief Whole characters of the real Gw2.dat with a guild emblem: guild armor, a cape and a shield on
///        several races, in the view and in a .glb.

#include "test_framework.h"

#include "armor_real_data.h"

#include "castlemist/character/fetch.h"
#include "castlemist/character/guild_emblem.h"
#include "castlemist/character/resolver.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/guild_emblem.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace cmap = castlemist::cmap;
namespace ch = castlemist::character;
namespace rp = castlemist::ripper;

namespace {

ch::ManifestPiece worn(const char* slot, uint32_t skin, const char* type) {
    ch::ManifestPiece p;
    p.slot = slot;
    p.skin_id = skin;
    p.skin_type = type;
    const ch::CmapAssetLookup look;
    p.skin_token = look.skin_token(skin);
    p.file_ids = look.skin_assets(skin);
    p.status = ch::PieceStatus::Ok;
    return p;
}

ch::CharacterManifest guild_member(const char* race, const char* gender, uint32_t chest) {
    ch::CharacterManifest m;
    m.name = "Made Up";
    m.race = race;
    m.gender = gender;
    m.pieces = {worn("Coat", chest, "Armor"), worn("Backpack", 9051, "Back"), worn("WeaponA2", 4548, "Weapon")};
    m.emblem = {2, 40, {473, 673, 71}, 0};
    return m;
}

size_t emblem_meshes(const ModelPreview& m) {
    return static_cast<size_t>(std::count_if(m.meshes.begin(), m.meshes.end(), [&](const ModelMeshCPU& x) {
        return x.materialIndex < m.materials.size() && m.materials[x.materialIndex].overlay;
    }));
}

} // namespace

CM_TEST(armor_guild_emblem, a_composer_keeps_nothing_of_the_last_emblem) {
    const castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    rp::CharacterComposer composer;
    rp::AssemblyOptions o;
    o.game_materials = o.keep_covered_body = true;
    ch::CharacterManifest m = guild_member("Human", "Male", 1484);
    const auto made = [&](const ch::GuildEmblem& e) {
        ModelPreview out;
        m.emblem = e;
        CHECK_EQ(composer.compose(m, rd.dat_path, out, o).error, std::string());
        return out;
    };
    const auto emblem_of = [](const ModelPreview& p) {
        for (const ModelMaterialCPU& x : p.materials)
            if (x.overlay) return p.textures[static_cast<size_t>(x.surfaceTex)].rgba;
        return std::vector<uint8_t>{};
    };
    const ModelPreview none = made({}), one = made({2, 40, {473, 673, 71}, 0}), two = made({3, 12, {71, 473, 673}, 0}), off = made({});
    CHECK_EQ(emblem_meshes(none) + emblem_meshes(off), size_t{0});
    CHECK_EQ(emblem_meshes(one), emblem_meshes(two));
    CHECK(emblem_of(one) != emblem_of(two));
    CHECK_EQ(off.textures.size(), none.textures.size());
}

CM_TEST(armor_guild_emblem, a_glb_has_it_as_a_see_through_sheet) {
    const castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("cm_emblem_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".glb");
    const rp::AssemblyReport r = rp::assemble_character(guild_member("Norn", "Male", 794), rd.dat_path, file.string());
    CHECK_EQ(r.error, std::string());
    std::ifstream f(file, std::ios::binary);
    std::vector<char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    std::error_code ec;
    std::filesystem::remove(file, ec);
    CHECK(d.size() > 20);
    if (d.size() <= 20) return;
    uint32_t len = 0;
    std::memcpy(&len, d.data() + 12, 4);
    const nlohmann::json j = nlohmann::json::parse(d.begin() + 20, d.begin() + 20 + len, nullptr, false);
    size_t sheets = 0;
    for (const auto& m : j["materials"])
        if (m.value("name", "").find("GuildEmblem") != std::string::npos) {
            ++sheets;
            CHECK_EQ(m.value("alphaMode", ""), std::string("BLEND"));
            CHECK_FALSE(m.value("doubleSided", false));
        }
    CHECK_EQ(sheets, size_t{3});
}

CM_TEST(armor_guild_emblem, every_race_shows_it_on_chest_cape_and_shield) {
    const castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    struct Case {
        const char *race, *gender;
        uint32_t chest;
        bool on_chest = true;
    };
    // The charr's own model of 795 has the slot, but all of its UVs are one point beside the emblem: nothing shows.
    for (const Case& c : {Case{"Human", "Male", 1484}, Case{"Asura", "Female", 794}, Case{"Charr", "Male", 1484}, Case{"Charr", "Male", 795, false},
                          Case{"Norn", "Female", 795}, Case{"Sylvari", "Male", 794}}) {
        const std::string who = std::string(c.race) + " " + c.gender;
        const ch::CharacterManifest m = guild_member(c.race, c.gender, c.chest);
        CHECK(ch::shows_guild_emblem(m));
        rp::AssemblyOptions o;
        o.game_materials = o.keep_covered_body = true;
        ModelPreview with, without;
        const rp::AssemblyReport r = rp::assemble_character_model(m, rd.dat_path, with, o);
        CHECK_EQ(r.error, std::string());
        std::vector<std::string> on = r.emblem_on;
        std::sort(on.begin(), on.end());
        std::string said = who;
        for (const std::string& s : on) said += " " + s;
        CHECK_EQ(said, who + (c.on_chest ? " Backpack Coat WeaponA2" : " Backpack WeaponA2"));
        ch::CharacterManifest plain = m;
        plain.emblem = {};
        CHECK(rp::assemble_character_model(plain, rd.dat_path, without, o).ok);
        CHECK_EQ(emblem_meshes(without), size_t{0});
        CHECK(emblem_meshes(with) >= (c.on_chest ? size_t{3} : size_t{2}));
        CHECK_EQ(with.meshes.size(), without.meshes.size() + emblem_meshes(with));
        // The dyes of the skins, and all else on the character, are as they were.
        std::vector<const std::vector<uint8_t>*> had;
        for (const ModelTextureCPU& t : with.textures) had.push_back(&t.rgba);
        int changed = 0;
        for (const ModelTextureCPU& t : without.textures)
            if (std::none_of(had.begin(), had.end(), [&](const auto* px) { return *px == t.rgba; })) ++changed;
        CHECK_EQ(who + " " + std::to_string(changed), who + " 0");
    }
}
