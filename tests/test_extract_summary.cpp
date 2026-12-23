/// @file
/// @brief Tests for the extract layer's signature sniffing and packfile summaries.
///
/// Uses the layer's internal header: these are the seams between the split
/// format files, and they are exactly the parts where a wrong answer is silent
/// (an unrecognized texture just shows as hex, a mis-parsed PIMG shows an empty
/// atlas) rather than loud.

#include "test_framework.h"

#include "castlemist/format/content_schema.h"
#include "internal.h"

#include <nlohmann/json.hpp>

#include "castlemist/extract/cinematic.h"
#include "castlemist/extract/content_names.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

using namespace castlemist::extract;

namespace {

std::vector<uint8_t> bytes(std::initializer_list<int> v) {
    std::vector<uint8_t> b;
    for (int x : v) b.push_back(uint8_t(x));
    return b;
}

/// @brief A packfile with one chunk, for the summary parsers to reject or accept.
std::vector<uint8_t> packfile(const char* container, const char* chunk, size_t payload = 32) {
    std::vector<uint8_t> f{'P', 'F', 0x0A, 0x00, 0, 0, 12, 0};
    for (int i = 0; i < 4; ++i) f.push_back(uint8_t(container[i]));
    for (int i = 0; i < 4; ++i) f.push_back(uint8_t(chunk[i]));
    uint32_t size = uint32_t(8 + payload);
    for (int i = 0; i < 4; ++i) f.push_back(uint8_t(size >> (8 * i)));
    f.push_back(1); f.push_back(0);   // chunk version
    f.push_back(16); f.push_back(0);  // chunk header size
    f.push_back(0); f.push_back(0); f.push_back(0); f.push_back(0);
    f.resize(f.size() + payload, 0);
    return f;
}

void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}

/// @brief One page of the synthetic PIMG below: a texture (fileId != 0) or a solid
///        colour, stored B, G, R, A.
struct SynthPage { int cx, cy; uint32_t fileId; uint8_t bgra[4]; };

/// @brief A PIMG packfile with a PGTB v3 table: one 64x64 DXT1 layer and @p pages
///        (the fields parse_pimg reads: layer, coord, filename, flags, solidColor).
std::vector<uint8_t> pimg(const std::vector<SynthPage>& pages) {
    const size_t chunk = 12, fb = chunk + 16, layer = fb + 32, pages0 = layer + 24;
    const size_t refs = pages0 + 24 * pages.size();
    std::vector<uint8_t> f(refs + 4 * pages.size(), 0);
    std::memcpy(f.data(), "PF", 2);
    f[2] = 0x01; f[6] = 12;                                  // 32-bit pointers, header size 12
    std::memcpy(f.data() + 8, "PIMG", 4);
    std::memcpy(f.data() + chunk, "PGTB", 4);
    put32(f, chunk + 4, uint32_t(f.size() - chunk - 8));
    f[chunk + 8] = 3;                                        // PGTB v3
    f[chunk + 10] = 16;                                      // chunk header size
    put32(f, fb, 1);                                         // layers: count, self-relative ptr
    put32(f, fb + 4, uint32_t(layer - (fb + 4)));
    put32(f, layer + 8, 64);                                 // strippedDims
    put32(f, layer + 12, 64);
    std::memcpy(f.data() + layer + 20, "DXT1", 4);           // strippedFormat
    put32(f, fb + 16, uint32_t(pages.size()));               // strippedPages: count, ptr
    put32(f, fb + 20, uint32_t(pages0 - (fb + 20)));
    for (size_t i = 0; i < pages.size(); ++i) {
        const size_t pp = pages0 + 24 * i, ref = refs + 4 * i;
        const SynthPage& pg = pages[i];
        put32(f, pp + 4, uint32_t(pg.cx));
        put32(f, pp + 8, uint32_t(pg.cy));
        if (pg.fileId) {                                     // filename -> {u16 lo, u16 hi}
            const uint32_t v = pg.fileId + 0xFF00FF, hi = v / 0xFF00, lo = v - 0xFF00 * hi;
            put32(f, pp + 12, uint32_t(ref - (pp + 12)));
            put32(f, ref, lo | (hi << 16));
        } else {
            put32(f, pp + 16, 1);                            // flags: 1 on every solid page in the archive
            std::memcpy(f.data() + pp + 20, pg.bgra, 4);
        }
    }
    return f;
}

/// @brief An AMSP packfile whose one metaSound names fileId @p file_id, laid out as
///        chunk v33 with 64-bit pointers reads it. @p version and @p wide change only
///        the chunk version and the PF pointer-size flag.
std::vector<uint8_t> amsp(uint32_t file_id, uint16_t version = 33, bool wide = true) {
    const size_t chunk = 12, ms0 = chunk + 72, fn0 = ms0 + 326, rec = fn0 + 36;
    std::vector<uint8_t> f(rec + 4, 0);
    std::memcpy(f.data(), "PF", 2);
    f[2] = wide ? 0x05 : 0x01;
    f[6] = 12;
    std::memcpy(f.data() + 8, "AMSP", 4);
    std::memcpy(f.data() + chunk, "AMSP", 4);
    put32(f, chunk + 4, uint32_t(f.size() - chunk - 8));
    f[chunk + 8] = uint8_t(version);
    put32(f, chunk + 60, 1);                              // metaSound: count, i64 ptr
    put32(f, chunk + 64, uint32_t(ms0 - (chunk + 64)));
    put32(f, ms0 + 60, 1);                                // fileName: count, i64 ptr
    put32(f, ms0 + 64, uint32_t(fn0 - (ms0 + 64)));
    put32(f, fn0 + 24, uint32_t(rec - (fn0 + 24)));       // fileName field -> {u16 lo, u16 hi}
    const uint32_t v = file_id + 0xFF00FF, hi = v / 0xFF00, lo = v - 0xFF00 * hi;
    put32(f, rec, lo | (hi << 16));
    return f;
}

} // namespace

