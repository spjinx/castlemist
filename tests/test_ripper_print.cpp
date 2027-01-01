/// @file
/// @brief The export for 3D printers on the game's own models (needs Gw2.dat): dressed
///        characters, a cape, hair, a weapon that lies, a chair, a bird. Each comes out closed,
///        in one piece, as tall as asked, with the wall asked for.

#include "ripper_real_data.h"
#include "test_framework.h"

#include "castlemist/exportgltf/print_export.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/assemble.h"

#include <cstdio>

namespace ch = castlemist::character;
namespace eg = castlemist::exportgltf;
namespace rp = castlemist::ripper;

namespace {

ch::ManifestPiece armor(const char* slot, uint32_t skin, uint64_t token) {
    ch::ManifestPiece p;
    p.slot = slot;
    p.skin_id = skin;
    p.skin_type = "Armor";
    p.skin_token = token;
    p.weight_class = "Heavy";
    p.status = ch::PieceStatus::Ok;
    return p;
}

eg::PrintResult printed(const char* what, const ModelPreview& model, eg::PrintTurn turn = eg::PrintTurn::AsShown) {
    const eg::PrintSoup soup = eg::turned(eg::print_soup(model), turn);
    CHECK(!soup.empty());
    eg::PrintOptions o;
    o.height_mm = eg::print_start_height(soup.size()) * 0.6;   // small: a test need not wait for detail
    o.stand = eg::PrintStand::Round;
    o.threads = 6;
    const eg::PrintResult r = eg::make_print(soup, o);
    std::printf("%s: %s %zu triangles, %.0f x %.0f x %.0f mm, wall %.2f, %d pins, %d specks, %.1f s, %zu MB\n", what, r.error.c_str(), r.check.triangles,
                r.check.size_mm[0], r.check.size_mm[1], r.check.size_mm[2], r.smallest_wall_mm, r.pins, r.crumbs, r.seconds, r.peak_bytes >> 20);
    CHECK(r.ok);
    CHECK(r.check.closed());
    CHECK_EQ(r.check.pieces, 1);
    CHECK(r.check.size_mm[2] > o.height_mm && r.check.size_mm[2] < o.height_mm + o.stand_height_mm + o.wall_mm);
    CHECK(r.smallest_wall_mm > 0.9 * o.wall_mm);
    CHECK(r.contact_mm2 > 1);
    return r;
}

} // namespace

CM_TEST(print_dat, dressed_characters_are_one_closed_body) {
    const char* dat = castlemist::test_ripper::real_dat();
    for (const char* race : {"Human", "Charr"}) {
        ch::CharacterManifest m;
        m.name = "Print";
        m.race = race;
        m.gender = "Female";
        m.pieces = {armor("Coat", 24, 0x000D37215A560473), armor("Boots", 27, 0x0000024A0B40C930), armor("Gloves", 33, 0x0000074A0B40C930),
                    armor("Leggings", 7, 0x00000C4A0B40C930), armor("Shoulders", 66, 0x004D37215A560473)};
        ch::ManifestPiece cape;
        cape.slot = "Backpack";
        cape.skin_id = 10084;
        cape.skin_type = "Back";
        cape.file_ids = {2478807, 2478835, 2478807, 2478805, 2478799, 2478789, 2478803, 2478801, 2478811, 2478809, 2478813, 2478805};
        cape.status = ch::PieceStatus::Ok;
        m.pieces.push_back(cape);
        rp::AssemblyOptions opt;
        opt.hair = 4;
        opt.keep_covered_body = true;
        opt.game_materials = true;
        ModelPreview model;
        const rp::AssemblyReport rep = rp::assemble_character_model(m, dat, model, opt);
        CHECK(rep.ok);
        const eg::PrintResult r = printed(race, model);
        CHECK(r.thickened > 0.1);   // the cape and the skirt are sheets
    }
}

CM_TEST(print_dat, weapons_furniture_and_a_bird_are_one_closed_body) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const std::pair<uint32_t, const char*> files[] = {{64037, "sword"}, {57683, "chair"}, {27200, "raven"}};
    for (const auto& [id, name] : files) {
        ModelLoadOptions lo;
        lo.clothMeshes = true;
        lo.parallel = true;
        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, id, lo);
        CHECK(m != nullptr);
        if (m) printed(name, *m, id == 64037 ? eg::PrintTurn::Upright : eg::PrintTurn::AsShown);
    }
}

