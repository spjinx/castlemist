/// @file
/// @brief Tests for what the shell's web browser viewers show
///        (castlemist/ui/shell_web.h): the labels, the ICU and resource-pack chips,
///        filters and rows, the V8 and Flash facts, the hex dump, the image size
///        probe and decoding limit, the text language of a resource kind, and the
///        font sample sheet (with a font of Windows).
///
/// No Slint and no window here. The viewers are shown on real files by the web tour
/// (CASTLEMIST_SHELL_TOUR_WEB); the readers are tested in test_format_web.cpp.

#include "test_framework.h"

#include "castlemist/format/sdk_image.h"
#include "castlemist/format/web_inflate.h"
#include "castlemist/format/wic_image.h"
#include "castlemist/ui/shell_web.h"

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;
namespace web = castlemist::format::web;

namespace {

web::IcuData sample_icu() {
    web::IcuData icu;
    icu.ok = true;
    auto add = [&](const char* name, const char* tree, uint32_t size) { icu.entries.push_back({name, tree, 0, size}); };
    add("af.res", "", 1200);
    add("pool.res", "", 90000);
    add("brkitr/en.res", "brkitr", 300);
    add("brkitr/word.brk", "brkitr", 40000);
    add("curr/af.res", "curr", 800);
    add("curr/pool.res", "curr", 20000);
    return icu;
}

web::PakFile sample_pak() {
    web::PakFile pak;
    pak.ok = true;
    pak.version = 5;
    auto add = [&](uint16_t id, web::PakKind kind, uint64_t size, web::Packing packing = web::Packing::None, int alias = -1) {
        web::PakEntry e;
        e.id = id;
        e.kind = kind;
        e.size = size;
        e.stored = static_cast<uint32_t>(size);
        e.packing = packing;
        e.alias_of = alias;
        e.classified = true;
        pak.entries.push_back(e);
    };
    add(100, web::PakKind::Png, 4000);
    add(1200, web::PakKind::JavaScript, 9000, web::Packing::Brotli);
    add(1210, web::PakKind::JavaScript, 500, web::Packing::Gzip);
    add(12168, web::PakKind::Png, 300);
    add(30000, web::PakKind::Binary, 70);
    add(150, web::PakKind::Png, 4000, web::Packing::None, 0);   // an alias of 100
    pak.resources = 5;
    pak.aliases = 1;
    return pak;
}

void be32(std::vector<uint8_t>& v, uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<uint8_t>(x >> s));
}

/// A PNG chunk: length, type, data, CRC.
void chunk(std::vector<uint8_t>& png, const char* type, const std::vector<uint8_t>& data) {
    be32(png, static_cast<uint32_t>(data.size()));
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    png.insert(png.end(), body.begin(), body.end());
    be32(png, web::crc32(body.data(), body.size()));
}

/// A @p w x @p h RGBA PNG, every pixel @p rgba, its pixels in stored deflate blocks.
std::vector<uint8_t> make_png(uint32_t w, uint32_t h, uint32_t rgba) {
    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    be32(ihdr, w);
    be32(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk(png, "IHDR", ihdr);
    std::vector<uint8_t> raw;
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        for (uint32_t x = 0; x < w; ++x)
            for (int s = 24; s >= 0; s -= 8) raw.push_back(static_cast<uint8_t>(rgba >> s));
    }
    std::vector<uint8_t> z = {0x78, 0x01, 0x01};
    const uint16_t len = static_cast<uint16_t>(raw.size());
    z.insert(z.end(), {static_cast<uint8_t>(len), static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(~len), static_cast<uint8_t>(~len >> 8)});
    z.insert(z.end(), raw.begin(), raw.end());
    be32(z, web::adler32(raw.data(), raw.size()));
    chunk(png, "IDAT", z);
    chunk(png, "IEND", {});
    return png;
}

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

std::string windows_font(const char* name) {
    char dir[MAX_PATH] = {};
    GetWindowsDirectoryA(dir, MAX_PATH);
    return std::string(dir) + "\\Fonts\\" + name;
}

} // namespace