CM_TEST(sniff, recognises_the_whole_atex_family) {
    for (const char* magic : {"ATEX", "ATTX", "ATEC", "ATEP", "ATEU", "ATET"}) {
        std::vector<uint8_t> a(magic, magic + 4);
        CHECK(is_atex_family(a));
        // The C-prefixed twins are the same format under a different magic.
        a[0] = 'C';
        CHECK(is_atex_family(a));
    }
}

CM_TEST(sniff, rejects_near_misses_and_short_buffers) {
    CHECK_FALSE(is_atex_family(bytes({'A', 'T', 'E'})));         // too short
    CHECK_FALSE(is_atex_family(bytes({'A', 'B', 'C', 'D'})));
    CHECK_FALSE(is_atex_family(bytes({'B', 'T', 'E', 'X'})));    // wrong first letter
    CHECK_FALSE(is_atex_family({}));
}

CM_TEST(sniff, recognises_the_still_image_signatures) {
    CHECK(is_png(bytes({0x89, 'P', 'N', 'G'})));
    CHECK_FALSE(is_png(bytes({0x88, 'P', 'N', 'G'})));
    CHECK_FALSE(is_png(bytes({0x89, 'P'})));

    CHECK(is_jpeg(bytes({0xFF, 0xD8, 0xFF})));
    CHECK_FALSE(is_jpeg(bytes({0xFF, 0xD8})));

    CHECK(is_bmp(bytes({'B', 'M'})));
    CHECK_FALSE(is_bmp(bytes({'M', 'B'})));
    CHECK_FALSE(is_bmp(bytes({'B'})));
}

CM_TEST(sniff, names_the_common_dxgi_formats) {
    CHECK_EQ(std::string(dxgi_short_name(71)), std::string("BC1"));   // BC1_UNORM
    CHECK_EQ(std::string(dxgi_short_name(77)), std::string("BC3"));   // BC3_UNORM
    CHECK_EQ(std::string(dxgi_short_name(98)), std::string("BC7"));   // BC7_UNORM
    CHECK_EQ(std::string(dxgi_short_name(999)), std::string("DDS"));  // fallback
}

// 3DC / BC5 / ATI2 are all names for the same two-channel normal-map encoding;
// getting this wrong makes a normal map render as a diffuse texture.
CM_TEST(sniff, classifies_normal_map_formats) {
    CHECK(is_normal_format("3DCX/BC5"));
    CHECK(is_normal_format("BC5"));
    CHECK(is_normal_format("ATI2"));
    CHECK_FALSE(is_normal_format("DXT5"));
    CHECK_FALSE(is_normal_format("BC1"));
    CHECK_FALSE(is_normal_format(""));
}

CM_TEST(sniff, effect_detection_needs_both_greyscale_and_dark_regions) {
    // A colourful texture is never an effect mask.
    std::vector<uint8_t> colourful(4 * 4000);
    for (size_t i = 0; i + 3 < colourful.size(); i += 4) {
        colourful[i] = 200; colourful[i + 1] = 40; colourful[i + 2] = 90; colourful[i + 3] = 255;
    }
    CHECK_FALSE(looks_like_effect(colourful));

    // A uniformly bright greyscale texture is not one either -- no mask regions.
    std::vector<uint8_t> bright(4 * 4000, 220);
    CHECK_FALSE(looks_like_effect(bright));

    // Greyscale with large near-black areas is the glow/alpha-mask signature.
    std::vector<uint8_t> masky(4 * 4000, 0);
    for (size_t i = 0; i + 3 < masky.size() / 2; i += 4) {
        masky[i] = masky[i + 1] = masky[i + 2] = 240;
    }
    CHECK(looks_like_effect(masky));

    CHECK_FALSE(looks_like_effect({}));
}

CM_TEST(pimg, rejects_anything_that_is_not_a_pimg_packfile) {
    PimgAtlas atlas;
    CHECK_FALSE(parse_pimg({}, atlas));
    CHECK_FALSE(parse_pimg(bytes({'P', 'F'}), atlas));
    CHECK_FALSE(parse_pimg(packfile("MODL", "GEOM"), atlas));
    CHECK(atlas.pages.empty());
}

