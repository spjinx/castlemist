/// @file
/// @brief Infusions on an assembled character (castlemist/ripper/infusion.h): the colours, what the
///        report says, and with GW2_TEST_DAT the game's list and one of each kind on two races.

#include "test_framework.h"

#include "ripper_real_data.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/infusion.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace ch = castlemist::character;
namespace in = castlemist::infusion;

namespace {

ch::CharacterManifest somebody(const char* race, const char* gender, uint32_t infusion) {
    ch::CharacterManifest m;
    m.name = "Somebody";
    m.race = race;
    m.gender = gender;
    m.infusion = infusion;
    m.infusion_name = infusion ? "Test Infusion" : "";
    return m;
}

ModelPreview built(const char* race, const char* gender, uint32_t infusion, AssemblyReport& rep, bool view = false) {
    AssemblyOptions opt;
    opt.face_morphs = false;
    opt.game_materials = view;
    ModelPreview model;
    rep = assemble_character_model(somebody(race, gender, infusion), castlemist::test_ripper::real_dat(), model, opt);
    if (!rep.ok) ::castlemist::test::fail(__FILE__, __LINE__, rep.error);
    return model;
}

bool same_picture(const ModelPreview& a, const ModelPreview& b) {
    if (a.textures.size() != b.textures.size() || a.materials.size() != b.materials.size() || a.meshes.size() != b.meshes.size()) return false;
    for (size_t i = 0; i < a.textures.size(); ++i)
        if (a.textures[i].rgba != b.textures[i].rgba) return false;
    for (size_t i = 0; i < a.meshes.size(); ++i)
        if (a.meshes[i].materialIndex != b.meshes[i].materialIndex || a.meshes[i].vertices.size() != b.meshes[i].vertices.size()) return false;
    return true;
}

// Red, green and blue on average over what the body's meshes sample, base colour and glow together.
std::array<double, 3> mean(const ModelPreview& m) {
    std::array<double, 3> sum{};
    size_t n = 0;
    for (const ModelMeshCPU& mesh : m.meshes) {
        const ModelMaterialCPU& mat = m.materials[mesh.materialIndex];
        for (const int t : {mat.diffuseTex, mat.emissiveTex}) {
            if (t < 0) continue;
            const ModelTextureCPU& tex = m.textures[static_cast<size_t>(t)];
            for (size_t v = 0; v < mesh.vertices.size(); v += 7) {
                const int x = std::clamp(int(mesh.vertices[v].u * float(tex.width)), 0, tex.width - 1);
                const int y = std::clamp(int(mesh.vertices[v].v * float(tex.height)), 0, tex.height - 1);
                for (size_t c = 0; c < 3; ++c) sum[c] += tex.rgba[(size_t(y) * size_t(tex.width) + size_t(x)) * 4 + c];
            }
        }
        n += mesh.vertices.size() / 7 + 1;
    }
    for (double& s : sum) s /= double(std::max<size_t>(n, 1));
    return sum;
}

bool says(const AssemblyReport& r, const std::string& what) {
    return std::any_of(r.infusion_notes.begin(), r.infusion_notes.end(), [&](const std::string& n) { return n.find(what) != std::string::npos; });
}

} // namespace

CM_TEST(infusion, a_colour_is_split_in_what_is_lit_and_what_shines) {
    const uint8_t grey[3] = {128, 128, 128}, none[3] = {0, 0, 0};
    // Mod2x of mid grey changes nothing, and never shines by itself.
    InfusedPixel p = infuse_pixel(grey, none, in::Op::Mod2x, 0xFF808080u);
    CHECK(std::abs(int(p.base[0]) - 128) <= 1 && p.glow[0] == 0);
    p = infuse_pixel(grey, none, in::Op::Mod2x, 0xFF800000u);
    CHECK(p.base[0] >= 127 && p.base[1] == 0 && p.base[2] == 0);
    // A full blend is that colour in the dark too.
    p = infuse_pixel(grey, none, in::Op::Blend, 0xFF20C040u);
    CHECK(p.glow[0] == 0x20 && p.glow[1] == 0xC0 && p.glow[2] == 0x40);
    CHECK(p.base[0] == 0 && p.base[1] == 0 && p.base[2] == 0);
    // Nothing added: the pixel as it was.
    p = infuse_pixel(grey, none, in::Op::Add, 0xFF000000u);
    CHECK(p.base[0] == 128 && p.glow[0] == 0);
    CHECK_EQ(without_glow(200, 0), uint8_t{200});
    CHECK_EQ(without_glow(200, 200), uint8_t{0});
}

