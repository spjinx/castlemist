/// @file
/// @brief An armor set dressed on a race body (castlemist::armor::set_assembly): the manifest and
///        options on synthetic sets, and, with GW2_TEST_DAT + GW2_TEST_INDEX_DB, Draconic heavy on
///        a human male written as one .glb and read back.

#include "test_framework.h"

#include "armor_real_data.h"

#include "castlemist/armor/set_assembly.h"
#include "castlemist/ripper/character_export.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace ar = castlemist::armor;
namespace cmap = castlemist::cmap;
namespace ch = castlemist::character;
namespace rp = castlemist::ripper;

namespace {

ar::Piece piece(uint32_t id, const std::string& name, uint64_t token) {
    ar::Piece p;
    p.skin_id = id;
    p.name = name;
    p.code = ar::token_code(token);
    p.token = token;
    return p;
}

/// A heavy set: helm 1 (alternate 11), coat 2 (default dyes 67, 19), boots 3 with no model,
/// aquatic helm 4.
ar::ArmorSet test_set() {
    ar::ArmorSet s;
    s.key = "test.h";
    s.display_name = "Test";
    s.weight = ar::Heavy;
    ar::SetSlot helm{ar::Helm, piece(1, "Test Helm", 0x101), {piece(11, "", 0x111)}};
    ar::SetSlot coat{ar::Coat, piece(2, "Test Coat", 0x102), {}};
    coat.primary.default_dyes = {67, 19, 0, 0};
    ar::SetSlot boots{ar::Boots, piece(3, "Test Boots", 0), {}};
    ar::SetSlot aquatic{ar::HelmAquatic, piece(4, "Test Breather", 0x104), {}};
    s.slots = {helm, coat, boots, aquatic};
    return s;
}

const ch::ManifestPiece* find(const ch::CharacterManifest& m, const std::string& slot) {
    for (const ch::ManifestPiece& p : m.pieces)
        if (p.slot == slot) return &p;
    return nullptr;
}

/// The JSON chunk of a .glb file; null when it is not one.
nlohmann::json glb_json(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    std::vector<char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint32_t head[5] = {};
    if (d.size() < 20) return nullptr;
    std::memcpy(head, d.data(), 20);
    if (head[0] != 0x46546C67u || head[1] != 2 || head[2] != d.size() || head[4] != 0x4E4F534Au || 20 + size_t{head[3]} > d.size())
        return nullptr;
    return nlohmann::json::parse(d.begin() + 20, d.begin() + 20 + head[3], nullptr, false);
}

}  // namespace

CM_TEST(armor_set_assembly, a_set_becomes_a_manifest_of_armor_pieces) {
    const ar::SetAssembly as = ar::set_assembly(test_set(), {});
    const ch::CharacterManifest& m = as.manifest;
    CHECK_EQ(m.race, std::string("Human"));
    CHECK_EQ(m.gender, std::string("Male"));
    CHECK_EQ(m.name, std::string("Test (Heavy)"));
    CHECK_EQ(m.pieces.size(), size_t{2});  // the boots have no model, the aquatic helm was not asked for
    CHECK(as.missing == std::vector<std::string>{"Boots: no model"});
    const ch::ManifestPiece* helm = find(m, "Helm");
    CHECK(helm != nullptr);
    if (helm) {
        CHECK_EQ(helm->skin_id, 1u);
        CHECK_EQ(helm->skin_name, std::string("Test Helm"));
        CHECK_EQ(helm->skin_type, std::string("Armor"));
        CHECK_EQ(helm->weight_class, std::string("Heavy"));
        CHECK_EQ(helm->skin_token, uint64_t{0x101});
        CHECK(helm->status == ch::PieceStatus::Ok);
        CHECK_EQ(helm->dyes.size(), size_t{4});
    }
    CHECK(as.options.weapons == rp::WeaponPlacement::None);
    CHECK(as.options.keep_covered_body);  // body meshes under armor are kept (UV discard), never dropped
    CHECK_FALSE(as.options.aquatic);
    CHECK_EQ(as.options.face, 0);
    CHECK_EQ(as.options.hair, 0);
    CHECK_EQ(as.options.physique, -1);
}