// A page with no texture carries one colour, stored BGRA. It is painted -- the gap
// between two textured pages is filled -- and a textured page that cannot be decoded
// still leaves its own square empty.
CM_TEST(pimg, paints_a_solid_colour_page_between_textured_ones) {
    const auto f = pimg({{0, 0, 2, {}}, {1, 0, 0, {0x10, 0x20, 0x30, 0xFF}}, {2, 0, 3, {}}});
    PimgAtlas atlas;
    CHECK(parse_pimg(f, atlas));
    CHECK_EQ(atlas.pages.size(), size_t(3));
    CHECK_EQ(atlas.pages[0].fileId, 2u);
    CHECK_EQ(atlas.pages[1].fileId, 0u);
    CHECK_EQ(atlas.pages[2].fileId, 3u);
    CHECK_EQ(int(atlas.pages[1].rgba[0]), 0x30);
    CHECK_EQ(int(atlas.pages[1].rgba[1]), 0x20);
    CHECK_EQ(int(atlas.pages[1].rgba[2]), 0x10);
    CHECK_EQ(int(atlas.pages[1].rgba[3]), 0xFF);
    CHECK_EQ(int(atlas.pages[0].rgba[3]), 0);
    CHECK_EQ(atlas.minX, 0);
    CHECK_EQ(atlas.maxX, 2);

    Gw2Dat none;  // no archive: neither texture decodes
    ExtractedEntry e;
    composite_pimg(atlas, none, e);
    CHECK_EQ(e.preview_width, 192u);
    CHECK_EQ(e.preview_height, 64u);
    auto px = [&](int x, int y) { return &e.preview_pixels[(size_t(y) * e.preview_width + x) * 4]; };
    for (int x : {64, 100, 127}) {
        CHECK_EQ(int(px(x, 32)[0]), 0x30);
        CHECK_EQ(int(px(x, 32)[1]), 0x20);
        CHECK_EQ(int(px(x, 32)[2]), 0x10);
        CHECK_EQ(int(px(x, 32)[3]), 0xFF);
    }
    CHECK_EQ(int(px(0, 32)[3]), 0);
    CHECK_EQ(int(px(63, 32)[3]), 0);
    CHECK_EQ(int(px(128, 32)[3]), 0);
}

// By default the canvas is the textured pages' rectangle: a solid page outside it is
// not painted and does not grow the canvas, and the info line counts it by colour.
CM_TEST(pimg, solid_pages_outside_the_textured_ones_are_cropped_and_reported) {
    PimgAtlas atlas;
    CHECK(parse_pimg(pimg({{1, 1, 2, {}}, {5, 1, 0, {0x10, 0x20, 0x30, 0xFF}}, {1, 0, 0, {0, 0, 0, 0x80}},
                           {2, 1, 0, {0, 0, 0, 0xFF}}, {3, 3, 0, {0, 0, 0, 0xFF}}}),
                     atlas));
    CHECK_EQ(atlas.cropMinX, 1);
    CHECK_EQ(atlas.cropMaxX, 1);
    CHECK_EQ(atlas.cropMinY, 1);
    CHECK_EQ(atlas.cropMaxY, 1);
    Gw2Dat none;  // no archive: the textured page does not decode
    ExtractedEntry e;
    composite_pimg(atlas, none, e);
    CHECK_EQ(e.preview_width, 64u);
    CHECK_EQ(e.preview_height, 64u);
    for (size_t i = 3; i < e.preview_pixels.size(); i += 4) CHECK_EQ(int(e.preview_pixels[i]), 0);
    CHECK(e.is_pimg_atlas);
    CHECK_FALSE(e.pimg_full_extent);  // the extent drawn, which the UI compares with the setting
    // Most common colour first; a tie keeps colour order.
    CHECK(e.preview_note == L"4 outer solid pages not shown (opaque black ×2, RGBA 0,0,0,128 ×1, "
                            L"RGBA 48,32,16,255 ×1)");
    const auto outer = pimg_outer_solid_pages(atlas);
    CHECK_EQ(outer.size(), size_t(3));
    if (outer.size() == 3) {
        CHECK_EQ(outer[0].count, size_t(2));
        CHECK_EQ(int(outer[0].rgba[3]), 0xFF);
    }
    // An atlas with nothing outside the crop has no note.
    PimgAtlas inside;
    CHECK(parse_pimg(pimg({{0, 0, 2, {}}, {1, 0, 0, {0, 0, 0, 0}}, {2, 0, 3, {}}}), inside));
    ExtractedEntry e2;
    composite_pimg(inside, none, e2);
    CHECK(e2.preview_note.empty());
    CHECK(pimg_outer_solid_pages(inside).empty());
    // Names: clear, opaque black, anything else as RGBA; one page is singular.
    CHECK(describe_outer_solid_pages({{{0, 0, 0, 0}, 1}}, false) == L"1 outer solid page not shown (clear ×1)");
    CHECK(describe_outer_solid_pages({{{0, 0, 0, 0xFF}, 3}, {{128, 128, 128, 128}, 2}}, true) ==
          L"5 outer solid pages shown (opaque black ×3, RGBA 128,128,128,128 ×2)");
    CHECK(describe_outer_solid_pages({}, false).empty());
}

