/// @file
/// @brief The rules of real particle materials (castlemist/extract/sprite_law.h): the dust and the blood of skills,
///        their beams and the trails of weapons.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>

using castlemist::extract::SpriteFade;
using castlemist::extract::SpritePair;

// Beams and trails: their materials belong to no particles.
CM_TEST(sprite_law_dat, the_beams_and_the_trails_of_skills) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat dat;
    load_dat_file(dat, path);
    ModelLoadOptions o{/*wantGame=*/true, /*decodeTextures=*/true};
    o.resolveAnimImports = false;
    o.bakeSurfaces = false;
    // Ice Beam: what is brighter than one less the bolt's alpha stays, and the colour counts twice.
    const auto ice = load_model_by_fileid(dat, 3331367, o);
    CHECK(ice != nullptr);
    CHECK_EQ(ice->lightning.size(), size_t(4));
    for (const auto& b : ice->lightning) {
        const auto& law = ice->materials.at(b.materialIndex).spriteLaw;
        CHECK(law.known && law.tint && law.fade == SpriteFade::Picture && law.solid_picture);
        CHECK_NEAR(law.gain, 2.0f, 0.03f);
    }
    // The strip its second bolt shows has no alpha, but a bright band: it glows and covers nothing.
    const auto& bolt = ice->lightning.at(1);
    const auto& mat = ice->materials.at(bolt.materialIndex);
    const auto& tex = ice->textures.at(static_cast<size_t>(mat.diffuseTex));
    float most = 0, solid = 0;
    const float full[4] = {1, 1, 1, 1};
    for (uint32_t y = static_cast<uint32_t>(bolt.texRange[0] * float(tex.height)); y < static_cast<uint32_t>(bolt.texRange[1] * float(tex.height)) - 2; ++y)
        for (uint32_t x = 0; x < static_cast<uint32_t>(tex.width); x += 8) {
            float t[4];
            for (size_t k = 0; k < 4; ++k) t[k] = float(tex.rgba[(size_t(y) * size_t(tex.width) + x) * 4 + k]) / 255;
            const auto shown = mat.spriteLaw.apply(t, full);
            most = std::max(most, shown[0]), solid = std::max(solid, shown[3]);
        }
    CHECK(most > 1.5f);
    CHECK(solid < 0.05f);
    // Plasma Beam: the same rule behind a picture that shakes it. Its other bolt mixes three pictures: no law.
    const auto plasma = load_model_by_fileid(dat, 1763920, o);
    CHECK(plasma != nullptr);
    int known = 0;
    for (const auto& b : plasma->lightning)
        if (const auto& law = plasma->materials.at(b.materialIndex).spriteLaw; law.known) {
            ++known;
            CHECK(law.fade == SpriteFade::Picture);
        }
    CHECK_EQ(known, 1);
    // A weapon's trail: its colour runs between two of the material's by how much shows.
    const auto trail = load_model_by_fileid(dat, 849212, o);
    CHECK(trail != nullptr && !trail->streaks.empty());
    const auto& law = trail->materials.at(trail->streaks[0].materialIndex).spriteLaw;
    CHECK(law.known && !law.tint && law.fade == SpriteFade::Between && law.pair.by == SpritePair::ByFade);
    CHECK_NEAR(law.pair.high[1], 1.0f, 1e-3f);
    // A beam whose material is at nothing until its clip runs: as strong as the clip makes it.
    const auto late = load_model_by_fileid(dat, 217089, o);
    CHECK(late != nullptr);
    bool found = false;
    for (const auto& b : late->lightning)
        if (const auto& l = late->materials.at(b.materialIndex).spriteLaw; l.known && l.weak_colour && l.weak_solid) found = found || l.weak > 0.1f;
    CHECK(found);
}

CM_TEST(sprite_law_dat, the_dust_and_the_blood_of_two_skills) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    Gw2Dat dat;
    load_dat_file(dat, path);
    ModelLoadOptions o{/*wantGame=*/true, /*decodeTextures=*/false};
    o.resolveAnimImports = false;
    o.bakeSurfaces = false;
    const auto law = [&](uint32_t model, uint32_t shader) {
        const auto m = load_model_by_fileid(dat, model, o);
        CHECK(m != nullptr);
        for (const auto& c : m->clouds)
            if (m->materials.at(c.materialIndex).materialFile == shader) return m->materials[c.materialIndex].spriteLaw;
        castlemist::test::fail(__FILE__, __LINE__, "no such particles");
        return castlemist::extract::SpriteLaw{};
    };
    // Earthshaker's dust: its picture is multiplied by the alpha already, and twice the colour.
    const auto dust = law(52711, 19116);
    CHECK(dust.known && dust.tint && !dust.colour_picture && dust.colour_fade && dust.fade == SpriteFade::Picture);
    CHECK_NEAR(dust.gain, 2.0f, 0.02f);
    CHECK(dust.weak_colour && dust.weak_solid);
    CHECK_NEAR(dust.weak, 0.5f, 0.01f);    // the material's
    // Maul's blood: no colour but the picture's, the particle's red is how solid it is.
    const auto blood = law(52699, 52696);
    CHECK(blood.known && !blood.tint && blood.solid_red && !blood.solid_picture && blood.fade == SpriteFade::Alpha);
    CHECK_NEAR(blood.gain, 1.0f, 0.02f);
    // Sparks and earth: as they were.
    const auto earth = law(54711, 19255);
    CHECK(earth.known && earth.tint && !earth.colour_fade && earth.fade == SpriteFade::Even);
    CHECK_NEAR(earth.gain, 2.0f, 0.02f);
    CHECK(!law(54711, 709206).known);   // bends the picture behind it
    // The smoke of Harbinger Shroud: green by the material, its shape in another picture than the one that counts as
    // its own. The particle's red goes from 0 to 1 and says which of the picture's frames is shown.
    const auto smoke = law(2478050, 2478033);
    CHECK(smoke.known && smoke.picture >= 0 && smoke.solid_picture && smoke.solid_fade && !smoke.solid_red && !smoke.tint);
    CHECK(smoke.pair.high[0] < 0.05f && smoke.pair.high[1] > 0.4f && smoke.pair.high[2] < smoke.pair.high[1]);
    CHECK_EQ(smoke.frames[0], 7);
    CHECK_EQ(smoke.frames[1], 7);
}
