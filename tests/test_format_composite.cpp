/// @file
/// @brief Tests for the character Composite (cmpc) decoder (composite.h).
///
/// CompositeBuilder hand-assembles the smallest file the decoder accepts: the
/// PF + "comp" chunk headers, the PackCompositeV20 root at file offset 28, and
/// whatever races / fileData / blit rects a test needs, each reached through
/// the 64-bit self-relative pointers the real file uses. The live test reads
/// the real Composite (fileId 154681) when GW2_TEST_DAT points at a Gw2.dat.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/composite.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2dat.h"

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace castlemist::composite;

namespace {

/// The Composite (container cmpc): every race's armor, body and head tables.
constexpr uint32_t kCompositeFile = 154681;

struct CompositeBuilder {
    std::vector<uint8_t> b = std::vector<uint8_t>(8192, 0);
    size_t heap = 2048;  // where strings / arrays / fileref records are appended
    size_t fd = 0;       // the last FileData one_race() wrote

    CompositeBuilder(const char* container = "cmpc") {
        std::memcpy(b.data(), "PF", 2);
        u16(2, 5);
        u16(6, 12);
        std::memcpy(b.data() + 8, container, 4);
        std::memcpy(b.data() + 12, "comp", 4);
        u32(16, 8000);
        u16(20, 19);
        u16(22, 16);
    }
    void u16(size_t at, uint32_t v) { b[at] = v & 0xFF; b[at + 1] = (v >> 8) & 0xFF; }
    void u32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = (v >> (8 * i)) & 0xFF; }
    void u64(size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) b[at + i] = (v >> (8 * i)) & 0xFF; }
    void f32(size_t at, float v) { u32(at, std::bit_cast<uint32_t>(v)); }
    void ptr(size_t at, size_t target) { u64(at, static_cast<uint64_t>(static_cast<int64_t>(target) - static_cast<int64_t>(at))); }
    size_t alloc(size_t n) { size_t at = heap; heap += n; return at; }
    void arr(size_t at, uint32_t count, size_t target) { u32(at, count); ptr(at + 4, target); }
    void wstr(size_t at, const std::string& s) {
        size_t t = alloc(2 * (s.size() + 1));
        for (size_t i = 0; i < s.size(); ++i) u16(t + 2 * i, static_cast<uint8_t>(s[i]));
        ptr(at, t);
    }
    void fileref(size_t at, uint32_t fid) {
        if (!fid) return;
        size_t t = alloc(4);
        u16(t, (fid - 1) % 0xFF00 + 0x100);
        u16(t + 2, (fid - 1) / 0xFF00 + 0x100);
        ptr(at, t);
    }
};

// The Warden Coat entry SylvariFemale uses in the live file.
constexpr uint64_t kWardenToken = 0x00000348C28A32A3ull;

CompositeBuilder one_race() {
    CompositeBuilder c;
    size_t race = c.alloc(224);
    c.arr(28 + 36, 1, race);
    c.wstr(race + 0, "SylvariFemale");
    c.fileref(race + 140, 31210);  // skeletonFile
    size_t fd = c.fd = c.alloc(103);
    c.arr(race + 104, 1, fd);
    c.u64(fd + 0, kWardenToken);
    c.b[fd + 8] = 9;  // type
    c.fileref(fd + 18, 40405);
    c.fileref(fd + 34, 151449);
    c.fileref(fd + 42, 151451);
    c.fileref(fd + 50, 151453);
    c.fileref(fd + 74, 151455);
    c.fileref(fd + 82, 151457);
    c.u32(fd + 94, 2048);  // hideFlags
    c.b[fd + 102] = 2;     // blitRectIndex
    return c;
}

} // namespace