CM_TEST(armor_set_assembly, a_variant_sets_every_slot_its_name_and_its_dyes) {
    // Review 2026-12-21: a Norn got "Adept" in Adept's dyes from the shared cultural set.
    ar::ArmorSet s;
    s.key = "cultlab.l";
    s.display_name = "Adept";
    s.weight = ar::Light;
    auto slot = [](uint8_t which, uint32_t adept, uint32_t sheep, uint64_t token) {
        ar::SetSlot sl{which, piece(adept, "Adept", token), {piece(sheep, "Sheepskin", token)}};
        sl.primary.default_dyes = {1, 1, 1, 1};
        sl.primary.races = castlemist::cmap::kRaceAsura;
        sl.alternates[0].default_dyes = {19, 19, 107, 1};
        sl.alternates[0].races = castlemist::cmap::kRaceNorn;
        return sl;
    };
    s.slots = {slot(ar::Helm, 263, 428, 0x101), slot(ar::Coat, 273, 438, 0x102), slot(ar::Boots, 289, 454, 0x103)};
    s.variants = {{"Adept", {263, 273, 289}, castlemist::cmap::kRaceAsura},
                  {"Sheepskin", {428, 438, 454}, castlemist::cmap::kRaceNorn}};

    ar::SetRequest req;
    req.race = "Norn";  // no variant asked for: the one made for the race
    ar::SetAssembly as = ar::set_assembly(s, req);
    CHECK_EQ(as.variant, std::string("Sheepskin"));
    CHECK_EQ(as.manifest.name, std::string("Sheepskin (Light)"));
    CHECK_EQ(as.manifest.pieces.size(), size_t{3});
    for (const ch::ManifestPiece& p : as.manifest.pieces) CHECK_EQ(p.skin_name, std::string("Sheepskin"));
    CHECK(find(as.manifest, "Helm") && find(as.manifest, "Helm")->skin_id == 428);
    CHECK(find(as.manifest, "Coat") && find(as.manifest, "Coat")->skin_id == 438);
    CHECK(find(as.manifest, "Boots") && find(as.manifest, "Boots")->skin_id == 454);
    // Each piece is dyed from its own skin's defaults (the colours need a content map: the
    // live-game test below checks them on the manifest).
    const auto dyes = ar::default_dye_choices(s.slots[0].alternates[0]);  // kept: CHECK_EQ holds references
    CHECK_EQ(dyes[2].color_id, 107u);
    CHECK(as.missing.empty());

    req.race = "Asura";
    as = ar::set_assembly(s, req);
    CHECK_EQ(as.variant, std::string("Adept"));
    CHECK(find(as.manifest, "Helm") && find(as.manifest, "Helm")->skin_id == 263);

    req.variant = "sheepskin";  // asked for: every slot, whatever the race
    req.choices[ar::Coat] = 273;  // one slot chosen by hand still wins
    as = ar::set_assembly(s, req);
    CHECK_EQ(as.manifest.name, std::string("Sheepskin (Light)"));
    CHECK(find(as.manifest, "Helm") && find(as.manifest, "Helm")->skin_id == 428);
    CHECK(find(as.manifest, "Coat") && find(as.manifest, "Coat")->skin_id == 273);
    CHECK(find(as.manifest, "Boots") && find(as.manifest, "Boots")->skin_id == 454);

    req = {};
    req.race = "Human";  // the data names no human variant: the set's first name
    as = ar::set_assembly(s, req);
    CHECK(as.variant.empty());
    CHECK_EQ(as.manifest.name, std::string("Adept (Light)"));
    req.variant = "Snapdragon";
    as = ar::set_assembly(s, req);
    CHECK(as.missing == std::vector<std::string>{"\"Snapdragon\" is not one of this set's names"});
}

