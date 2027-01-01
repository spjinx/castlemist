/// @file
/// @brief Guild emblems (ripper/guild_emblem.h): the lists, the drawing, the web API's answers; and
///        both lists of the real Gw2.dat.

#include "test_framework.h"

#include "castlemist/ripper/guild_emblem.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/native/gw2dat.h"

#include "ripper_real_data.h"

#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::ripper;

namespace {

/// A content pack with nothing but its content array (10).
std::vector<uint8_t> pack_of(const std::vector<uint8_t>& content) {
    std::vector<uint8_t> d(28 + 4 + 11 * 12, 0);
    std::memcpy(d.data(), "PF", 2);
    d[6] = 12;
    std::memcpy(d.data() + 8, "cntc", 4);
    std::memcpy(d.data() + 12, "Main", 4);
    const size_t field = 28 + 4 + 10 * 12;
    const auto count = static_cast<uint32_t>(content.size());
    const uint64_t to = d.size() - (field + 4);
    std::memcpy(&d[field], &count, 4);
    std::memcpy(&d[field + 4], &to, 8);
    d.insert(d.end(), content.begin(), content.end());
    return d;
}

/// Two entries: 1 with file slot 2, and 7 with slots 0 and 1. Another object names the GUID first.
std::vector<uint8_t> two_images() {
    std::vector<uint8_t> c(300, 0);
    const auto put = [&c](size_t at, uint64_t v, size_t n) { std::memcpy(&c[at], &v, n); };
    std::memcpy(&c[8], kEmblemBackgrounds.data(), 16);   // only a mention: no type 18 after it
    std::memcpy(&c[40], kEmblemBackgrounds.data(), 16);
    put(56, 18, 4);
    put(80, 120, 8);
    put(88, 2, 4);
    put(120, 200, 8), put(128, 1, 4), put(136, 1, 4);
    put(144, 208, 8), put(152, 2, 4), put(160, 7, 4);
    put(200, 2, 8), put(208, 0, 8), put(216, 1, 8);
    return c;
}

std::vector<uint8_t> flat(int size, std::array<uint8_t, 4> c) {
    std::vector<uint8_t> out;
    for (int i = 0; i < size * size; ++i) out.insert(out.end(), c.begin(), c.end());
    return out;
}

using Px = std::array<int, 4>;

Px px(const std::vector<uint8_t>& rgba, int wide, int x, int y) {
    const auto at = static_cast<size_t>((y * wide + x) * 4);
    return {rgba[at], rgba[at + 1], rgba[at + 2], rgba[at + 3]};
}

/// Paints everything one color, whatever the picture has there.
ColorMatrix paint(double r, double g, double b) { return {{{0, 0, 0, b}, {0, 0, 0, g}, {0, 0, 0, r}, {0, 0, 0, 1}}}; }

} // namespace

CM_TEST(guild_emblem, a_list_is_read_by_its_guid) {
    const std::vector<uint32_t> refs{500, 502, 504};
    const std::vector<EmblemImage> got = read_emblem_images(pack_of(two_images()), refs, kEmblemBackgrounds);
    CHECK_EQ(got.size(), 2u);
    if (got.size() != 2) return;
    CHECK_EQ(got[0].id, 1u);
    CHECK((got[0].files == std::vector<uint32_t>{504}));
    CHECK_EQ(got[1].id, 7u);
    CHECK((got[1].files == std::vector<uint32_t>{500, 502}));
    CHECK(read_emblem_images(pack_of(two_images()), refs, kEmblemForegrounds).empty());
    CHECK(read_emblem_images({}, refs, kEmblemBackgrounds).empty());
}