CM_TEST(print_dat, see_through_and_glowing_parts_get_a_shape) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    ModelLoadOptions lo;
    lo.parallel = true;
    // Insect wings: arms, and wings that are only opacity. In two files.
    const std::shared_ptr<ModelPreview> wings = load_model_by_fileid(dat, 3374688, lo);
    CHECK(wings != nullptr);
    if (wings) {
        const eg::PrintSoup soup = eg::print_soup(*wings);
        CHECK_EQ(soup.see_through, 1);
        CHECK_EQ(soup.glow, 0);
        eg::PrintOptions o;
        o.height_mm = 90;
        o.threads = 6;
        o.see_through = eg::PrintExtra::Separate;
        const eg::PrintResult r = eg::make_print(soup, o);
        CHECK(r.ok);
        CHECK(r.check.closed());
        CHECK(r.extra_check.closed());
        CHECK_EQ(r.extra_check.pieces, 2);
        CHECK(r.extra_check.volume_mm3 > r.check.volume_mm3);
    }
    // A sword whose lightning only shows in a move: the moment counts.
    const std::shared_ptr<ModelPreview> sword = load_model_by_fileid(dat, 218037, lo);
    CHECK(sword != nullptr);
    if (!sword) return;
    eg::PrintPose pose;
    for (size_t i = 0; i < sword->animClips.size(); ++i)
        if (sword->animClips[i].name == "drawna04") pose = {static_cast<int>(i), 0.5f};
    CHECK(pose.clip >= 0);
    CHECK_EQ(eg::print_soup(*sword).glow, 0);
    CHECK_EQ(eg::print_soup(*sword, pose).glow, 1);
}

CM_TEST(print_dat, a_veil_goes_and_see_through_wings_stay_on_every_race) {
    for (const char* race : {"Human", "Charr", "Asura", "Norn", "Sylvari"}) {
        ch::CharacterManifest m;
        m.name = "Veil";
        m.race = race;
        m.gender = "Female";
        m.pieces = {armor("Helm", 13472, 0x00212C9CCB4755E3)};
        ch::ManifestPiece wings;
        wings.slot = "Backpack";
        wings.skin_id = 11125;
        wings.skin_type = "Back";
        wings.file_ids = {2759465, 2759496, 2759495, 2759495};
        wings.status = ch::PieceStatus::Ok;
        m.pieces.push_back(wings);
        rp::AssemblyOptions opt;
        opt.hair = 1;
        opt.keep_covered_body = true;
        opt.game_materials = true;
        ModelPreview model;
        CHECK(rp::assemble_character_model(m, castlemist::test_ripper::real_dat(), model, opt).ok);
        const eg::PrintSoup soup = eg::print_soup(model);
        size_t veil = 0, kept = 0, other = 0;
        for (const eg::PrintSoup::Triangle& t : soup.triangles) {
            if (t.kind != eg::PrintKind::SeeThrough) continue;
            veil += t.hint == eg::PrintHint::OverFace, other += t.hint == eg::PrintHint::RoundSomething;
            kept += t.hint == eg::PrintHint::None && eg::print_choice(t, {}) == eg::PrintExtra::Solid;
        }
        std::printf("%s: veil %zu triangles, wings %zu\n", race, veil, kept);
        CHECK(veil > 0);
        CHECK(kept > 0);
        CHECK_EQ(other, 0u);
        CHECK(!eg::print_separates(soup, {}));
    }
}

CM_TEST(print_dat, an_hourglass_is_two_files_and_an_empty_jar_one) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    ModelLoadOptions lo;
    lo.parallel = true;
    for (const auto& [id, files] : {std::pair{904376u, 2}, {62475u, 1}, {3374688u, 1}}) {   // the last: insect wings
        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, id, lo);
        CHECK(m != nullptr);
        if (!m) continue;
        const eg::PrintSoup soup = eg::print_soup(*m);
        CHECK(soup.see_through > 0);
        eg::PrintOptions o;
        o.height_mm = 60;
        o.threads = 6;
        CHECK_EQ(eg::print_separates(soup, o), files == 2);
        const eg::PrintResult r = eg::make_print(soup, o);
        CHECK(r.ok);
        CHECK(r.check.closed());
        CHECK_EQ(!r.extra.triangles.empty(), files == 2);
        if (files == 2) CHECK(r.extra_check.closed());
    }
}