CM_TEST(armor_set_assembly, each_channel_is_dyed_for_the_material_the_piece_is_made_of) {
    // Review 2026-12-22: every channel was dyed as cloth. The Composite's dye flags hold the
    // material, two bits a channel: 0 cloth, 1 leather, 2 metal, 3 fur.
    namespace cp = castlemist::composite;
    CHECK_EQ(ar::dye_material(0xE4, 0), 0);
    CHECK_EQ(ar::dye_material(0xE4, 1), 1);
    CHECK_EQ(ar::dye_material(0xE4, 2), 2);
    CHECK_EQ(ar::dye_material(0xE4, 3), 3);
    cp::Composite comp;
    cp::CompositeRace human, charr;
    human.name = "HumanMale";
    human.file_data[0x101].dye_flags = 0xAA;  // the helm: metal on every channel
    human.file_data[0x102].dye_flags = 0xE4;  // the coat: cloth, leather, metal, fur
    charr.name = "CharrMale";
    charr.file_data[0x101].dye_flags = 0x55;  // a charr's helm is leather
    comp.races = {human, charr};
    CHECK_EQ(ar::piece_dye_flags(comp, "HumanMale", 0x102), 0xE4u);
    CHECK_EQ(ar::piece_dye_flags(comp, "CharrMale", 0x102), 0u);

    // Default dyes: each piece's own flags.
    ar::SetAssembly as = ar::set_assembly(test_set(), {}, &comp);
    const ch::ManifestPiece* helm = find(as.manifest, "Helm");
    const ch::ManifestPiece* coat = find(as.manifest, "Coat");
    CHECK(helm && coat);
    if (!helm || !coat) return;
    for (int c = 0; c < 4; ++c) CHECK_EQ(helm->dyes[c].material, std::string("metal"));
    CHECK_EQ(coat->dyes[0].material, std::string("cloth"));
    CHECK_EQ(coat->dyes[1].material, std::string("leather"));
    CHECK_EQ(coat->dyes[2].material, std::string("metal"));
    CHECK_EQ(coat->dyes[3].material, std::string("fur"));

    // One dye for the set: "auto" is the default, and a material asked for wins on its channel.
    ar::SetRequest req;
    std::array<ar::SetDye, 4> dyes{};
    CHECK_EQ(dyes[0].material, ar::kDyeMaterialAuto);
    dyes[0].color_id = 673;
    dyes[3] = {5, 0};  // cloth, asked for
    req.dyes = dyes;
    as = ar::set_assembly(test_set(), req, &comp);
    helm = find(as.manifest, "Helm");
    coat = find(as.manifest, "Coat");
    CHECK(helm && coat);
    if (!helm || !coat) return;
    CHECK_EQ(helm->dyes[0].material, std::string("metal"));
    CHECK_EQ(coat->dyes[0].material, std::string("cloth"));
    CHECK_EQ(coat->dyes[1].material, std::string("leather"));
    CHECK_EQ(coat->dyes[3].material, std::string("cloth"));
    CHECK_EQ(helm->dyes[3].material, std::string("cloth"));

    req.race = "Charr";  // the material is the race's piece's
    as = ar::set_assembly(test_set(), req, &comp);
    helm = find(as.manifest, "Helm");
    CHECK(helm != nullptr);
    if (helm) CHECK_EQ(helm->dyes[0].material, std::string("leather"));
    // Without a Composite the flags are unknown: cloth.
    as = ar::set_assembly(test_set(), {});
    CHECK_EQ(find(as.manifest, "Helm")->dyes[0].material, std::string("cloth"));
}

CM_TEST(armor_set_assembly, a_race_wears_its_own_piece_with_or_without_names) {
    // Review 2026-12-22: a charr in "Magus" wore the sylvari Dryad Helm, because Magus has no
    // helm by that name; and with no names at all a norn wore the asura skins.
    namespace cm = castlemist::cmap;
    auto slot = [](uint8_t which, uint32_t first, uint64_t token) {
        ar::SetSlot sl{which, piece(first, "", token), {piece(first + 1, "", token), piece(first + 2, "", token)}};
        sl.primary.races = cm::kRaceSylvari;
        sl.alternates[0].races = cm::kRaceAsura;
        sl.alternates[1].races = cm::kRaceCharr;
        return sl;
    };
    ar::ArmorSet s;
    s.key = "cultlad.l";
    s.weight = ar::Light;
    s.slots = {slot(ar::Helm, 10, 0x101), slot(ar::Coat, 20, 0x102)};

    ar::SetRequest req;  // no names, so no variants: the race still decides
    req.race = "Charr";
    ar::SetAssembly as = ar::set_assembly(s, req);
    CHECK(find(as.manifest, "Helm") && find(as.manifest, "Helm")->skin_id == 12);
    CHECK(find(as.manifest, "Coat") && find(as.manifest, "Coat")->skin_id == 22);
    req.race = "Sylvari";
    as = ar::set_assembly(s, req);
    CHECK(find(as.manifest, "Helm") && find(as.manifest, "Helm")->skin_id == 10);
    req.race = "Human";  // no piece is marked for humans: the set's first
    as = ar::set_assembly(s, req);
    CHECK(find(as.manifest, "Helm") && find(as.manifest, "Helm")->skin_id == 10);

    // With names: "Magus" has a coat by that name but no helm.
    s.variants = {{"Dryad", {10, 20}, cm::kRaceSylvari}, {"Magus", {0, 22}, cm::kRaceCharr}};
    req.race = "Charr";
    as = ar::set_assembly(s, req);
    CHECK_EQ(as.variant, std::string("Magus"));
    CHECK(find(as.manifest, "Helm") && find(as.manifest, "Helm")->skin_id == 12);
    CHECK(find(as.manifest, "Coat") && find(as.manifest, "Coat")->skin_id == 22);
    req.race = "Asura";
    req.variant = "Dryad";  // a name asked for is kept, whatever the race
    as = ar::set_assembly(s, req);
    CHECK(find(as.manifest, "Helm") && find(as.manifest, "Helm")->skin_id == 10);
}