CM_TEST(guild_emblem, a_broken_list_is_refused) {
    const std::vector<uint32_t> refs{500};
    const auto with = [&](size_t at, uint64_t v, size_t n) {
        std::vector<uint8_t> c = two_images();
        std::memcpy(&c[at], &v, n);
        return read_emblem_images(pack_of(c), refs, kEmblemBackgrounds);
    };
    CHECK(with(80, 100000, 8).empty());   // the list is outside
    CHECK(with(80, UINT64_MAX - 8, 8).empty());
    CHECK(with(88, 200, 4).empty());      // more entries than there are bytes
    CHECK(with(88, UINT32_MAX, 4).empty());
    CHECK(with(144, 299, 8).empty());     // an entry's files are outside
    CHECK(with(152, 1000, 4).empty());
    const std::vector<EmblemImage> whole = with(8, 0, 8);
    CHECK_EQ(whole.size(), 2u);
    if (!whole.empty()) CHECK_EQ(whole[0].files[0], 0u);   // a file that is not in the table
}

CM_TEST(guild_emblem, colors_go_where_the_masks_say) {
    EmblemLayers l;
    l.size = 2;
    l.background = flat(2, {10, 20, 30, 200});
    l.picture = flat(2, {90, 90, 90, 0});
    l.masks = {flat(2, {0, 0, 0, 255}), flat(2, {0, 0, 0, 255}), flat(2, {0, 0, 0, 255})};
    l.masks[0][0] = 255;                       // left top: the second dye
    l.masks[1][4] = 255;                       // right top: the third
    l.masks[0][8] = 255, l.masks[1][8] = 51;   // left bottom: the third over the second
    l.masks[2][12] = 255;                      // right bottom: no dye
    const std::array<ColorMatrix, 3> dyes{paint(100, 0, 0), paint(0, 100, 0), paint(0, 0, 100)};
    const std::vector<uint8_t> out = draw_emblem(l, dyes, 0);
    CHECK((px(out, 2, 0, 0) == Px{0, 100, 0, 200}));
    CHECK((px(out, 2, 1, 0) == Px{0, 0, 100, 200}));
    CHECK((px(out, 2, 0, 1) == Px{0, 80, 20, 200}));
    CHECK((px(out, 2, 1, 1) == Px{90, 90, 90, 200}));
    l.masks.clear();
    CHECK((px(draw_emblem(l, dyes, 0), 2, 0, 0) == Px{100, 0, 0, 200}));
}

CM_TEST(guild_emblem, alpha_is_joined_as_the_game_does) {
    const auto alpha = [](uint8_t under, uint8_t over) {
        EmblemLayers l;
        l.size = 1;
        l.background = {0, 0, 0, under};
        l.picture = {0, 0, 0, over};
        return static_cast<int>(draw_emblem(l, {paint(0, 0, 0), paint(0, 0, 0), paint(0, 0, 0)}, 0)[3]);
    };
    CHECK_EQ(alpha(110, 200), 200);
    CHECK_EQ(alpha(255, 128), 128);   // the emblem's wins, even when it is less
    CHECK_EQ(alpha(200, 127), 200);
    CHECK_EQ(alpha(110, 0), 110);
    CHECK_EQ(alpha(0, 100), 100);
    CHECK_EQ(alpha(100, 100), 160);   // 100 + 100 * 155 / 255
}

CM_TEST(guild_emblem, each_part_is_turned_over_on_its_own) {
    EmblemLayers l;
    l.size = 2;
    l.background = flat(2, {0, 0, 0, 0});
    l.background[3] = 100;       // left top
    l.picture = flat(2, {0, 0, 0, 0});
    l.picture[4 + 3] = 200;      // right top
    const std::array<ColorMatrix, 3> dyes{paint(0, 0, 0), paint(0, 0, 0), paint(0, 0, 0)};
    const auto where = [&](int flips) {
        const std::vector<uint8_t> o = draw_emblem(l, dyes, static_cast<uint8_t>(flips));
        return Px{o[3], o[7], o[11], o[15]};
    };
    CHECK((where(0) == Px{100, 200, 0, 0}));
    CHECK((where(kFlipBackgroundX | kFlipBackgroundY) == Px{0, 200, 0, 100}));
    CHECK((where(kFlipBackgroundY) == Px{0, 200, 100, 0}));
    CHECK((where(kFlipForegroundY) == Px{100, 0, 0, 200}));
    CHECK((where(kFlipForegroundX | kFlipForegroundY | kFlipBackgroundX) == Px{0, 100, 200, 0}));
}