// With full_atlas the grid is every page's extent: a solid page outside the textured
// ones grows the canvas and is painted there, so the preview is the whole atlas. An
// atlas of solid pages only is still an atlas, and crops to all of its pages.
CM_TEST(pimg, full_atlas_extends_the_canvas_to_every_page) {
    PimgAtlas atlas;
    CHECK(parse_pimg(pimg({{1, 1, 2, {}}, {5, 1, 0, {0x10, 0x20, 0x30, 0xFF}}, {1, 0, 0, {0, 0, 0, 0x80}}}), atlas));
    CHECK_EQ(atlas.minX, 1);
    CHECK_EQ(atlas.maxX, 5);
    CHECK_EQ(atlas.minY, 0);
    CHECK_EQ(atlas.maxY, 1);
    Gw2Dat none;  // no archive: the textured page does not decode
    ExtractedEntry e;
    composite_pimg(atlas, none, e, true);
    CHECK(e.pimg_full_extent);
    CHECK_EQ(e.preview_width, 5u * 64u);
    CHECK_EQ(e.preview_height, 2u * 64u);
    auto px = [&](int x, int y) { return &e.preview_pixels[(size_t(y) * e.preview_width + x) * 4]; };
    // The solid page at (5, 1): the canvas's bottom-right square, its colour stored BGRA.
    CHECK_EQ(int(px(4 * 64, 64)[0]), 0x30);
    CHECK_EQ(int(px(5 * 64 - 1, 2 * 64 - 1)[2]), 0x10);
    CHECK_EQ(int(px(5 * 64 - 1, 2 * 64 - 1)[3]), 0xFF);
    // The half-transparent black page at (1, 0) above the textured one, top left.
    CHECK_EQ(int(px(0, 0)[3]), 0x80);
    CHECK_EQ(int(px(63, 63)[3]), 0x80);
    // The undecoded texture's square, and the squares no page covers, stay clear.
    CHECK_EQ(int(px(32, 64 + 32)[3]), 0);
    CHECK_EQ(int(px(2 * 64 + 32, 32)[3]), 0);
    // The pages outside the crop are still named, as shown.
    CHECK(e.preview_note == L"2 outer solid pages shown (RGBA 0,0,0,128 ×1, RGBA 48,32,16,255 ×1)");

    PimgAtlas solids;
    CHECK(parse_pimg(pimg({{3, 4, 0, {1, 2, 3, 4}}, {4, 4, 0, {5, 6, 7, 8}}}), solids));
    CHECK_EQ(solids.minX, 3);
    CHECK_EQ(solids.maxX, 4);
    CHECK_EQ(solids.minY, 4);
    CHECK_EQ(solids.cropMinX, 3);
    CHECK_EQ(solids.cropMaxX, 4);
    CHECK_EQ(solids.cropMinY, 4);
    CHECK_EQ(solids.cropMaxY, 4);
    ExtractedEntry es;
    composite_pimg(solids, none, es);
    CHECK_EQ(es.preview_width, 128u);
    CHECK(es.preview_note.empty());
}

// A canvas scaled down by a factor that does not divide the tile size still has no
// seams: each page runs from its own edge to the next page's.
CM_TEST(pimg, downscaled_pages_meet_without_seams) {
    std::vector<SynthPage> row;
    for (int x = 0; x < 48; ++x) row.push_back({x, 0, 0, {0, 0, 0xFF, 0xFF}});
    PimgAtlas atlas;
    CHECK(parse_pimg(pimg(row), atlas));
    Gw2Dat none;
    ExtractedEntry e;
    composite_pimg(atlas, none, e);
    CHECK(e.preview_width < 48u * 64u);  // scaled down by about 2/3
    size_t clear = 0;
    for (size_t i = 3; i < e.preview_pixels.size(); i += 4) clear += e.preview_pixels[i] == 0;
    CHECK_EQ(clear, size_t(0));
}

CM_TEST(amsp, rejects_anything_that_is_not_an_amsp_packfile) {
    CHECK(parse_amsp_sound_ids({}).empty());
    CHECK(parse_amsp_sound_ids(packfile("ASND", "ASND")).empty());
}

// Chunk v33 with 64-bit pointers is read without a template.
CM_TEST(amsp, reads_v33_without_a_template) {
    std::string why = "stale";
    const auto ids = parse_amsp_sound_ids(amsp(123456), nullptr, &why);
    CHECK_EQ(ids.size(), size_t(1));
    if (!ids.empty()) CHECK_EQ(ids[0], 123456u);
    CHECK(why.empty());
}

// The same bytes under another chunk version, or with 32-bit pointers, are not read
// with v33's offsets: without a template there is no result, and a reason.
CM_TEST(amsp, other_versions_need_the_template) {
    std::string why;
    CHECK(parse_amsp_sound_ids(amsp(123456, 29), nullptr, &why).empty());
    CHECK(why.find("AMSP v29") != std::string::npos);
    CHECK(why.find("struct template") != std::string::npos);
    CHECK(parse_amsp_sound_ids(amsp(123456, 33, false), nullptr, &why).empty());
    CHECK(why.find("AMSP v33 (32-bit pointers)") != std::string::npos);
    // A template that has no AMSP layout reads nothing either, and says so.
    const nlohmann::json none = {{"chunks", nlohmann::json::object()}, {"types", nlohmann::json::object()}};
    CHECK(parse_amsp_sound_ids(amsp(123456, 29), &none, &why).empty());
    CHECK_FALSE(why.empty());
}

CM_TEST(cntc, rejects_anything_that_is_not_a_cntc_packfile) {
    CHECK(parse_cntc_summary({}).empty());
    CHECK(parse_cntc_summary(packfile("MODL", "GEOM")).empty());
    CHECK(cntc_referenced_asset_ids(packfile("MODL", "GEOM"), 100, {}).empty());
    CHECK(parse_cntc_objects(packfile("MODL", "GEOM"), 100, {}).empty());
}

// Counts and pointers that lead anywhere at all: nothing outside the file is read.
CM_TEST(cntc, wild_counts_and_pointers_stay_inside_the_file) {
    for (const int64_t rel : {int64_t{-1}, int64_t{-5}, int64_t{-300}, INT64_MAX, INT64_MIN, int64_t{8}}) {
        std::vector<uint8_t> d(28 + 4 + 11 * 12 + 64, 0xFF);
        const auto put16 = [&](size_t at, uint16_t v) { std::memcpy(d.data() + at, &v, 2); };
        std::memcpy(d.data(), "PF", 2);
        put16(2, 5);
        put16(6, 12);
        std::memcpy(d.data() + 8, "cntc", 4);
        std::memcpy(d.data() + 12, "Main", 4);
        for (size_t i = 0; i < 11; ++i) {
            // The content itself starts inside, so the lists are walked.
            const int64_t to = i == 10 ? 8 : rel;
            std::memcpy(d.data() + 28 + 4 + i * 12 + 4, &to, 8);
        }
        CHECK_FALSE(parse_cntc_summary(d).empty());
        CHECK(parse_cntc_objects(d, 100, {1, 2, 3}).size() <= 100);
        CHECK(cntc_referenced_asset_ids(d, 100, {1, 2, 3}).size() <= 100);
    }
}