CM_TEST(armor_set_assembly, covered_body_meshes_get_names_of_their_own) {
    ModelPreview model;
    auto mesh = [&](const char* name, const char* part, const char* under, bool covered) {
        ModelMeshCPU m;
        m.meshName = name;
        m.uvDiscarded = covered;
        if (part) m.partNote = MeshPartNote{part, under, "", {1, 0}};
        model.meshes.push_back(std::move(m));
    };
    mesh("Body", "body chest", "Coat", true);
    mesh("Body", "body chest", "Coat", true);
    mesh("Body", "undergarment top", "Coat", true);
    mesh("Body", nullptr, "", false);  // the head: in view, untouched
    mesh("Coat", nullptr, "", false);
    const std::vector<std::string> names = ar::name_covered_body(model);
    CHECK(names == (std::vector<std::string>{"Body_Chest", "Undergarment_Top"}));
    CHECK_EQ(model.meshes[0].meshName, std::string("Body_Chest"));
    CHECK_EQ(model.meshes[2].meshName, std::string("Undergarment_Top"));
    CHECK_EQ(model.meshes[3].meshName, std::string("Body"));
    CHECK_EQ(model.meshes[4].meshName, std::string("Coat"));
}

CM_TEST(armor_set_assembly, race_and_gender_names_are_normalised) {
    CHECK_EQ(ar::race_name("sylvari"), std::string("Sylvari"));
    CHECK_EQ(ar::race_name("CHARR"), std::string("Charr"));
    CHECK(ar::race_name("tengu").empty());
    CHECK_EQ(ar::gender_name("female"), std::string("Female"));
    CHECK(ar::gender_name("x").empty());
    ar::SetRequest req;
    req.race = "norn";
    req.gender = "FEMALE";
    const ar::SetAssembly as = ar::set_assembly(test_set(), req);
    CHECK_EQ(as.manifest.race, std::string("Norn"));
    CHECK_EQ(as.manifest.gender, std::string("Female"));
}

CM_TEST(armor_set_assembly, one_dye_choice_goes_to_every_piece) {
    ar::SetRequest req;
    req.dyes = std::array<ar::SetDye, 4>{{{673, 2}, {1, 2}, {2, 0}, {3, 3}}};
    const ar::SetAssembly as = ar::set_assembly(test_set(), req);
    CHECK_EQ(as.manifest.pieces.size(), size_t{2});
    for (const ch::ManifestPiece& p : as.manifest.pieces) {
        CHECK_EQ(p.dyes.size(), size_t{4});
        if (p.dyes.size() != 4) continue;
        CHECK_EQ(p.dyes[0].material, std::string("metal"));
        CHECK_EQ(p.dyes[2].material, std::string("cloth"));
        CHECK_EQ(p.dyes[3].material, std::string("fur"));
        for (int c = 0; c < 4; ++c) CHECK_EQ(p.dyes[c].slot, c);
    }
    // Without a request each piece keeps its own default dyes; none = Dye Remover.
    const ar::ArmorSet set = test_set();
    const auto coat = ar::default_dye_choices(set.slot(ar::Coat)->primary);
    CHECK_EQ(coat[0].color_id, 67u);
    CHECK_EQ(coat[1].color_id, 19u);
    CHECK_EQ(coat[2].color_id, uint32_t{rp::kDyeRemover});
    CHECK_EQ(coat[0].material, 0);
}