CM_TEST(infusion, the_report_says_what_is_not_in_the_file) {
    in::Effects e;
    CHECK(infusion_notes("Test", e, {}).front().find("does not change this race") != std::string::npos);
    in::Attached aura;
    aura.at = castlemist::model::tokenizeBoneName("aura");
    e.attached = {aura};
    CHECK_EQ(infusion_notes("Test", e, {}).size(), size_t{1});
    CHECK(infusion_notes("Test", e, {}).front().find("looks as it does without it") != std::string::npos);
    e.tints.resize(1);
    InfusionResult done;
    CHECK(infusion_notes("Test", e, done) == std::vector<std::string>{"Test: the effect around the body is not in the file."});
    done.edge_light = done.pattern = done.moving = true;
    CHECK_EQ(infusion_notes("", e, done).size(), size_t{3});
    done.turning = true;
    CHECK_EQ(infusion_notes("", e, done).size(), size_t{4});
    e.attached.clear();
    CHECK(infusion_notes("Test", e, {}).empty());   // all of it went along
}

CM_TEST(infusion, the_games_list_has_the_ones_we_know) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto table = in::table_of(dat);
    CHECK(table && table->list.size() > 30 && table->list.size() < 200);
    CHECK(in::table_of(dat) == table);   // read once
    std::set<uint32_t> seen;
    size_t pictures = 0;
    for (const in::Infusion& i : table->list) {
        CHECK(!i.items.empty() && i.item == i.items.front());
        for (const uint32_t id : i.items) CHECK(seen.insert(id).second);
        CHECK(std::any_of(i.variants.begin(), i.variants.end(), [](const in::Effects& e) { return !e.empty(); }));
        pictures += i.icon != 0;
    }
    CHECK_EQ(pictures, table->list.size());
    const int human = in::race_index("Human"), charr = in::race_index("Charr");
    const auto effects = [&](uint32_t item, int race) -> const in::Effects& {
        const in::Infusion* i = table->find(item);
        if (!i) ::castlemist::test::fail(__FILE__, __LINE__, "no infusion with item " + std::to_string(item));
        return i->effects(race, false);
    };
    CHECK(!effects(77274, human).on_surface() && !effects(77274, human).attached.empty());   // Ghostly
    CHECK(!effects(79639, human).tints.empty());                                             // Phospholuminescent
    CHECK(!effects(81612, human).tints.empty());                                             // Polyluminescent Undulating (Green)
    CHECK(!effects(88522, charr).swaps.empty());                                             // Crystal
    const in::Effects& stars = effects(81761, human);   // Celestial: the atlas is not listed, and asked for third
    CHECK(!stars.swaps.empty() && stars.swaps[0].textures.size() == 4 && stars.swaps[0].textures[2].file == 0 &&
          stars.swaps[0].textures[3].file == 1725283);
    CHECK(!table->find(1));
}

// One of each kind, on a race with skin and one with fur.
CM_TEST(infusion, each_kind_shows_on_two_races) {
    struct Case {
        uint32_t item;
        const char* kind;
    };
    static const Case kCases[] = {{79639, "colour"}, {81612, "multiplied colour"}, {89005, "edge light"}, {88522, "pattern"}, {81761, "stars"}};
    static const std::pair<const char*, const char*> kRaces[] = {{"Human", "Female"}, {"Charr", "Male"}};
    for (const auto& [race, gender] : kRaces) {
        AssemblyReport rep;
        const ModelPreview bare = built(race, gender, 0, rep);
        CHECK(rep.infusion_notes.empty());
        for (const ModelMeshCPU& m : bare.meshes) CHECK(m.materialToken);   // the mane is a cloth piece of the file
        const auto was = mean(bare);
        std::printf("  %s: none %.0f %.0f %.0f\n", race, was[0], was[1], was[2]);

        // Only something around the body: the file is the one without it, and the report says so.
        const ModelPreview ghost = built(race, gender, 77274, rep);
        CHECK(same_picture(bare, ghost));
        CHECK(says(rep, "looks as it does without it"));

        for (const Case& c : kCases) {
            const ModelPreview worn = built(race, gender, c.item, rep);
            const auto now = mean(worn);
            std::printf("  %s: %s %.0f %.0f %.0f, %zu notes\n", race, c.kind, now[0], now[1], now[2], rep.infusion_notes.size());
            for (const std::string& n : rep.infusion_notes) std::printf("    %s\n", n.c_str());
            CHECK_EQ(worn.meshes.size(), bare.meshes.size());
            CHECK(!says(rep, "could not be drawn"));
            const double moved = std::abs(now[0] - was[0]) + std::abs(now[1] - was[1]) + std::abs(now[2] - was[2]);
            if (c.item == 89005) CHECK(says(rep, "edges"));
            else CHECK(moved > 6);
            if (c.item == 88522) {   // stone that lets light through: violet, not black
                CHECK(now[2] > now[1] + 15);
                CHECK(says(rep, "from every side"));
            }
        }
        CHECK(same_picture(bare, built(race, gender, 0, rep)));
    }
    AssemblyReport rep;
    built("Human", "Female", 1, rep);
    CHECK(says(rep, "is not in this Gw2.dat"));
}