CM_TEST(composite, parses_race_and_file_data) {
    CompositeBuilder c = one_race();
    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    CHECK_EQ(comp->races.size(), size_t{1});
    const CompositeRace* r = comp->race("SylvariFemale");
    CHECK(r != nullptr);
    CHECK(comp->race("Nope") == nullptr);
    CHECK_EQ(r->skeleton_file, 31210u);
    auto it = r->file_data.find(kWardenToken);
    CHECK(it != r->file_data.end());
    const CompositeFileData& f = it->second;
    CHECK_EQ(f.token, kWardenToken);
    CHECK_EQ(int(f.type), 9);
    CHECK_EQ(f.mesh_base, 40405u);
    CHECK_EQ(f.mesh_overlap, 0u);
    CHECK(f.mask_dye == (std::array<uint32_t, 4>{151449, 151451, 151453, 0}));
    CHECK_EQ(f.texture_base, 151455u);
    CHECK_EQ(f.texture_normal, 151457u);
    CHECK_EQ(f.hide_flags, 2048u);
    CHECK_EQ(int(f.blit_set), 2);
}

CM_TEST(composite, parses_blit_rect_sets) {
    CompositeBuilder c = one_race();
    size_t set = c.alloc(40);
    c.arr(28 + 12, 1, set);
    c.wstr(set + 0, "ArmorHeavy");
    c.u32(set + 8, 1024);
    c.u32(set + 12, 1024);
    size_t rects = c.alloc(32);
    uint32_t vals[8] = {0, 512, 384, 1024, 896, 256, 1024, 512};
    for (int i = 0; i < 8; ++i) c.u32(rects + 4 * i, vals[i]);
    c.arr(set + 28, 2, rects);
    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    CHECK_EQ(comp->blit_sets.size(), size_t{1});
    const BlitRectSet& s = comp->blit_sets[0];
    CHECK_EQ(s.name, std::string("ArmorHeavy"));
    CHECK_EQ(s.width, 1024u);
    CHECK_EQ(s.rects.size(), size_t{2});
    CHECK_EQ(s.rects[1].x0, 896u);
    CHECK_EQ(s.rects[1].y1, 512u);
}

CM_TEST(composite, fileref_zero_and_unset) {
    CompositeBuilder c = one_race();
    // maskDye4 stays a null pointer; maskCut points at a record whose high half is < 0x100.
    size_t rec = c.alloc(4);
    c.u16(rec, 0x0123);
    c.u16(rec + 2, 0x00FF);
    c.ptr(c.fd + 66, rec);
    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    const CompositeFileData& f = comp->race("SylvariFemale")->file_data.at(kWardenToken);
    CHECK_EQ(f.mask_dye[3], 0u);
    CHECK_EQ(f.mask_cut, 0u);
}

CM_TEST(composite, bad_pointer_is_nullopt) {
    CompositeBuilder c = one_race();
    c.arr(28 + 36, 1, 1u << 20);  // raceSexData far past the end
    CHECK(!parse_composite(c.b).has_value());
}

CM_TEST(composite, wrong_container_is_nullopt) {
    CompositeBuilder c("cntc");
    CHECK(!parse_composite(c.b).has_value());
}

CM_TEST(composite, rejects_other_layout_versions) {
    CompositeBuilder c = one_race();
    c.u16(20, 20);
    std::string error;
    CHECK(!parse_composite(c.b, &error).has_value());
    CHECK_EQ(error, std::string("comp chunk v20, parser knows v19"));
    c.u16(20, 0x113);
    CHECK(!parse_composite(c.b, &error).has_value());
    CHECK_EQ(error, std::string("comp chunk v275, parser knows v19"));
    c.u16(20, 19);
    c.u16(2, 1);
    CHECK(!parse_composite(c.b).has_value());
}