CM_TEST(armor_set_assembly, a_channel_can_keep_the_pieces_own_dye) {
    // One dye picked for the set, three channels left alone: those stay as with no request at
    // all, on the material the piece has there.
    namespace cp = castlemist::composite;
    cp::Composite comp;
    cp::CompositeRace human;
    human.name = "HumanMale";
    human.file_data[0x101].mask_dye = {9, 0, 0, 0};
    human.file_data[0x102].mask_dye = {9, 0, 9, 0};
    human.file_data[0x102].dye_flags = 0xE4;
    human.file_data[0x103].mask_dye = {9, 9, 0, 0};
    human.file_data[0x103].flags = cp::kSkinColorChannel;   // its first channel is the skin's, not a dye's
    comp.races = {human};
    CHECK_EQ(int{ar::piece_dye_channels(comp, "HumanMale", 0x103)}, 2);
    CHECK_EQ(int{ar::piece_dye_channels(comp, "HumanMale", 0x101)}, 1);
    CHECK_EQ(int{ar::piece_dye_channels(comp, "HumanMale", 0x102)}, 5);
    CHECK_EQ(int{ar::piece_dye_channels(comp, "CharrMale", 0x102)}, 0);
    ar::SetRequest req;
    std::array<ar::SetDye, 4> dyes{};
    for (ar::SetDye& d : dyes) d = {ar::kDyeOwn, 3};  // the material goes with the dye: ignored
    dyes[0] = {673, 3};
    req.dyes = dyes;
    const ar::SetAssembly own = ar::set_assembly(test_set(), {}, &comp), as = ar::set_assembly(test_set(), req, &comp);
    const ch::ManifestPiece *a = find(own.manifest, "Coat"), *b = find(as.manifest, "Coat");
    CHECK(a && b);
    if (!a || !b) return;
    CHECK_EQ(b->dyes[0].material, std::string("fur"));
    for (int c = 1; c < 4; ++c) {
        CHECK_EQ(b->dyes[c].material, a->dyes[c].material);
        CHECK_EQ(b->dyes[c].color_id, a->dyes[c].color_id);
    }
}

CM_TEST(armor_set_assembly, an_alternate_and_the_aquatic_helm_can_be_chosen) {
    ar::SetRequest req;
    req.choices[ar::Helm] = 11;
    req.choices[ar::Coat] = 999;  // not in the set
    req.aquatic = true;
    const ar::SetAssembly as = ar::set_assembly(test_set(), req);
    const ch::ManifestPiece* helm = find(as.manifest, "Helm");
    CHECK(helm && helm->skin_id == 11);
    if (helm) CHECK_EQ(helm->skin_name, ar::token_code(0x111));  // unnamed: its internal name
    const ch::ManifestPiece* coat = find(as.manifest, "Coat");
    CHECK(coat && coat->skin_id == 2);
    CHECK(find(as.manifest, "HelmAquatic") != nullptr);
    CHECK(as.options.aquatic);
    CHECK_EQ(as.missing.size(), size_t{2});
    if (as.missing.size() == 2) CHECK_EQ(as.missing[0], std::string("Coat: skin 999 is not one of this set's pieces"));
}

CM_TEST(armor_set_assembly, a_piece_the_race_has_no_model_for_is_left_off) {
    namespace cp = castlemist::composite;
    cp::Composite comp;
    cp::CompositeRace human, charr;
    human.name = "HumanMale";
    human.file_data[0x101].mesh_base = 5001;
    human.file_data[0x102].mesh_base = 5002;
    charr.name = "CharrMale";
    charr.file_data[0x101].mesh_base = 6001;
    comp.races = {human, charr};

    ar::SetAssembly as = ar::set_assembly(test_set(), {}, &comp);
    CHECK_EQ(as.manifest.pieces.size(), size_t{2});
    ar::SetRequest req;
    req.race = "charr";
    as = ar::set_assembly(test_set(), req, &comp);
    CHECK_EQ(as.manifest.pieces.size(), size_t{1});
    CHECK(find(as.manifest, "Helm") != nullptr);
    CHECK(as.missing == (std::vector<std::string>{"Coat: not made for Charr Male", "Boots: no model"}));
    req.race = "asura";  // not in this Composite at all
    as = ar::set_assembly(test_set(), req, &comp);
    CHECK(as.manifest.pieces.empty());

    CHECK_EQ(ar::piece_model(comp, "HumanMale", 0x102), 5002u);
    CHECK_EQ(ar::piece_model(comp, "CharrMale", 0x102), 0u);
    CHECK_EQ(ar::piece_model(comp, "CharrMale", 0x101), 6001u);
}