CM_TEST(cntc, summary_reports_type_and_namespace_tables_independently) {
    constexpr size_t descriptors = 4 + 11 * 12;
    constexpr uint32_t item = castlemist::cschema::CONTENT_TYPE_ITEMS;
    constexpr size_t types = 28 + descriptors;
    constexpr size_t type_bytes = (item + 1) * 17;
    constexpr size_t root_row = types + type_bytes;
    constexpr size_t child_row = root_row + 16;
    constexpr size_t name = child_row + 16;
    auto d = packfile("cntc", "Main", descriptors + type_bytes + 32 + 12);
    const auto put_u32 = [&](size_t pos, uint32_t value) {
        for (size_t i = 0; i < 4; ++i) d[pos + i] = static_cast<uint8_t>(value >> (8 * i));
    };
    d[2] = 5;  // PF64
    put_u32(32, item + 1);
    put_u32(36, types - 36);
    put_u32(types + item * 17 + 4, 20);
    put_u32(types + item * 17 + 8, 44);
    put_u32(44, 2);
    put_u32(48, root_row - 48);
    put_u32(root_row, name - root_row);
    put_u32(root_row + 12, UINT32_MAX);
    put_u32(child_row, name + 10 - child_row);  // Non-null RefString16 pointing to a NUL.
    const std::u16string code = u"PhM58";
    for (size_t i = 0; i < code.size(); ++i) d[name + i * 2] = static_cast<uint8_t>(code[i]);

    constexpr auto item_warning =
        L"Warning: Item (type 35) dataId: game declares +44, Castlemist expects +40";
    auto summary = parse_cntc_summary(d);
    CHECK(summary.find(L"  [0] PhM58 (root)\r\n  [1] (empty)\r\n") != std::wstring::npos);
    CHECK(summary.find(L"Hash-verified namespace names") != std::wstring::npos);
    CHECK(summary.find(L"  [0] Gw2 (PhM58)\r\n") != std::wstring::npos);
    CHECK(summary.find(item_warning) != std::wstring::npos);

    put_u32(child_row + 12, 2);  // A parent outside the namespace table.
    summary = parse_cntc_summary(d);
    CHECK(summary.find(L"Warning: invalid cntc namespace table") != std::wstring::npos);
    CHECK(summary.find(item_warning) != std::wstring::npos);
    CHECK(summary.find(L"Namespaces:") == std::wstring::npos);
    CHECK(summary.find(L"Hash-verified namespace names") == std::wstring::npos);

    put_u32(child_row + 12, 0);
    put_u32(36, 0);  // A nonempty type table with a null pointer.
    summary = parse_cntc_summary(d);
    CHECK(summary.find(L"Warning: invalid cntc type table") != std::wstring::npos);
    CHECK(summary.find(L"  [0] PhM58 (root)\r\n  [1] (empty)\r\n") != std::wstring::npos);
    CHECK(summary.find(L"Hash-verified namespace names") != std::wstring::npos);
    CHECK(summary.find(L"  [0] Gw2 (PhM58)\r\n") != std::wstring::npos);
    CHECK(summary.find(item_warning) == std::wstring::npos);

    d[name] = 'X';  // A valid table with no matching root.
    summary = parse_cntc_summary(d);
    CHECK(summary.find(L"  [0] XhM58 (root)") != std::wstring::npos);
    CHECK(summary.find(L"Hash-verified namespace names") == std::wstring::npos);
}

CM_TEST(cntc, namespace_candidates_keep_literals_and_join_only_neighbors) {
    NamespaceCandidates words;
    words.add("BlackLion");
    words.add(L"Snow owl");
    words.add("vl8Av.4gynM");
    words.begin_variants();
    words.add("BlackLion");
    words.add(L"Snow owl");
    words.add("vl8Av.4gynM");
    const auto has_word = [&](std::u16string_view word) {
        return std::find(words.words().begin(), words.words().end(), word) != words.words().end();
    };
    CHECK(has_word(u"BlackLion"));
    CHECK(has_word(u"Lion"));
    CHECK(has_word(u"SnowOwl"));
    CHECK_FALSE(has_word(u"LionSnow"));
    CHECK_FALSE(has_word(u"vl8Av"));

    NamespaceCandidates capped(4);
    capped.add("BlackLion");
    capped.add(L"LaterSource");
    capped.begin_variants();
    capped.add("BlackLion");
    CHECK(capped.words() ==
          (std::vector<std::u16string>{u"World", u"Common", u"BlackLion", u"LaterSource"}));
    CHECK(capped.limited());
}

