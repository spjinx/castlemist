/// @file
/// @brief The colors of a skin and the skins that go with a color (ripper/skin_colours.h).

#include "test_framework.h"

#include "castlemist/ripper/skin_colours.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/native/gw2dat.h"

#include "ripper_real_data.h"

#include <algorithm>
#include <cmath>

using namespace castlemist::ripper;
using castlemist::colour::Rgb8;

namespace {

constexpr Rgb8 kRed{200, 20, 20}, kBlue{20, 40, 200}, kGreen{30, 160, 40};

/// A picture two pixels wide: @p left and @p right.
ModelTextureCPU two(Rgb8 left, Rgb8 right, uint8_t right_alpha = 255) {
    ModelTextureCPU t;
    t.width = 2;
    t.height = 1;
    t.rgba = {left[0], left[1], left[2], 255, right[0], right[1], right[2], right_alpha};
    return t;
}

/// A square of side @p side that shows only the pixel at @p u.
void square(ModelPreview& m, uint32_t material, float side, float u) {
    ModelMeshCPU mesh;
    mesh.materialIndex = material;
    for (const auto& [x, y] : {std::pair{0.f, 0.f}, {side, 0.f}, {side, side}, {0.f, side}}) {
        GVertex v{};
        v.px = x;
        v.py = y;
        v.u = u;
        v.v = 0.5f;
        mesh.vertices.push_back(v);
    }
    mesh.indices = {0, 1, 2, 0, 2, 3};
    m.meshes.push_back(mesh);
}

double share_of(const std::vector<SkinColour>& all, Rgb8 c) {
    for (const SkinColour& s : all)
        if (skin_colour_distance(castlemist::colour::to_lab(s.rgb), castlemist::colour::to_lab(c)) < 3) return s.share / 255.0;
    return 0;
}

SkinColours skin(uint32_t id, std::vector<SkinColour> main) { return {id, id + 1000, false, std::move(main)}; }

} // namespace

CM_TEST(skin_colours, a_color_counts_for_the_surface_it_is_on) {
    ModelPreview m;
    m.textures = {two(kRed, kBlue)};
    m.materials.resize(1);
    m.materials[0].diffuseTex = 0;
    square(m, 0, 3, 0.25f);   // red: 9 of 10
    square(m, 0, 1, 0.75f);   // blue: 1 of 10
    const std::vector<SkinColour> got = surface_colours(m);
    CHECK_EQ(got.size(), size_t{2});
    CHECK(std::abs(share_of(got, kRed) - 0.9) < 0.02);
    CHECK(std::abs(share_of(got, kBlue) - 0.1) < 0.02);
    CHECK(got == surface_colours(m));
    // A color of the picture that no part of the model shows is not there.
    m.meshes.pop_back();
    CHECK_EQ(surface_colours(m).size(), size_t{1});
    CHECK(surface_colours(ModelPreview{}).empty());
}

CM_TEST(skin_colours, holes_glows_and_what_lies_over_it_are_left_out) {
    ModelPreview m;
    m.textures = {two(kRed, kBlue, 0), two(kGreen, kGreen)};
    m.textures[0].hasCutout = true;
    m.materials.resize(3);
    m.materials[0].diffuseTex = 0;
    m.materials[1].diffuseTex = 1;
    m.materials[1].isEffect = true;
    m.materials[2].diffuseTex = 1;
    m.materials[2].overlay = true;
    square(m, 0, 1, 0.25f);
    square(m, 0, 2, 0.75f);   // a hole
    square(m, 1, 5, 0.25f);
    square(m, 2, 5, 0.25f);
    const std::vector<SkinColour> got = surface_colours(m);
    CHECK_EQ(got.size(), size_t{1});
    CHECK(share_of(got, kRed) > 0.9);
    // The shaders use alpha for something else: it is no hole.
    m.materials[0].neverCut = true;
    CHECK(share_of(surface_colours(m), kBlue) > 0.7);
    // A skin that is nothing but an effect shows its colors.
    ModelPreview glow;
    glow.textures = {two(kGreen, kGreen)};
    glow.materials.resize(1);
    glow.materials[0].diffuseTex = 0;
    glow.materials[0].isEffect = true;
    square(glow, 0, 1, 0.5f);
    CHECK(share_of(surface_colours(glow), kGreen) > 0.9);
}

CM_TEST(skin_colours, the_skin_with_the_most_of_it_comes_first) {
    const std::vector<SkinColours> all = {skin(1, {{kBlue, 200}, {kRed, 40}}), skin(2, {{kRed, 180}}), skin(3, {{kGreen, 255}}), skin(4, {}),
                                          skin(5, {{Rgb8{190, 30, 28}, 230}})};
    const std::vector<SkinMatch> got = skins_in_colour(all, kRed);
    CHECK_EQ(got.size(), size_t{3});
    if (got.size() != 3) return;
    CHECK_EQ(all[got[0].at].skin, 5u);   // almost the color, on more of it
    CHECK_EQ(all[got[1].at].skin, 2u);
    CHECK_EQ(all[got[2].at].skin, 1u);
    CHECK(std::abs(got[1].share - 180 / 255.0) < 1e-6);
    CHECK_EQ(got[1].apart, 0.0);
    CHECK(skins_in_colour({}, kRed).empty());
    // Darker in the folds is nearer than another color as far away.
    const auto lab = [](Rgb8 c) { return castlemist::colour::to_lab(c); };
    CHECK(skin_colour_distance(lab({150, 20, 20}), lab({110, 12, 12})) < castlemist::colour::difference(lab({150, 20, 20}), lab({110, 12, 12})));
}

CM_TEST(skin_colours, the_kept_file_is_for_one_archive_and_whole) {
    std::vector<SkinColours> all = {skin(1, {{kBlue, 200}, {kRed, 40}}), skin(4, {})};
    all[0].dyed = true;
    const std::vector<uint8_t> file = pack_skin_colours(all, "one");
    const auto back = unpack_skin_colours(file, "one");
    CHECK(back.has_value() && *back == all);
    CHECK_FALSE(unpack_skin_colours(file, "two").has_value());
    CHECK_FALSE(unpack_skin_colours(file, "").has_value());
    for (size_t n = 0; n < file.size(); ++n) CHECK_FALSE(unpack_skin_colours(std::span(file).first(n), "one").has_value());
    std::vector<uint8_t> more = file;
    more.push_back(0);
    CHECK_FALSE(unpack_skin_colours(more, "one").has_value());
}

// Three weapons everybody knows: Frostfang is icy blue, Twilight mostly black, Kudzu green.
CM_TEST(skin_colours_dat, known_weapons) {
    const char* path = castlemist::test_ripper::real_dat();
    static Gw2Dat dat;
    load_dat_file(dat, path);
    MaterialBlendWords words;
    struct Known {
        uint32_t file;
        Rgb8 color, other;
        double least;
    };
    for (const Known& k : {Known{217979, {0x9F, 0xC3, 0xDF}, {200, 30, 30}, 0.3}, Known{543947, {0, 0, 0}, {60, 140, 60}, 0.5}, Known{217992, {0x45, 0x7C, 0x34}, {40, 40, 200}, 0.3}}) {
        SkinPaint p;
        p.skin = 1;
        p.file = k.file;
        const SkinColours got = read_skin_colours(dat, p, words);
        CHECK_FALSE(got.dyed);
        CHECK_EQ(got.file, k.file);
        const auto is = skins_in_colour({got}, k.color), not_it = skins_in_colour({got}, k.other);
        CHECK(!is.empty() && is[0].share >= k.least);
        CHECK(not_it.empty() || not_it[0].share < 0.15);
    }
}