CM_TEST(armor_set_assembly, the_body_is_a_saved_look_or_the_default) {
    // A synthetic look store, in memory: no file is read.
    ch::LookStore store;
    ch::CharacterLook look;
    look.face = 3;
    look.hair = 12;
    look.beard = 2;
    look.physique = 5;
    store.set("Synthetic Norn", look);
    CHECK_FALSE(ar::saved_look(store, {}).has_value());
    CHECK_FALSE(ar::saved_look(store, {"Nobody"}).has_value());
    const auto found = ar::saved_look(store, {"Nobody", "Synthetic Norn"});
    CHECK(found.has_value());

    ar::SetRequest req;
    req.race = "Norn";
    req.look = found;
    ar::SetAssembly as = ar::set_assembly(test_set(), req);
    CHECK_EQ(as.options.face, 3);
    CHECK_EQ(as.options.hair, 12);
    CHECK_EQ(as.options.beard, 2);
    CHECK_EQ(as.options.physique, 5);
    req.physique = 1;  // the set page's body type wins over the look's
    as = ar::set_assembly(test_set(), req);
    CHECK_EQ(as.options.physique, 1);
    req.look.reset();
    as = ar::set_assembly(test_set(), req);
    CHECK_EQ(as.options.face, 0);
    CHECK_EQ(as.options.hair, 0);
    CHECK_EQ(as.options.beard, -1);
    CHECK_EQ(as.options.physique, 1);
}

// ---- the live game ----

CM_TEST(armor_set_assembly_dat, draconic_heavy_on_a_human_male_is_one_glb_with_six_pieces) {
    castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    const ar::ArmorSet* set = rd.catalogue.find("dragon.h");
    CHECK(set != nullptr);
    if (!set) return;
    Gw2Dat dat;
    load_dat_file(dat, rd.dat_path.c_str());
    std::string err;
    const auto comp = rp::load_composite(dat, &err);
    CHECK(comp.has_value());
    if (!comp) return;

    ar::SetRequest req;
    req.dyes = std::array<ar::SetDye, 4>{{{673, 2}, {1, 0}, {1, 0}, {1, 0}}};
    const ar::SetAssembly as = ar::set_assembly(*set, req, &*comp);
    CHECK(as.missing.empty());
    CHECK_EQ(as.manifest.pieces.size(), size_t{6});
    for (const ch::ManifestPiece& p : as.manifest.pieces) {
        CHECK(p.status == ch::PieceStatus::Ok);
        CHECK(!p.file_ids.empty());
        CHECK(ar::piece_model(*comp, "HumanMale", p.skin_token) != 0);
        CHECK(p.dyes.size() == 4 && p.dyes[0].color_id == 673 && p.dyes[0].shift.has_value());
    }

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "cm_test_armor_T28_draconic";
    std::filesystem::create_directories(dir);
    const std::filesystem::path glb = dir / "draconic.glb";
    std::vector<std::string> covered;
    const rp::AssemblyReport rep = ar::export_set_glb(as, rd.dat_path, glb.string(), &covered);
    CHECK(rep.ok);
    // Under a full set: the four body parts, the ears (the helm's hideFlags) and the bottom undergarment (a male has
    // no top). His first hair style is a scalp and no strands: nothing of it the helm covers.
    CHECK(covered == (std::vector<std::string>{"Body_Chest", "Body_Feet", "Body_Hands", "Body_Legs", "Ears", "Undergarment_Bottom"}));
    if (!rep.ok) std::printf("\n  %s\n", rep.error.c_str());
    std::map<std::string, std::string> status;
    for (const rp::AssemblyPart& p : rep.parts) status[p.name] = p.status + " " + p.reason;
    for (const char* slot : {"Helm", "Shoulders", "Coat", "Gloves", "Leggings", "Boots"})
        CHECK(status[slot].starts_with("used"));
    // The body under the armor is in the file, not dropped.
    CHECK(status["body chest"].starts_with("used") && status["body chest"].ends_with("under the Coat"));
    CHECK(status["undergarment bottom"].starts_with("used") && status["undergarment bottom"].ends_with("under the Leggings"));

    const nlohmann::json j = glb_json(glb);
    CHECK(j.is_object());
    if (j.is_object()) {
        std::map<std::string, int> nodes;  // mesh nodes by the piece they are named after
        std::map<std::string, std::string> under;  // covered body node -> the slot over it
        for (const auto& n : j["nodes"])
            if (n.contains("mesh") && n.contains("name")) {
                const std::string name = n["name"].get<std::string>();
                const std::string part = name.substr(0, name.rfind('_'));
                ++nodes[part];
                if (n.contains("extras") && n["extras"].contains("castlemist_covered_by")) {
                    under[part] = n["extras"]["castlemist_covered_by"].get<std::string>();
                    CHECK(n["extras"]["castlemist_uv_tile"].is_array());
                    CHECK(n["extras"].contains("castlemist_part"));
                }
            }
        for (const char* slot : {"Face", "Helm", "Shoulders", "Coat", "Gloves", "Leggings", "Boots"}) CHECK(nodes[slot] >= 1);
        // Each body mesh under the armor is a node of its own that says what covers it.
        CHECK_EQ(under["Body_Chest"], std::string("Coat"));
        CHECK_EQ(under["Body_Legs"], std::string("Leggings"));
        CHECK_EQ(under["Body_Hands"], std::string("Gloves"));
        CHECK_EQ(under["Body_Feet"], std::string("Boots"));
        CHECK_EQ(under["Undergarment_Bottom"], std::string("Leggings"));
        CHECK(j["skins"].size() == 1 && j["skins"][0]["joints"].size() > 100);
    }
    std::error_code ec;
    std::filesystem::remove(glb, ec);
    std::filesystem::remove(dir, ec);
}