CM_TEST(cntc, namespace_devtool_words_preserve_phrases_and_bound_variants) {
    NamespaceCandidates words;
    const auto has_word = [&](std::u16string_view word) {
        return std::find(words.words().begin(), words.words().end(), word) != words.words().end();
    };
    words.add_devtool_words();
    CHECK(has_word(u"Strike Mission"));
    CHECK(has_word(u"Skyscale Toy Unlock - Volleyball"));
    CHECK(has_word(u"_Dialog"));
    CHECK(has_word(u"AudioZoneDef"));
    CHECK(has_word(u"SwordGroundCombat"));
    CHECK(has_word(u"HarathiCommander"));
    CHECK_FALSE(has_word(u"StrikeMission"));
    words.begin_variants();
    words.add_devtool_words();
    CHECK(has_word(u"StrikeMission"));
    CHECK(has_word(u"Strike_Mission"));
    CHECK(has_word(u"strike"));
    CHECK(has_word(u"WvWMountIntroEvent2019"));
    CHECK(has_word(u"Spawn_X06_Ch01B_Voyage_Prep_Crew_02"));
    CHECK(has_word(u"Voyage Prep"));
    CHECK(has_word(u"SkyscaleToyUnlockVolleyball"));
    CHECK_FALSE(has_word(u"MissionSunken"));
    CHECK_FALSE(words.limited());

    NamespaceCandidates capped(8);
    capped.add_devtool_words();
    CHECK(capped.limited());
    CHECK_EQ(capped.words().size(), 8u);
    CHECK(std::equal(capped.words().begin(), capped.words().end(), words.words().begin()));
}

CM_TEST(cntc, namespace_schema_words_include_all_rarities_and_armor_slots) {
    NamespaceCandidates words;
    add_namespace_schema_words(words, {});
    CHECK(std::find(words.words().begin(), words.words().end(), u"Ascended") != words.words().end());
    CHECK(std::find(words.words().begin(), words.words().end(), u"Shoulders") != words.words().end());
}

// Each summary parser is keyed to its own container: handing one another's
// packfile must produce nothing rather than a plausible-looking mis-parse.
CM_TEST(summaries, only_accept_their_own_container) {
    auto eula = packfile("eula", "eula");
    auto abix = packfile("ABIX", "BIDX");
    auto cscn = packfile("CSCN", "CSCN");

    CHECK(parse_eula_summary(abix).empty());
    CHECK(parse_eula_summary(cscn).empty());
    CHECK(parse_abix_summary(eula).empty());
    CHECK(parse_abix_summary(cscn).empty());
    CHECK(parse_cscn_summary(eula).empty());
    CHECK(parse_cscn_summary(abix).empty());
}

CM_TEST(summaries, describe_their_own_container) {
    CHECK_FALSE(parse_eula_summary(packfile("eula", "eula")).empty());
    CHECK_FALSE(parse_abix_summary(packfile("ABIX", "BIDX")).empty());
    CHECK_FALSE(parse_cscn_summary(packfile("CSCN", "CSCN")).empty());
}

namespace {

template<typename T>
void put_field(std::vector<uint8_t>& d, size_t at, T value) {
    std::memcpy(d.data() + at, &value, sizeof(value));
}

// Fixed offsets from the packed template, independent of the reader's layout math.
// Two groups and two tracks, with the keys in the second track of the second group.
std::vector<uint8_t> timeline(int version, bool wide) {
    auto d = packfile("CINP", "CSCN", 517 - 28);
    if (wide) d[2] |= 4;
    d[20] = uint8_t(version);
    auto array = [&](size_t field, uint32_t count, size_t first) {
        put_field(d, field, count);
        put_field(d, field + 4, uint32_t(first - field - 4));
    };
    array(36, 1, 128);
    put_field(d, 128, 0xf0123456789abcdeULL);
    array(128 + (wide ? 56 : 44), 2, 220);
    d[220 + (wide ? 36 : 28)] = 217; // unknown type with no tracks
    const size_t group = 220 + (wide ? 37 : 29);
    put_field(d, group, 0x123456789abcdef0ULL);
    array(group + (wide ? 24 : 20), 2, 320);
    d[group + (wide ? 36 : 28)] = 2;
    const size_t track = 320 + (wide ? 45 : 33);
    put_field(d, track, 0xfedcba9876543210ULL);
    d[track + (wide ? 44 : 32)] = 24;
    array(track + 8, 2, 430);
    array(track + (wide ? 20 : 16), 2, 462);
    size_t at = 430;
    for (float f : {-0.5f, 4.f, -1.f, 2.f, 3.f, 8.f, 9.f, -7.f, 1.f, 1.f, 3.f, 0.f}) {
        put_field(d, at, f);
        at += 4;
    }
    // Distinct scene-level group following the version-specific ResourceData.
    const size_t field = version <= 33 ? (wide ? 100 : 80) : (wide ? 108 : 84);
    put_field(d, field, uint32_t(480 - field));
    d[480 + (wide ? 36 : 28)] = 14;
    return d;
}

} // namespace

CM_TEST(cscn, tracks_v30_through_v36_at_both_pointer_widths) {
    for (int version = 30; version <= 36; ++version) {
        for (bool wide : {false, true}) {
            const auto d = timeline(version, wide);
            const auto scene = parse_cscn_tracks(d);
            CHECK(scene);
            CHECK_EQ(scene->version, version);
            CHECK(scene->trackGroup);
            CHECK_EQ(scene->trackGroup->type, 14);
            CHECK_EQ(scene->sequence.size(), 1u);
            const auto& seq = scene->sequence.front();
            CHECK_EQ(seq.name, 0xf0123456789abcdeULL);
            CHECK_EQ(seq.trackGroup.size(), 2u);
            CHECK_EQ(seq.trackGroup[0].type, 217);
            CHECK(seq.trackGroup[0].track.empty());
            const auto& g = seq.trackGroup[1];
            CHECK_EQ(g.name, 0x123456789abcdef0ULL);
            CHECK_EQ(g.type, 2);
            CHECK(g.kind == CinematicGroupKind::Camera);
            CHECK_EQ(g.track.size(), 2u);
            CHECK(g.track.front().curveKey.empty());
            const auto& t = g.track.back();
            CHECK_EQ(t.name, 0xfedcba9876543210ULL);
            CHECK_EQ(t.type, 24);
            CHECK_EQ(t.curveKey.size(), 2u);
            CHECK_EQ(t.curveKey[0].time, -0.5f);
            CHECK_EQ(t.curveKey[1].value, 8.f);
            CHECK_EQ(t.curveKey[1].inTangent, 9.f);
            CHECK_EQ(t.curveKey[1].outTangent, -7.f);
            CHECK_EQ(t.flagKey.size(), 2u);
            CHECK_EQ(t.flagKey[0].value, 1.f);
            CHECK_EQ(t.flagKey[1].time, 3.f);
            CHECK_EQ(t.flagKey[1].value, 0.f);
            CHECK(cscn_track_summary(d).find(L"camera 2") != std::wstring::npos);
        }
    }
}