CM_TEST(composite, reads_v20_race_and_file_data_fields) {
    CompositeBuilder c = one_race();
    const size_t race = 2048;
    c.u64(race + 8, 0x12345678ABCDEFull);
    c.u64(race + 16, 0x9876543210ull);
    c.u32(race + 116, 0x13579BDF);
    c.u32(race + 188, 0x2468ACE0);
    const size_t beards = c.alloc(16);
    c.arr(race + 24, 2, beards);
    c.u64(beards, 0x435432032012Full);
    c.u64(beards + 8, 0x86754ull);
    const size_t files = c.alloc(16);
    c.arr(race + 48, 2, files);
    c.wstr(files, "Average");
    c.wstr(files + 8, "Thin");
    c.wstr(race + 72, "Eye palette");
    c.wstr(race + 132, "Hair palette");
    c.wstr(race + 160, "Skin palette");
    c.wstr(race + 168, "Pattern palette");
    const size_t overrides = c.alloc(32);
    c.arr(race + 212, 2, overrides);
    c.u64(overrides, 0x823234ull);
    c.fileref(overrides + 8, 2000001);
    c.u64(overrides + 16, 0x823235ull);
    c.b[c.fd + 9] = 0xA3;
    c.u64(c.fd + 10, 0x12345678AA45ull);

    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    const auto& r = comp->races.at(0);
    CHECK_EQ(r.name_token, 0x12345678ABCDEFull);
    CHECK_EQ(r.base_head_token, 0x9876543210ull);
    CHECK_EQ(r.flags, 0x13579BDFu);
    CHECK_EQ(r.type, 0x2468ACE0u);
    CHECK(r.beards == (std::vector<uint64_t>{0x435432032012Full, 0x86754ull}));
    CHECK(r.body_bone_scale_files == (std::vector<std::string>{"Average", "Thin"}));
    CHECK_EQ(r.eye_color_palette, std::string("Eye palette"));
    CHECK_EQ(r.hair_color_palette, std::string("Hair palette"));
    CHECK_EQ(r.skin_color_palette, std::string("Skin palette"));
    CHECK_EQ(r.skin_pattern_palette, std::string("Pattern palette"));
    CHECK_EQ(r.anim_overrides.size(), size_t{2});
    CHECK_EQ(r.anim_overrides[0].anim_role, 0x823234ull);
    CHECK_EQ(r.anim_overrides[0].file_id, 2000001u);
    CHECK_EQ(r.anim_overrides[1].anim_role, 0x823235ull);
    CHECK_EQ(r.anim_overrides[1].file_id, 0u);
    const auto& fd = r.file_data.at(kWardenToken);
    CHECK_EQ(int(fd.flags), 0xA3);
    CHECK_EQ(fd.anim_role_override, 0x12345678AA45ull);
}

CM_TEST(composite, reads_body_and_face_bone_params_and_morph_weights) {
    CompositeBuilder c = one_race();
    const size_t morphs = c.alloc(24);
    c.u64(morphs, 0x0123456789ABCDEFull);
    c.f32(morphs + 8, -0.75f);
    c.u64(morphs + 12, 0x44082213ull);
    c.f32(morphs + 20, 0.25f);
    const size_t presets = c.alloc(48);
    c.arr(2048 + 36, 1, presets);
    c.arr(2048 + 80, 1, presets + 24);
    c.arr(presets + 12, 2, morphs);  // negative self-relative pointer
    c.arr(presets + 36, 1, morphs + 12);
    const size_t group = c.alloc(24);
    c.arr(presets, 1, group);
    c.u64(group, 0x1412ull);
    c.f32(group + 8, 0.5f);
    const size_t sub = c.alloc(53);
    c.arr(group + 12, 1, sub);
    c.u64(sub, 0x35476288512ull);
    c.b[sub + 8] = 2;
    c.f32(sub + 9, 1.0f);
    c.f32(sub + 13, -1.0f);
    for (int i = 0; i < 9; ++i) c.f32(sub + 17 + 4 * i, 0.25f * i);

    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    const auto& r = comp->races.at(0);
    const auto& body = r.body_bone_scales.at(0);
    CHECK_EQ(body.groups.at(0).token, 0x1412ull);
    CHECK_EQ(body.groups.at(0).weight, 0.5f);
    const auto& param = body.groups.at(0).subs.at(0);
    CHECK_EQ(param.bone, 0x35476288512ull);
    CHECK_EQ(int(param.flag), 2);
    CHECK_EQ(param.max, 1.0f);
    CHECK_EQ(param.min, -1.0f);
    CHECK(param.values == (std::array<float, 9>{0, .25f, .5f, .75f, 1, 1.25f, 1.5f, 1.75f, 2}));
    CHECK_EQ(body.morph_weights.size(), size_t{2});
    CHECK_EQ(body.morph_weights[0].name, 0x0123456789ABCDEFull);
    CHECK_EQ(body.morph_weights[0].value, -0.75f);
    CHECK_EQ(body.morph_weights[1].name, 0x44082213ull);
    CHECK_EQ(r.face_bone_scales.at(0).morph_weights.at(0).value, 0.25f);

    c.arr(presets + 12, 2, c.b.size() - 12);  // only the first weight fits
    comp = parse_composite(c.b);
    CHECK(comp.has_value());
    CHECK(comp->races[0].body_bone_scales[0].morph_weights.empty());
    CHECK_EQ(comp->races[0].body_bone_scales[0].groups.size(), size_t{1});
    CHECK_EQ(comp->races[0].face_bone_scales[0].morph_weights.size(), size_t{1});
    c.u64(presets + 16, 0);  // non-empty array with a null pointer
    comp = parse_composite(c.b);
    CHECK(comp.has_value());
    CHECK(comp->races[0].body_bone_scales[0].morph_weights.empty());

    c.u64(group + 16, 0);  // the required bone-scale groups still reject bad pointers
    CHECK(!parse_composite(c.b).has_value());
}