CM_TEST(guild_emblem, no_background_and_nothing_at_all) {
    EmblemLayers l;
    CHECK(draw_emblem(l, {}, 0).empty());
    l.size = 1;
    CHECK((draw_emblem(l, {}, 0) == std::vector<uint8_t>{0, 0, 0, 0}));
    l.picture = {1, 2, 3, 250};
    l.masks = {{255, 255, 255, 255}};
    CHECK((draw_emblem(l, {paint(9, 9, 9), paint(5, 6, 7), paint(8, 8, 8)}, 0) == std::vector<uint8_t>{5, 6, 7, 250}));
}

CM_TEST(guild_emblem, solid_and_on_a_color) {
    std::vector<uint8_t> s{200, 100, 0, 110, 200, 100, 0, 128, 200, 100, 0, 0};
    solid_emblem(s);
    CHECK_EQ(int{s[3]}, 220);
    CHECK_EQ(int{s[7]}, 255);
    CHECK_EQ(int{s[11]}, 0);
    lay_on(s, {255, 255, 255});
    CHECK((px(s, 3, 1, 0) == Px{200, 100, 0, 255}));
    CHECK((px(s, 3, 2, 0) == Px{255, 255, 255, 255}));
}

CM_TEST(guild_emblem, a_smaller_picture_keeps_its_colors) {
    std::vector<uint8_t> p = flat(4, {0, 0, 0, 0});
    for (const size_t at : {size_t{0}, size_t{1}}) p[at * 4] = 200, p[at * 4 + 3] = 255;   // half of the first block, red
    const std::vector<uint8_t> out = shrink_picture(p, 4, 2);
    CHECK_EQ(out.size(), 16u);
    CHECK((px(out, 2, 0, 0) == Px{200, 0, 0, 127}));   // not darker by the clear half
    CHECK((px(out, 2, 1, 1) == Px{0, 0, 0, 0}));
    CHECK(shrink_picture(p, 4, 3) == p);
}

CM_TEST(guild_emblem, a_dye_uses_its_cloth_values) {
    castlemist::cmap::PaletteColor c;
    CHECK((apply_dye(emblem_dye(c), {178, 44, 46}) == std::array<uint8_t, 3>{178, 44, 46}));
    c.materials = {{10, 1.0f, 0, 1, 1}, {90, 1.0f, 0, 1, 1}};
    CHECK((apply_dye(emblem_dye(c), {100, 40, 40}) == std::array<uint8_t, 3>{120, 60, 60}));   // 2 for each step
    CHECK((apply_dye(emblem_dye(c, true), {100, 40, 40}) == std::array<uint8_t, 3>{171, 111, 111}));
}

CM_TEST(guild_emblem, a_model_takes_it_in_its_emblem_slot) {
    ModelPreview m;
    m.textures.resize(2);
    m.gameMaterials.resize(2);
    const auto slot = [](const char* role, int tex, int global, uint32_t file) {
        GameSamplerCPU s;
        s.role = role, s.gameTex = tex, s.global = global, s.fileId = file;
        return s;
    };
    const std::vector<uint8_t> one = flat(kEmblemSize, {1, 2, 3, 4}), two = flat(kEmblemSize, {5, 6, 7, 8});
    m.gameMaterials[0].samplers = {slot("diffuse", 0, 0, 77)};
    CHECK_FALSE(put_emblem_on(m, one));
    m.gameMaterials[0].samplers.push_back(slot("emblemtex", -1, 1, 0));
    m.gameMaterials[1].samplers = {slot("emblemtex", 1, 0, 296597)};   // the game's stand-in picture
    CHECK_FALSE(put_emblem_on(m, {1, 2, 3}));
    CHECK(put_emblem_on(m, one));
    CHECK(put_emblem_on(m, two));   // the next one takes its place
    CHECK_EQ(m.textures.size(), 3u);
    CHECK(m.textures[2].rgba == two);
    CHECK_EQ(m.gameMaterials[0].samplers[0].gameTex, 0);
    for (const auto& s : {m.gameMaterials[0].samplers[1], m.gameMaterials[1].samplers[0]}) CHECK(s.gameTex == 2 && s.global == 0);
}