CM_TEST(armor_set_assembly_dat, a_cultural_set_reports_the_pieces_another_race_lacks) {
    castlemist::test_armor::RealData& rd = castlemist::test_armor::real_data();
    Gw2Dat dat;
    load_dat_file(dat, rd.dat_path.c_str());
    const auto comp = rp::load_composite(dat);
    CHECK(comp.has_value());
    if (!comp) return;
    ar::Catalogue cat = rd.catalogue;
    ar::mark_races(cat, *comp);
    size_t limited = 0;
    for (const ar::ArmorSet& s : cat.sets) limited += s.complete() && s.race_limited;
    std::printf("\n  full sets some race lacks a piece of: %zu\n", limited);
    CHECK(limited >= 5);

    // Eagle (norn cultural, heavy): norn only. Genius (asura cultural, light): no charr shoulders;
    // a charr gets the set's charr name, Archon, with all six.
    const ar::ArmorSet* eagle = cat.find("nornc.h");
    CHECK(eagle != nullptr);
    if (eagle) {
        CHECK(eagle->race_limited);
        CHECK(eagle->races == (std::vector<std::string>{"NornFemale", "NornMale"}));
        ar::SetRequest req;
        req.race = "Charr";
        const ar::SetAssembly as = ar::set_assembly(*eagle, req, &*comp);
        CHECK(as.manifest.pieces.empty());
        CHECK_EQ(as.missing.size(), size_t{6});
        if (!as.missing.empty()) CHECK_EQ(as.missing[0], std::string("Helm: not made for Charr Male"));
        req.race = "Norn";
        CHECK_EQ(ar::set_assembly(*eagle, req, &*comp).manifest.pieces.size(), size_t{6});
    }
    // Review 2026-12-21: "cultlab" is Adept, Invoker's, Sheepskin and Snapdragon. A Norn gets
    // Sheepskin, by name and in its own dyes; asking for a name sets every slot.
    const ar::ArmorSet* cult = cat.find("cultlab.l");
    CHECK(cult != nullptr);
    if (cult && rd.names) {
        CHECK_EQ(cult->variants.size(), size_t{4});
        ar::SetRequest req;
        req.race = "Norn";
        req.gender = "Female";
        ar::SetAssembly as = ar::set_assembly(*cult, req, &*comp);
        CHECK_EQ(as.manifest.name, std::string("Sheepskin (Light)"));
        CHECK_EQ(as.manifest.pieces.size(), size_t{6});
        for (const ch::ManifestPiece& p : as.manifest.pieces) {
            CHECK(p.skin_name.starts_with("Sheepskin"));
            CHECK(p.dyes.size() == 4 && p.dyes[0].color_id == 19 && p.dyes[2].color_id == 107);
        }
        req.variant = "Snapdragon";
        as = ar::set_assembly(*cult, req, &*comp);
        CHECK_EQ(as.manifest.name, std::string("Snapdragon (Light)"));
        for (const ch::ManifestPiece& p : as.manifest.pieces) CHECK(p.skin_name.starts_with("Snapdragon"));
        CHECK(cat.find_named("Sheepskin", ar::Light) == cult);
    }
    // Review 2026-12-22: Magus (charr) has its helm under another name, "Magus Shroud" 340.
    const ar::ArmorSet* magus = cat.find("cultlad.l");
    CHECK(magus != nullptr);
    if (magus) {
        ar::SetRequest req;
        req.race = "Charr";
        const ar::SetAssembly as = ar::set_assembly(*magus, req, &*comp);
        const ch::ManifestPiece* helm = find(as.manifest, "Helm");
        CHECK(helm && helm->skin_id == 340);
        CHECK(as.missing.empty());
        if (rd.names) CHECK_EQ(as.variant, std::string("Magus"));
        for (const ch::ManifestPiece& p : as.manifest.pieces) {
            const cmap::ArmorSkinFacts* f = cmap::armor_skin(p.skin_id);
            CHECK(f && (f->races == 0 || (f->races & cmap::kRaceCharr)));
        }
    }
    // The same without game names: grouped by internal name only, a norn still gets norn skins.
    {
        const ar::Catalogue bare = ar::group(ar::inputs_from_content_map({}));
        const ar::ArmorSet* lab = bare.find("cultlab.l");
        CHECK(lab != nullptr);
        if (lab) {
            CHECK(lab->variants.empty());
            ar::SetRequest req;
            req.race = "Norn";
            const ar::SetAssembly as = ar::set_assembly(*lab, req, &*comp);
            const ch::ManifestPiece* helm = find(as.manifest, "Helm");
            CHECK(helm && helm->skin_id == 428);
            for (const ch::ManifestPiece& p : as.manifest.pieces) {
                const cmap::ArmorSkinFacts* f = cmap::armor_skin(p.skin_id);
                CHECK(f && (f->races == 0 || (f->races & cmap::kRaceNorn)));
            }
        }
    }
    // Dye materials come from the race's piece: Draconic is metal first, not cloth.
    if (const ar::ArmorSet* draconic = cat.find("dragon.h")) {
        const ar::SetAssembly as = ar::set_assembly(*draconic, {}, &*comp);
        size_t not_cloth = 0;
        for (const ch::ManifestPiece& p : as.manifest.pieces)
            for (const ch::ManifestDye& d : p.dyes) not_cloth += d.material != "cloth";
        std::printf("  Draconic channels not on cloth: %zu of %zu\n", not_cloth, as.manifest.pieces.size() * 4);
        CHECK(not_cloth >= 6);
    }
    const ar::ArmorSet* genius = cat.find("cultlac.l");
    CHECK(genius != nullptr);
    if (genius) {
        ar::SetRequest req;
        req.race = "Charr";
        req.gender = "Female";  // CharrFemale shares CharrMale's armor (variantRefRace)
        if (rd.names) {
            const ar::SetAssembly archon = ar::set_assembly(*genius, req, &*comp);
            CHECK_EQ(archon.variant, std::string("Archon"));
            CHECK_EQ(archon.manifest.pieces.size(), size_t{6});
            CHECK(archon.missing.empty());
            req.variant = "Genius";
        }
        const ar::SetAssembly as = ar::set_assembly(*genius, req, &*comp);
        CHECK_EQ(as.manifest.pieces.size(), size_t{5});
        CHECK(as.missing == std::vector<std::string>{"Shoulders: not made for Charr Female"});
    }
}