CM_TEST(composite, live_sylvari_female_warden_coat) {
    const char* env = std::getenv("GW2_TEST_DAT");
    if (!env || !*env) SKIP_NO_DATA("set GW2_TEST_DAT to run against a real Gw2.dat");
    Gw2Dat dat;
    load_dat_file(dat, env);
    auto comp = parse_composite(castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, kCompositeFile, "cmpc")));
    CHECK(comp.has_value());
    CHECK_EQ(comp->races.size(), size_t{29});
    const CompositeRace* sf = comp->race("SylvariFemale");
    CHECK(sf != nullptr);
    const CompositeFileData& coat = sf->file_data.at(kWardenToken);
    CHECK_EQ(coat.mesh_base, 40405u);
    CHECK_EQ(coat.texture_base, 151455u);
    CHECK(coat.mask_dye == (std::array<uint32_t, 4>{151449, 151451, 151453, 0}));
    CHECK_EQ(comp->race("HumanMale")->file_data.at(0x0125089844F38644ull).mesh_base, 2693820u);
    CHECK(comp->blit_sets.size() >= 4);
    CHECK_EQ(comp->blit_sets[2].name, std::string("ArmorHeavy"));
}

CM_TEST(composite, live_race_beards_animation_roles_and_morphs) {
    const char* env = std::getenv("GW2_TEST_DAT");
    if (!env || !*env) SKIP_NO_DATA("set GW2_TEST_DAT to run against a real Gw2.dat");
    Gw2Dat dat;
    load_dat_file(dat, env);
    auto comp = parse_composite(castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, kCompositeFile, "cmpc")));
    CHECK(comp.has_value());
    const auto* human = comp->race("HumanMale");
    const auto* norn = comp->race("NornMale");
    const auto* charr = comp->race("CharrFemale");
    CHECK(human != nullptr && norn != nullptr && charr != nullptr);
    CHECK_EQ(human->beards.size(), size_t{24});
    CHECK_EQ(norn->beards.size(), size_t{15});
    CHECK(charr->beards.empty());
    CHECK_EQ(human->beards.at(0), 0x8CE09DE8ull);  // hoganfb
    CHECK_EQ(norn->beards.at(14), 0x46A3DCBull);    // knotfb
    CHECK_EQ(human->file_data.at(human->beards.at(0)).mesh_base, 36674u);
    CHECK_EQ(norn->file_data.at(norn->beards.at(14)).mesh_base, 3118945u);
    CHECK_EQ(human->eye_color_palette, std::string("Gw2.Common.Color.Eye Color Human"));
    CHECK_EQ(norn->eye_color_palette, std::string("Gw2.Common.Color.Eye Color Norn"));
    CHECK_EQ(norn->hair_color_palette, std::string("Gw2.Common.Color.Hair Human"));
    CHECK_EQ(norn->skin_color_palette, std::string("Gw2.Common.Color.Skin Norn"));
    CHECK_EQ(norn->skin_pattern_palette, std::string("Gw2.Common.Color.Tattoo Norn"));
    CHECK_EQ(human->body_bone_scale_files.at(0), std::string("Average"));
    CHECK_EQ(norn->body_bone_scale_files.at(0), std::string("Big"));
    CHECK_EQ(human->anim_overrides.size(), size_t{71});
    CHECK_EQ(norn->anim_overrides.size(), size_t{70});
    CHECK_EQ(human->anim_overrides.at(0).anim_role, 0x822432ull);  // raidh
    CHECK_EQ(human->anim_overrides.at(0).file_id, 1674569u);
    CHECK_EQ(norn->anim_overrides.at(0).anim_role, 0x822432ull);
    CHECK_EQ(norn->anim_overrides.at(0).file_id, 1674924u);
    const auto& boot = human->file_data.at(0x1250520582ull);  // bladehib
    CHECK_EQ(int(boot.flags), 4);
    CHECK_EQ(boot.anim_role_override, human->anim_overrides.at(0).anim_role);
    const auto& lips = human->face_bone_scales.at(33).morph_weights.at(0);
    CHECK_EQ(lips.name, 0x8A11379C12Cull);  // lipswidth
    CHECK_EQ(lips.value, -0.05f);
    const auto& teeth = charr->body_bone_scales.at(0).morph_weights.at(0);
    CHECK_EQ(teeth.name, 0x5D2668A14B4ull);  // teethsize
    CHECK_EQ(teeth.value, 1.0f);
}