CM_TEST(cscn, rejects_invalid_timeline_arrays_without_partial_results) {
    CHECK_FALSE(parse_cscn_tracks({}));
    CHECK_FALSE(parse_cscn_tracks(timeline(5, false)));  // v6 to v36 have a layout
    CHECK_FALSE(parse_cscn_tracks(timeline(37, true)));
    auto d = timeline(36, true);
    d.pop_back();
    CHECK_FALSE(parse_cscn_tracks(d)); // declared chunk extends beyond PF
    d = timeline(36, true);
    put_field(d, 108, 0ULL);
    put_field(d, 16, 457u); // final flag byte still exists in PF but outside CSCN
    CHECK_FALSE(parse_cscn_tracks(d));
    for (size_t field : {36, 184, 281, 373, 385}) {
        d = timeline(36, true);
        put_field(d, field, UINT32_MAX);
        CHECK_FALSE(parse_cscn_tracks(d));
        put_field(d, field, 1u);
        put_field(d, field + 4, 0ULL);
        CHECK_FALSE(parse_cscn_tracks(d));
        put_field(d, field + 4, -int64_t(field)); // before the root
        CHECK_FALSE(parse_cscn_tracks(d));
    }
    d = timeline(36, true);
    put_field(d, 108, INT64_MAX);
    CHECK_FALSE(parse_cscn_tracks(d));
    put_field(d, 108, -108LL); // non-null pointer to byte zero of the PF
    CHECK_FALSE(parse_cscn_tracks(d));
    put_field(d, 108, -80LL); // points into the fixed SceneData record
    CHECK_FALSE(parse_cscn_tracks(d));
    d = timeline(33, false);
    put_field(d, 22, uint16_t(12)); // inconsistent chunk header size
    CHECK_FALSE(parse_cscn_tracks(d));
    d = timeline(33, false);
    put_field(d, 16, 63u); // last byte of SceneData missing
    CHECK_FALSE(parse_cscn_tracks(d));
    // Curve time, value, inTangent and outTangent, then flag time and value.
    for (size_t at : {430, 434, 438, 442, 462, 474}) {
        d = timeline(36, false);
        put_field(d, at, 0x7fc00000u);
        CHECK_FALSE(parse_cscn_tracks(d));
    }
}

CM_TEST(cscn, bounds_shared_arrays_and_accepts_backward_pointers) {
    // Each sequence refers back to the same valid span of 17 empty groups.
    auto d = packfile("CINP", "CSCN", 600 + 256 * 52 - 28);
    d[20] = 36;
    put_field(d, 36, 256u);
    put_field(d, 40, 600u - 40u);
    for (int i = 0; i < 256; ++i) {
        const int field = 600 + i * 52 + 44;
        put_field(d, field, 17u);
        put_field(d, field + 4, 100 - (field + 4));
    }
    CHECK_FALSE(parse_cscn_tracks(d)); // expansion exceeds the per-scene group budget
    put_field(d, 36, 2u);
    auto scene = parse_cscn_tracks(d);
    CHECK(scene);
    CHECK_EQ(scene->sequence.size(), 2u);
    CHECK_EQ(scene->sequence[1].trackGroup.size(), 17u);
}

namespace {

// A narrow v36 scene of `size` bytes with no arrays yet. Strides: sequence 52
// (groups at +44), group 29 (tracks at +20), track 33 (curves +8, flags +16).
std::vector<uint8_t> narrow_scene(size_t size) {
    auto d = packfile("CINP", "CSCN", size - 28);
    d[20] = 36;
    return d;
}

void link(std::vector<uint8_t>& d, size_t field, uint32_t count, size_t first) {
    put_field(d, field, count);
    put_field(d, field + 4, uint32_t(first - field - 4));
}

} // namespace

// Each limit is accepted exactly at its value and rejected one step over.
CM_TEST(cscn, caps_sequences_tracks_per_group_and_keys_per_array) {
    auto d = narrow_scene(100 + 257 * 52);
    link(d, 36, 256, 100);
    CHECK(parse_cscn_tracks(d));
    link(d, 36, 257, 100);
    CHECK_FALSE(parse_cscn_tracks(d)); // more than 256 sequences

    // One sequence at 100 with one group at 160; its tracks start at 200.
    d = narrow_scene(200 + 513 * 33);
    link(d, 36, 1, 100);
    link(d, 144, 1, 160);
    link(d, 180, 512, 200);
    CHECK(parse_cscn_tracks(d));
    link(d, 180, 513, 200);
    CHECK_FALSE(parse_cscn_tracks(d)); // more than 512 tracks in one group

    // One track at 200 whose keys start at 300.
    d = narrow_scene(300 + 4097 * 16);
    link(d, 36, 1, 100);
    link(d, 144, 1, 160);
    link(d, 180, 1, 200);
    for (size_t field : {208, 216}) { // curve keys, then flag keys
        link(d, field, 4096, 300);
        CHECK(parse_cscn_tracks(d));
        link(d, field, 4097, 300);
        CHECK_FALSE(parse_cscn_tracks(d)); // more than 4,096 keys in one array
        put_field(d, field, 0u);
    }
}