CM_TEST(guild_emblem, the_web_api_answers) {
    const std::string id = "01234567-89AB-CDEF-0123-456789ABCDEF";
    CHECK_EQ(guild_id_from_search("[\"" + id + "\"]"), id);
    for (const char* bad : {"[]", "", "{", "{\"text\":\"no\"}", "[7]", "[\"../account?access_token=x\"]", "[\"01234567-89AB-CDEF-0123-456789ABCDE/\"]"})
        CHECK(guild_id_from_search(bad).empty());

    const auto e = emblem_from_guild(R"({"id":"x","emblem":{"background":{"id":2,"colors":[473]},
        "foreground":{"id":40,"colors":[673,71]},"flags":["FlipBackgroundHorizontal","FlipForegroundVertical","SomethingNew",3]}})");
    CHECK((e == Emblem{2, 40, {473, 673, 71}, kFlipBackgroundX | kFlipForegroundY}));
    for (const char* none : {R"({"id":"x","name":"Made Up"})", R"({"emblem":null})", R"({"emblem":{"foreground":{"id":-4},"background":[]}})", "<html>"})
        CHECK_FALSE(emblem_from_guild(none).has_value());
    CHECK((emblem_from_guild(R"({"emblem":{"foreground":{"id":9,"colors":[4]}}})") == Emblem{0, 9, {0, 4, 0}, 0}));
}

// The web API had 27 backgrounds and 313 emblems on 2026-12-30, the same ones.
CM_TEST(guild_emblem, every_picture_of_the_real_archive_is_there) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const EmblemLists lists = load_emblem_lists(dat);
    CHECK(lists.backgrounds.size() >= 27);
    CHECK(lists.foregrounds.size() >= 313);
    std::string unread;
    const auto check = [&](const EmblemImage& i, bool foreground, size_t least, size_t most) {
        CHECK(i.files.size() >= least && i.files.size() <= most);
        EmblemLayers l;
        if (!load_emblem_layers(dat, foreground ? nullptr : &i, foreground ? &i : nullptr, kEmblemSize, l))
            unread += (foreground ? " fg" : " bg") + std::to_string(i.id);
        if (foreground) CHECK_EQ(l.masks.size(), i.files.size() - 1);
    };
    for (const EmblemImage& i : lists.backgrounds) check(i, false, 1, 1);
    for (const EmblemImage& i : lists.foregrounds) check(i, true, 3, 4);
    CHECK_EQ(unread, std::string());
    // Every model the window offers has the slot.
    for (const EmblemModel& m : kEmblemModels) {
        ModelLoadOptions opts;
        opts.clothMeshes = true;
        const auto model = load_model_by_fileid(dat, m.file, opts);
        CHECK(model != nullptr);
        if (!model) continue;
        // The weapons and the cape show it once: their UVs run past the picture, and the file says clamp.
        for (const GameMaterial& g : model->gameMaterials)
            for (const GameSamplerCPU& s : g.samplers)
                if (s.role.starts_with("emblem") && s.wrap != 0xA) unread += " " + std::string(m.name) + " repeats";
        if (!put_emblem_on(*model, flat(kEmblemSize, {1, 2, 3, 4}))) unread += " " + std::string(m.name);
    }
    CHECK_EQ(unread, std::string());
}