CM_TEST(composite, parses_skin_styles_faces_and_hair) {
    CompositeBuilder c = one_race();
    size_t race = 2048;  // one_race() allocates the race first
    size_t styles = c.alloc(32);
    for (int k = 0; k < 4; ++k) c.u64(styles + 8 * k, 0x6272573ull + k);
    c.arr(race + 176, 1, styles);  // skinStyles
    size_t faces = c.alloc(16);
    c.u64(faces, 0x136513ull);
    c.u64(faces + 8, 0x262cab0ull);
    c.arr(race + 92, 2, faces);
    size_t hair = c.alloc(8);
    c.u64(hair, 0x285c822ull);
    c.arr(race + 120, 1, hair);
    size_t ears = c.alloc(8);
    c.u64(ears, 0x4b3ab8b6ull);
    c.arr(race + 60, 1, ears);
    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    const CompositeRace* r = comp->race("SylvariFemale");
    CHECK_EQ(r->skin_styles.size(), size_t{1});
    CHECK_EQ(r->skin_styles[0][0], 0x6272573ull);
    CHECK_EQ(r->skin_styles[0][3], 0x6272576ull);
    CHECK(r->faces == (std::vector<uint64_t>{0x136513ull, 0x262cab0ull}));
    CHECK(r->hair_styles == std::vector<uint64_t>{0x285c822ull});
    CHECK(r->ears == std::vector<uint64_t>{0x4b3ab8b6ull});
}

CM_TEST(composite, live_sylvari_female_body_and_head) {
    const char* env = std::getenv("GW2_TEST_DAT");
    if (!env || !*env) SKIP_NO_DATA("set GW2_TEST_DAT to run against a real Gw2.dat");
    Gw2Dat dat;
    load_dat_file(dat, env);
    auto comp = parse_composite(castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, kCompositeFile, "cmpc")));
    const CompositeRace* sf = comp->race("SylvariFemale");
    CHECK_EQ(sf->skin_styles.size(), size_t{2});
    CHECK_EQ(sf->skin_styles[0][0], 0x6272573ull);  // chest
    CHECK_EQ(sf->file_data.at(sf->skin_styles[0][0]).mesh_base, 41502u);
    CHECK_EQ(sf->faces.size(), size_t{21});
    CHECK_EQ(sf->hair_styles.size(), size_t{38});
    CHECK_EQ(int(sf->file_data.at(sf->faces[0]).type), 5);
}