CM_TEST(cscn, caps_expanded_tracks_and_keys_per_scene) {
    // 129 groups at 160 each share one span of 512 tracks at 4000:
    // 128 groups reach exactly 65,536 tracks.
    auto d = narrow_scene(4000 + 512 * 33);
    link(d, 36, 1, 100);
    for (size_t i = 0; i < 129; ++i) link(d, 160 + i * 29 + 20, 512, 4000);
    link(d, 144, 128, 160);
    auto scene = parse_cscn_tracks(d);
    CHECK(scene);
    CHECK_EQ(scene->sequence[0].trackGroup.size(), 128u);
    link(d, 144, 129, 160);
    CHECK_FALSE(parse_cscn_tracks(d)); // expansion exceeds the per-scene track budget

    // 65 tracks at 200 each share one span of 4,096 curve keys at 2400:
    // 64 tracks reach exactly 262,144 keys.
    d = narrow_scene(2400 + 4096 * 16);
    link(d, 36, 1, 100);
    link(d, 144, 1, 160);
    for (size_t i = 0; i < 65; ++i) link(d, 200 + i * 33 + 8, 4096, 2400);
    link(d, 180, 64, 200);
    scene = parse_cscn_tracks(d);
    CHECK(scene);
    CHECK_EQ(scene->sequence[0].trackGroup[0].track.size(), 64u);
    link(d, 180, 65, 200);
    CHECK_FALSE(parse_cscn_tracks(d)); // expansion exceeds the per-scene key budget
}

CM_TEST(cscn, rejects_a_packfile_header_shorter_than_its_fixed_fields) {
    // Drop the container fourcc and declare an 8-byte header, so the CSCN chunk
    // starts at byte 8. All pointers are self-relative and still resolve.
    auto d = timeline(36, false);
    d.erase(d.begin() + 8, d.begin() + 12);
    put_field(d, 6, uint16_t(8));
    CHECK_FALSE(parse_cscn_tracks(d));
}

CM_TEST(cscn, group_labels_and_scene_alias) {
    using enum CinematicGroupKind;
    CHECK(cscn_group_kind(35, 14) == Volume);
    CHECK(cscn_group_kind(35, 15) == Unknown);
    CHECK(cscn_group_kind(36, 14) == Video);
    CHECK(cscn_group_kind(36, 15) == Volume);
    CHECK(cscn_group_kind(36, 217) == Unknown);
    CHECK(cscn_group_kind(37, 14) == Unknown);
    auto d = timeline(36, false);
    put_field(d, 84, 249u - 84u);
    const auto scene = parse_cscn_tracks(d);
    CHECK(scene);
    CHECK_FALSE(scene->trackGroup);
    CHECK_EQ(cscn_track_summary(d), L"Tracks       2\r\n"
                                    L"  camera 2, unknown (217) 0\r\n"
                                    L"Keys         2 curve, 2 flag\r\n");
}

CM_TEST(cscn, track_summary_wraps_kinds_into_short_lines) {
    // One sequence with 13 empty groups of distinct types (type byte at +28).
    auto d = narrow_scene(200 + 13 * 29);
    link(d, 36, 1, 100);
    link(d, 144, 13, 200);
    const uint8_t types[] = {0, 1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12, 14};
    for (size_t i = 0; i < 13; ++i) d[200 + i * 29 + 28] = types[i];
    CHECK_EQ(cscn_track_summary(d),
             L"Tracks       0\r\n"
             L"  ambient light 0, audio 0, camera 0, camera cuts 0,\r\n"
             L"  colour filter 0, directional light 0, framing 0, image 0,\r\n"
             L"  model 0, screen effect 0, script 0, text 0, video 0\r\n"
             L"Keys         0 curve, 0 flag\r\n");
}

CM_TEST(cscn, subtitle_extraction_declines_non_cinematics) {
    std::vector<SubtitleLine> out;
    CHECK_FALSE(parse_cscn_subtitles({}, out));
    CHECK_FALSE(parse_cscn_subtitles(packfile("MODL", "GEOM"), out));
    CHECK(out.empty());

    int version = -1;
    uint32_t sequences = 99, text = 99;
    cscn_counts(packfile("MODL", "GEOM"), version, sequences, text);
    CHECK_EQ(version, 0);
    CHECK_EQ(sequences, 0u);
    CHECK_EQ(text, 0u);
}

CM_TEST(parallel_for, visits_every_index_exactly_once) {
    constexpr size_t kN = 1000;
    std::vector<int> hits(kN, 0);
    parallel_for(kN, [&](size_t i) { hits[i] += 1; });
    for (size_t i = 0; i < kN; ++i) CHECK_EQ(hits[i], 1);
}

CM_TEST(parallel_for, handles_the_degenerate_sizes) {
    int calls = 0;
    parallel_for(0, [&](size_t) { ++calls; });
    CHECK_EQ(calls, 0);
    parallel_for(1, [&](size_t i) { calls += int(i) + 1; });
    CHECK_EQ(calls, 1);
}