CM_TEST(shell_web, labels_count_and_size) {
    CHECK_EQ(shell::web_count_label(0), std::string("0"));
    CHECK_EQ(shell::web_count_label(999), std::string("999"));
    CHECK_EQ(shell::web_count_label(1955), std::string("1,955"));
    CHECK_EQ(shell::web_count_label(1234567), std::string("1,234,567"));
    CHECK_EQ(shell::web_size_label(80), std::string("80 B"));
    CHECK_EQ(shell::web_size_label(9021), std::string("8.81 KiB"));
    CHECK_EQ(shell::web_size_label(10454000), std::string("9.97 MiB"));
    CHECK_EQ(shell::web_size_label(200 * 1024), std::string("200 KiB"));
}

CM_TEST(shell_web, the_document_kind_comes_from_the_bytes) {
    CHECK(shell::web_doc_of(nullptr, 0) == shell::WebDoc::None);
    const std::vector<uint8_t> swf = {'F', 'W', 'S', 10, 30, 0, 0, 0, 0x08, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(shell::web_doc_of(swf.data(), swf.size()) == shell::WebDoc::Swf);
    const std::vector<uint8_t> junk(64, 0x5A);
    CHECK(shell::web_doc_of(junk.data(), junk.size()) == shell::WebDoc::None);
}

CM_TEST(shell_web, icu_chips_put_the_root_tree_first) {
    const web::IcuData icu = sample_icu();
    const auto trees = shell::icu_trees(icu);
    CHECK_EQ(trees.size(), size_t(3));
    CHECK_EQ(trees[0], std::string(""));
    CHECK_EQ(trees[1], std::string("brkitr"));
    const auto chips = shell::icu_chips(icu);
    CHECK_EQ(chips.size(), size_t(4));
    CHECK_EQ(chips[0].label, std::string("All"));
    CHECK_EQ(chips[0].count, size_t(6));
    CHECK_EQ(chips[0].key, -1);
    CHECK_EQ(chips[1].label, std::string("(root)"));
    CHECK_EQ(chips[1].count, size_t(2));
    CHECK_EQ(chips[3].label, std::string("curr"));
    CHECK_EQ(chips[3].key, 2);
}

CM_TEST(shell_web, chips_wrap_onto_lines) {
    CHECK(shell::web_chip_width("brkitr", "28") > shell::web_chip_width("brkitr", ""));
    CHECK(shell::web_chip_width("All", "") > 18.0f);
    float height = 0;
    const std::vector<float> widths = {40, 100, 100, 100};
    auto at = shell::web_chip_layout(widths, 350, height);
    CHECK_EQ(at.size(), size_t(4));
    CHECK_EQ(at[0].first, 10.0f);
    CHECK_EQ(at[1].first, 54.0f);
    CHECK_EQ(at[2].first, 158.0f);
    CHECK_EQ(at[3].first, 10.0f);   // 262 + 100 runs past 340: a new line
    CHECK_EQ(at[3].second, 34.0f);
    CHECK_EQ(height, 64.0f);
    // A chip wider than the strip still takes a line of its own.
    at = shell::web_chip_layout({500, 20}, 200, height);
    CHECK_EQ(at[0].second, 4.0f);
    CHECK_EQ(at[1].second, 34.0f);
    at = shell::web_chip_layout({}, 200, height);
    CHECK(at.empty());
    CHECK_EQ(height, 34.0f);
}

CM_TEST(shell_web, icu_filter_takes_the_tree_and_a_name_part) {
    const web::IcuData icu = sample_icu();
    CHECK_EQ(shell::icu_filter(icu, -1, "").size(), size_t(6));
    CHECK_EQ(shell::icu_filter(icu, 1, "").size(), size_t(2));
    const auto pools = shell::icu_filter(icu, -1, "  POOL ");
    CHECK_EQ(pools.size(), size_t(2));
    CHECK_EQ(pools[0], size_t(1));
    CHECK_EQ(pools[1], size_t(5));
    CHECK_EQ(shell::icu_filter(icu, 2, "pool").size(), size_t(1));
    CHECK_EQ(shell::icu_filter(icu, 0, "brk").size(), size_t(0));
    CHECK_EQ(shell::icu_filter(icu, 99, "").size(), size_t(6));   // an unknown chip: every tree
    const shell::WebRow r = shell::icu_row(icu, 3);
    CHECK_EQ(r.name, std::string("brkitr/word.brk"));
    CHECK_EQ(r.size, std::string("39.1 KiB"));
    CHECK(shell::icu_row(icu, 99).name.empty());
}

CM_TEST(shell_web, pak_chips_go_by_count_and_the_filter_by_id_prefix) {
    const web::PakFile pak = sample_pak();
    const auto chips = shell::pak_chips(pak);
    CHECK_EQ(chips.size(), size_t(4));
    CHECK_EQ(chips[0].label, std::string("All"));
    CHECK_EQ(chips[0].count, size_t(6));
    CHECK_EQ(chips[1].label, std::string("png"));
    CHECK_EQ(chips[1].count, size_t(3));
    CHECK_EQ(chips[1].key, static_cast<int>(web::PakKind::Png));
    CHECK_EQ(chips[2].label, std::string("javascript"));

    // Aliases merge into the id order.
    const auto all = shell::pak_filter(pak, -1, "");
    CHECK_EQ(all.size(), size_t(6));
    CHECK_EQ(pak.entries[all[0]].id, 100);
    CHECK_EQ(pak.entries[all[1]].id, 150);
    CHECK_EQ(pak.entries[all[2]].id, 1200);
    const auto twelve = shell::pak_filter(pak, -1, "12");
    CHECK_EQ(twelve.size(), size_t(3));   // 1200, 1210, 12168
    CHECK_EQ(shell::pak_filter(pak, static_cast<int>(web::PakKind::JavaScript), "12").size(), size_t(2));
    CHECK_EQ(shell::pak_filter(pak, -1, "12a").size(), size_t(0));
    CHECK_EQ(shell::pak_filter(pak, -1, " 30000 ").size(), size_t(1));
}

CM_TEST(shell_web, pak_rows_say_packing_alias_and_mute_binary) {
    const web::PakFile pak = sample_pak();
    shell::WebRow r = shell::pak_row(pak, 1);
    CHECK_EQ(r.name, std::string("1200"));
    CHECK_EQ(r.kind, std::string("javascript"));
    CHECK(r.note.find("brotli") != std::string::npos);
    CHECK_FALSE(r.muted);
    r = shell::pak_row(pak, 5);
    CHECK_EQ(r.note, std::string("alias of 100"));
    r = shell::pak_row(pak, 4);
    CHECK(r.muted);
    CHECK_EQ(r.size, std::string("70 B"));
}

CM_TEST(shell_web, v8_facts_mark_the_checksum_and_milestone) {
    web::V8Snapshot s;
    s.ok = true;
    s.contexts = 3;
    s.rehashable = true;
    s.checksum = 0xde6bccc7;
    s.checksum_ok = true;
    s.version = "10.3.174.18";
    s.chromium = 103;
    s.magic = 0xC0DE0560;
    s.external_refs = 0x560;
    const auto f = shell::v8_facts(s, 300000);
    CHECK_EQ(f[0].value, std::string("10.3.174.18"));
    CHECK_EQ(f[1].label, std::string("Chromium (inferred)"));
    CHECK_EQ(f[1].value, std::string("103"));
    bool checksum = false;
    for (const auto& x : f)
        if (x.label == "Checksum") checksum = x.value == "0xde6bccc7  (matches)";
    CHECK(checksum);
    s.chromium = 0;
    s.checksum_ok = false;
    const auto g = shell::v8_facts(s, 300000);
    CHECK(g[1].label != "Chromium (inferred)");
    bool bad = false;
    for (const auto& x : g)
        if (x.label == "Checksum") bad = x.value.find("does not match") != std::string::npos;
    CHECK(bad);
}

CM_TEST(shell_web, swf_facts_and_the_playback_note) {
    web::SwfMovie m;
    m.ok = true;
    m.compression = 'C';
    m.version = 14;
    m.file_length = 4000;
    m.xmax = 500 * 20;
    m.ymax = 375 * 20;
    m.frame_rate = 24;
    m.frames = 1;
    m.as3 = true;
    m.has_background = true;
    m.background = 0xFFFFFF;
    m.symbol_classes = {"Simple"};
    m.abc_packages = {"flash.display", "flash.external"};
    const auto f = shell::swf_facts(m);
    auto value = [&](const char* label) {
        for (const auto& x : f)
            if (x.label == label) return x.value;
        return std::string("<none>");
    };
    CHECK_EQ(value("Compression"), std::string("zlib (CWS)"));
    CHECK_EQ(value("Stage"), std::string("500 × 375"));
    CHECK_EQ(value("Frame rate"), std::string("24 fps"));
    CHECK_EQ(value("Background"), std::string("#FFFFFF"));
    CHECK_EQ(value("ActionScript"), std::string("3 (AVM2)"));
    CHECK_EQ(value("Classes"), std::string("Simple"));
    CHECK(value("Display content").find("none") == 0);

    std::string note = shell::swf_playback_note(m);
    CHECK(note.find("places nothing") != std::string::npos);
    CHECK(note.find("ExternalInterface") != std::string::npos);
    m.abc_packages = {"flash.display"};
    note = shell::swf_playback_note(m);
    CHECK(note.find("ExternalInterface") == std::string::npos);
    CHECK(note.find(";.") == std::string::npos);
    CHECK(note.back() == '.');
    m.shapes = 2;
    m.first_frame_placements = 1;
    CHECK(shell::swf_playback_note(m).find("defines 2 shapes") != std::string::npos);

    m.abc_strings = {"line\none"};
    const std::string outline = shell::swf_outline(m);
    CHECK(outline.find("Classes (SymbolClass)\n  Simple") != std::string::npos);
    CHECK(outline.find("line\\none") != std::string::npos);

    // The outline stops at its byte cap, the cut-short line included.
    m.abc_strings.assign(5000, std::string(200, 'x'));
    const std::string capped = shell::swf_outline(m, 4096);
    CHECK(capped.size() <= 4096);
    CHECK(capped.find("outline cut short") != std::string::npos);
}

CM_TEST(shell_web, hex_dump_lines_and_limit) {
    std::vector<uint8_t> d;
    for (int i = 0; i < 40; ++i) d.push_back(static_cast<uint8_t>('A' + i % 26));
    const std::string s = shell::web_hex_dump(d.data(), d.size(), 32);
    CHECK(s.rfind("00000000  41 42 43 44 45 46 47 48  49 4A", 0) == 0);
    CHECK(s.find("00000010  ") != std::string::npos);
    CHECK(s.find("00000020") == std::string::npos);
    CHECK(s.find("8 more bytes not shown") != std::string::npos);
    CHECK_EQ(shell::web_hex_dump(nullptr, 0), std::string("(empty)\n"));
    const std::string one = shell::web_hex_dump(d.data(), 3);
    CHECK(one.find("ABC") != std::string::npos);
}

CM_TEST(shell_web, image_sizes_are_read_before_decoding) {
    uint32_t w = 0, h = 0;
    const auto png = make_png(3, 2, 0xFF0000FF);
    CHECK(shell::probe_image_size(png.data(), png.size(), w, h));
    CHECK_EQ(w, 3u);
    CHECK_EQ(h, 2u);
    const std::vector<uint8_t> gif = {'G', 'I', 'F', '8', '9', 'a', 0x40, 0x01, 0xF0, 0x00};
    CHECK(shell::probe_image_size(gif.data(), gif.size(), w, h));
    CHECK_EQ(w, 320u);
    CHECK_EQ(h, 240u);
    std::vector<uint8_t> webp = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P', 'V', 'P', '8', 'X'};
    webp.resize(30, 0);
    webp[24] = 99;   // width - 1
    webp[27] = 49;   // height - 1
    CHECK(shell::probe_image_size(webp.data(), webp.size(), w, h));
    CHECK_EQ(w, 100u);
    CHECK_EQ(h, 50u);
    const std::vector<uint8_t> jpeg = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x04, 0x00, 0x00, 0xFF, 0xC0, 0x00, 0x11, 0x08,
                                       0x01, 0x00, 0x02, 0x00, 0x03, 0, 0, 0};
    CHECK(shell::probe_image_size(jpeg.data(), jpeg.size(), w, h));
    CHECK_EQ(w, 512u);
    CHECK_EQ(h, 256u);
    const std::vector<uint8_t> broken = {0xFF, 0xD8, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK_FALSE(shell::probe_image_size(broken.data(), broken.size(), w, h));
    CHECK_FALSE(shell::probe_image_size(png.data(), 20, w, h));
}

CM_TEST(shell_web, images_decode_within_the_pixel_limit) {
    shell::ImagePixels px;
    std::string why;
    const auto png = make_png(3, 2, 0x11223344);
    CHECK(shell::web_decode_image(png.data(), png.size(), px, why));
    CHECK(px.valid());
    CHECK_EQ(px.width, 3);
    CHECK_EQ(px.height, 2);
    if (px.valid()) {
        CHECK_EQ((*px.rgba)[0], uint8_t(0x11));
        CHECK_EQ((*px.rgba)[3], uint8_t(0x44));
    }
    // A header declaring 20000 x 20000 is refused before any decoding.
    std::vector<uint8_t> huge = png;
    huge[16] = 0; huge[17] = 0; huge[18] = 0x4E; huge[19] = 0x20;
    huge[20] = 0; huge[21] = 0; huge[22] = 0x4E; huge[23] = 0x20;
    shell::ImagePixels none;
    CHECK_FALSE(shell::web_decode_image(huge.data(), huge.size(), none, why));
    CHECK(why.find("20000") != std::string::npos);
    const std::vector<uint8_t> avif = {0, 0, 0, 0x1C, 'f', 't', 'y', 'p', 'a', 'v', 'i', 'f'};
    CHECK_FALSE(shell::web_decode_image(avif.data(), avif.size(), none, why));
}

CM_TEST(shell_web, avif_preview_is_bounded_and_decodes_rgba) {
    namespace img = castlemist::img;
    // ffmpeg -f lavfi -i color=red:s=4x2 -frames:v 1 -c:v libaom-av1 -still-picture 1 -crf 0
    const auto data = read_file(CM_TEST_DATA_DIR "/images/red.avif");
    CHECK(!data.empty());
    if (data.empty()) return;
    const auto* d = data.data();
    const size_t n = data.size();
    CHECK(img::is_image(d, n));
    CHECK(web::sniff_resource(d, n) == web::PakKind::Avif);
    CHECK(web::pak_kind_is_image(web::PakKind::Avif));
    CHECK_EQ(std::string(web::pak_kind_label(web::PakKind::Avif)), std::string("avif"));
    uint32_t w = 0, h = 0;
    CHECK(shell::probe_image_size(d, n, w, h));
    CHECK_EQ(w, 4u);
    CHECK_EQ(h, 2u);
    shell::ImagePixels px;
    std::string why;
    CHECK(shell::web_decode_image(d, n, px, why));
    CHECK(px.valid());
    if (px.valid()) {
        CHECK_EQ(px.format, std::string("AVIF"));
        CHECK_EQ(px.width, 4);
        CHECK_EQ(px.height, 2);
        CHECK_EQ(px.rgba->size(), size_t(32));
        CHECK((*px.rgba)[0] > 245 && (*px.rgba)[1] < 10 && (*px.rgba)[2] < 10);
        CHECK_EQ((*px.rgba)[3], uint8_t(255));
    }
    CHECK_FALSE(img::decode(d, n, 3));
    CHECK_FALSE(img::decode(d, n, 0));
    for (size_t len = 0; len < n; ++len)
        CHECK_FALSE(shell::web_decode_image(d, len, px, why));

    // Keep the container intact and corrupt just the AV1 sample.
    auto broken = data;
    const std::string mdat = "mdat";
    const auto payload = std::search(broken.begin(), broken.end(), mdat.begin(), mdat.end());
    CHECK(broken.end() - payload > 4);
    if (broken.end() - payload > 4) {
        std::fill(payload + 4, broken.end(), uint8_t(255));
        CHECK_FALSE(shell::web_decode_image(broken.data(), broken.size(), px, why));
    }

    // Corrupt the dimensions of the image spatial extents box.
    auto huge = data;
    const std::string tag = "ispe";
    auto at = std::search(huge.begin(), huge.end(), tag.begin(), tag.end());
    CHECK(huge.end() - at >= 16);
    if (huge.end() - at < 16) return;
    // Width 8193, height 2. The probe can report the size even though the
    // decoder must refuse it before allocating a frame.
    at[10] = 0x20;
    at[11] = 0x01;
    CHECK(shell::probe_image_size(huge.data(), huge.size(), w, h));
    CHECK_EQ(w, 8193u);
    CHECK_EQ(h, 2u);
    CHECK_FALSE(img::decode(huge.data(), huge.size()));
    CHECK_FALSE(shell::web_decode_image(huge.data(), huge.size(), px, why));
    CHECK(why.find("8193") != std::string::npos);
    CHECK(why.find("more than this viewer decodes") != std::string::npos);

    // 8192 x 8192 exceeds the pixel budget even though both sides fit.
    at[11] = 0;
    at[14] = 0x20;
    at[15] = 0;
    CHECK_FALSE(shell::web_decode_image(huge.data(), huge.size(), px, why));
    CHECK(why.find("more than this viewer decodes") != std::string::npos);

    std::fill(at + 8, at + 16, uint8_t(255));
    CHECK_FALSE(img::decode(huge.data(), huge.size()));
    CHECK_FALSE(shell::web_decode_image(huge.data(), huge.size(), px, why));
    CHECK(why.find("too large") != std::string::npos);
}

CM_TEST(shell_web, pack_rows_and_filters_use_catalogue_names_for_chromium_resources) {
    const struct {
        std::string text;
        const char* label;
    } cases[] = {
        {"a { color: red; }", "css"},
        {"# Intro", "documentation"},
        {"See <a href=\"#\">details</a>", "html"},
        {"import*as e from './bindings.js';", "javascript"},
        {"{ // manifest\n \"name\": \"x\" }", "json"},
        {"Open in new tab", "plain"},
        {"<svg/>", "xml"},
    };
    web::PakFile pak;
    for (const auto& [text, label] : cases) {
        web::PakEntry e;
        e.kind = web::sniff_resource(reinterpret_cast<const uint8_t*>(text.data()), text.size());
        CHECK(web::pak_kind_is_text(e.kind));
        pak.entries.push_back(e);
        CHECK_EQ(shell::pak_row(pak, pak.entries.size() - 1).kind, std::string(label));
    }
    const auto chips = shell::pak_chips(pak);
    CHECK_EQ(chips.size(), std::size(cases) + 1);
    if (chips.size() != std::size(cases) + 1) return;
    for (size_t i = 0; i < std::size(cases); ++i) {
        CHECK_EQ(chips[i + 1].label, std::string(cases[i].label));
        const auto rows = shell::pak_filter(pak, chips[i + 1].key, "");
        CHECK(rows.size() == 1 && rows.front() == i);
    }
}

CM_TEST(shell_web, text_resources_get_their_kinds_language) {
    CHECK(shell::pak_text_lang(web::PakKind::ActionScript) == shell::TextLang::ActionScript);
    CHECK(shell::pak_text_lang(web::PakKind::Php) == shell::TextLang::Php);
    CHECK(shell::pak_text_lang(web::PakKind::JavaScript) == shell::TextLang::JavaScript);
    CHECK(shell::pak_text_lang(web::PakKind::Css) == shell::TextLang::Css);
    CHECK(shell::pak_text_lang(web::PakKind::Json) == shell::TextLang::Json);
    CHECK(shell::pak_text_lang(web::PakKind::Html) == shell::TextLang::Html);
    CHECK(shell::pak_text_lang(web::PakKind::Xml) == shell::TextLang::Xml);
    CHECK(shell::pak_text_lang(web::PakKind::Plain) == shell::TextLang::Text);
    CHECK(shell::pak_text_lang(web::PakKind::Font) == shell::TextLang::Plain);
}

CM_TEST(shell_web, a_windows_font_names_itself_and_draws_a_sheet) {
    const std::vector<uint8_t> font = read_file(windows_font("arial.ttf"));
    if (font.empty()) SKIP("arial.ttf is not in the Windows fonts folder");
    std::string sub;
    CHECK_EQ(shell::sfnt_family(font.data(), font.size(), &sub), std::string("Arial"));
    CHECK_EQ(sub, std::string("Regular"));

    shell::ImagePixels sheet;
    std::string family, why;
    CHECK(shell::font_sample_sheet(font.data(), font.size(), 640, sheet, family, why));
    CHECK(sheet.valid());
    CHECK_EQ(sheet.width, 640);
    CHECK_EQ(family, std::string("Arial"));
    // Black glyphs on white: some pixels are dark, the corner is white.
    size_t dark = 0;
    if (sheet.valid()) {
        for (size_t i = 0; i < sheet.rgba->size(); i += 4) dark += (*sheet.rgba)[i] < 64;
        CHECK_EQ((*sheet.rgba)[0], uint8_t(255));
    }
    CHECK(dark > 500);
}

CM_TEST(shell_web, a_damaged_font_is_refused) {
    std::vector<uint8_t> junk = {0, 1, 0, 0, 0, 0xFF, 0, 0};
    junk.resize(64, 0xEE);
    CHECK(shell::sfnt_family(junk.data(), junk.size()).empty());
    shell::ImagePixels sheet;
    std::string family, why;
    CHECK_FALSE(shell::font_sample_sheet(junk.data(), junk.size(), 640, sheet, family, why));
    CHECK_FALSE(why.empty());
    std::vector<uint8_t> woff2 = {'w', 'O', 'F', '2', 0, 1, 0, 0};
    woff2.resize(48, 0);
    CHECK_FALSE(shell::font_sample_sheet(woff2.data(), woff2.size(), 640, sheet, family, why));
}

CM_TEST(shell_web, image_decoders_bound_each_axis_and_the_gif_frame) {
    const auto skinny = make_png(8193, 1, 0x11223344);
    shell::ImagePixels pixels;
    std::string why;
    CHECK_FALSE(shell::web_decode_image(skinny.data(), skinny.size(), pixels, why));
    CHECK(why.find("8193") != std::string::npos);
    CHECK_FALSE(castlemist::img::decode(skinny.data(), skinny.size(), 8192).has_value());
    const std::vector<uint8_t> gif = {
        'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0x80, 0, 0,
        0, 0, 0, 255, 255, 255,
        0x2C, 0, 0, 0, 0, 1, 0x20, 1, 0, 0,  // frame is wider than the logical screen
        2, 2, 0x44, 0x01, 0, 0x3B,
    };
    CHECK_FALSE(castlemist::wic::decode(gif.data(), gif.size(), 8192).has_value());
    CHECK_FALSE(shell::web_decode_image(gif.data(), gif.size(), pixels, why));
}

CM_TEST(shell_web, woff_lengths_are_refused_before_directwrite) {
    auto put32 = [](std::vector<uint8_t>& b, size_t at, uint32_t x) {
        for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(x >> (24 - 8 * i));
    };
    shell::ImagePixels sheet;
    std::string family, why;
    std::vector<uint8_t> woff = {'w', 'O', 'F', 'F', 0, 1, 0, 0};
    woff.resize(65);
    put32(woff, 8, static_cast<uint32_t>(woff.size()));
    woff[13] = 1;
    put32(woff, 16, 32);
    put32(woff, 48, 64);
    put32(woff, 52, 1);
    put32(woff, 56, 33u << 20);  // origLength exceeds the limit despite the small header total
    CHECK_FALSE(shell::font_sample_sheet(woff.data(), woff.size(), 640, sheet, family, why));
    CHECK(why.find("32 MiB") != std::string::npos);

    std::vector<uint8_t> woff2 = {'w', 'O', 'F', '2', 0, 1, 0, 0};
    woff2.resize(48);
    woff2.insert(woff2.end(), {0, 0x90, 0x80, 0x80, 1, 0});  // cmap, origLength > 32 MiB
    put32(woff2, 8, static_cast<uint32_t>(woff2.size()));
    woff2[13] = 1;
    put32(woff2, 16, 32);
    put32(woff2, 20, 1);
    CHECK_FALSE(shell::font_sample_sheet(woff2.data(), woff2.size(), 640, sheet, family, why));
    CHECK(why.find("32 MiB") != std::string::npos);
}