CM_TEST(composite, a_bad_variants_array_leaves_the_rest_of_the_composite_intact) {
    CompositeBuilder c = one_race();
    size_t race = 2048;  // one_race() allocates the race first
    c.arr(race + 200, 2, 1u << 20);  // variants pointer far past the buffer
    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    const CompositeRace* r = comp->race("SylvariFemale");
    CHECK(r != nullptr);
    CHECK_EQ(r->skeleton_file, 31210u);
    CHECK(r->file_data.find(kWardenToken) != r->file_data.end());
    CHECK(r->variants.empty());
}

CM_TEST(composite, bad_display_pointers_leave_race_data_usable) {
    CompositeBuilder c = one_race();
    const size_t race = 2048;
    c.ptr(race + 72, 1u << 20);  // eye palette
    c.wstr(race + 132, "Hair");
    c.arr(race + 48, 1, 1u << 20);  // body bone scale files
    const size_t anim = c.alloc(16);
    c.arr(race + 212, 1, anim);
    c.ptr(anim + 8, 1u << 20);  // animation override's file reference

    const auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    const auto* parsed = comp->race("SylvariFemale");
    CHECK(parsed != nullptr);
    CHECK(parsed->eye_color_palette.empty());
    CHECK_EQ(parsed->hair_color_palette, std::string("Hair"));
    CHECK(parsed->body_bone_scale_files.empty());
    CHECK(parsed->anim_overrides.empty());
    CHECK(parsed->file_data.count(kWardenToken) == 1);
}

CM_TEST(composite, a_bad_file_data_table_still_fails_the_composite) {
    CompositeBuilder c = one_race();
    size_t race = 2048;  // one_race() allocates the race first
    c.arr(race + 104, 1, 1u << 20);  // fileData pointer far past the buffer
    CHECK(!parse_composite(c.b).has_value());
}

CM_TEST(composite, parses_race_variants) {
    CompositeBuilder c = one_race();
    size_t race = 2048;  // one_race() allocates the race first
    c.u64(race + 192, 0x1234567ull);  // variantRefRace
    constexpr size_t kVar = 57, kComp = 28;
    size_t vars = c.alloc(2 * kVar);
    c.arr(race + 200, 2, vars);  // variants
    auto color = [&](size_t at, uint8_t base) { for (int i = 0; i < 5; ++i) c.b[at + i] = base + i; };
    // variant 0
    c.u64(vars, 0xABCDEF01ull);
    c.u32(vars + 8, 7);  // boneScaleIndex
    size_t comps = c.alloc(2 * kComp);
    c.arr(vars + 12, 2, comps);
    c.u64(comps, 0x11ull);
    for (int k = 0; k < 4; ++k) color(comps + 8 + 5 * k, 10 + 10 * k);
    c.u64(comps + kComp, 0x22ull);
    for (int k = 0; k < 4; ++k) color(comps + kComp + 8 + 5 * k, 100 + 10 * k);
    color(vars + 24, 1);   // eye
    color(vars + 29, 20);  // hair
    color(vars + 34, 30);  // hair2
    color(vars + 39, 40);  // pattern
    color(vars + 44, 50);  // skin
    c.u32(vars + 49, 3);   // skinIndex
    c.u32(vars + 53, 5);   // skinStyle
    // variant 1: no components
    c.u64(vars + kVar, 0x99ull);
    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    const CompositeRace* r = comp->race("SylvariFemale");
    CHECK_EQ(r->variant_ref_race, 0x1234567ull);
    CHECK_EQ(r->variants.size(), size_t{2});
    const CompositeVariant& v = r->variants[0];
    CHECK_EQ(v.token, 0xABCDEF01ull);
    CHECK_EQ(v.bone_scale_index, 7u);
    CHECK_EQ(v.components.size(), size_t{2});
    CHECK_EQ(v.components[0].token, 0x11ull);
    CHECK_EQ(int(v.components[0].colors[0].brightness), 10);
    CHECK_EQ(int(v.components[0].colors[3].lightness), 44);
    CHECK_EQ(v.components[1].token, 0x22ull);
    CHECK_EQ(int(v.components[1].colors[2].hue), 122);
    CHECK_EQ(int(v.eye.brightness), 1);
    CHECK_EQ(int(v.hair.contrast), 21);
    CHECK_EQ(int(v.hair2.hue), 32);
    CHECK_EQ(int(v.pattern.saturation), 43);
    CHECK_EQ(int(v.skin.brightness), 50);
    CHECK_EQ(int(v.skin.lightness), 54);
    CHECK_EQ(v.skin_index, 3u);
    CHECK_EQ(v.skin_style, 5u);
    CHECK_EQ(r->variants[1].token, 0x99ull);
    CHECK(r->variants[1].components.empty());
}

CM_TEST(composite, reads_the_root_config_version_colors_and_shared_bone_scales) {
    CompositeBuilder c = one_race();
    c.u16(28 + 48, 15);  // configVersion
    const size_t colors = c.alloc(8);
    c.u32(colors, 7);
    c.u32(colors + 4, 1243);
    c.arr(28 + 0, 2, colors);
    const size_t shared = c.alloc(48);
    c.arr(28 + 24, 2, shared);
    const size_t group = c.alloc(24);
    c.arr(shared + 24, 1, group);  // the second preset has one region
    c.u64(group, 0x1412ull);
    c.f32(group + 8, 0.5f);
    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    CHECK_EQ(comp->chunk_version, 19u);
    CHECK_EQ(comp->config_version, 15u);
    CHECK(comp->armor_color_ids == (std::vector<uint32_t>{7, 1243}));
    CHECK_EQ(comp->bone_scales.size(), size_t{2});
    CHECK(comp->bone_scales[0].groups.empty());
    CHECK_EQ(comp->bone_scales[1].groups.at(0).token, 0x1412ull);

    // A broken shared table or colour list is left empty; the races still read.
    c.arr(28 + 24, 2, 1u << 20);
    c.arr(28 + 0, 2, 1u << 20);
    comp = parse_composite(c.b);
    CHECK(comp.has_value());
    CHECK(comp->bone_scales.empty());
    CHECK(comp->armor_color_ids.empty());
    CHECK_EQ(comp->races.size(), size_t{1});
}

CM_TEST(composite, live_root_versions_and_shared_bone_scales) {
    const char* env = std::getenv("GW2_TEST_DAT");
    if (!env || !*env) SKIP_NO_DATA("set GW2_TEST_DAT to run against a real Gw2.dat");
    Gw2Dat dat;
    load_dat_file(dat, env);
    auto comp = parse_composite(castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, kCompositeFile, "cmpc")));
    CHECK(comp.has_value());
    CHECK_EQ(comp->chunk_version, 19u);
    std::printf("[composite] config version %u, %zu shared bone scales, %zu armor colour ids, %zu blit sets\n",
                comp->config_version, comp->bone_scales.size(), comp->armor_color_ids.size(), comp->blit_sets.size());
    CHECK(comp->config_version > 0);
    CHECK(!comp->bone_scales.empty());
    for (const BlitRectSet& s : comp->blit_sets) {
        std::printf("[composite]   %s %ux%u: %zu rects, %zu rectIndex bytes:", s.name.c_str(), s.width, s.height,
                    s.rects.size(), s.rect_index.size());
        for (uint8_t v : s.rect_index) std::printf(" %u", unsigned{v});
        std::printf("\n");
    }
}

CM_TEST(composite, keeps_every_file_data_entry_when_a_name_repeats) {
    CompositeBuilder c = one_race();
    const size_t two = c.alloc(2 * 103);
    c.u64(two, kWardenToken);
    c.b[two + 8] = 9;
    c.u64(two + 103, kWardenToken);
    c.b[two + 103 + 8] = 12;
    c.arr(2048 + 104, 2, two);
    auto comp = parse_composite(c.b);
    CHECK(comp.has_value());
    const CompositeRace& r = comp->races.at(0);
    CHECK_EQ(r.file_data.size(), size_t{1});
    CHECK_EQ(int(r.file_data.at(kWardenToken).type), 9);  // the first entry
    CHECK_EQ(r.file_data_entries.size(), size_t{2});
    CHECK_EQ(int(r.file_data_entries[1].type), 12);
}
