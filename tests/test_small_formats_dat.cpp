/// @file
/// @brief Real-data checks for three small readers: PIMG solid-colour pages, the AMSP
///        sound-id reader's version gate and the index's type sniffer.
///
/// Each census walks every indexed entry of its kind, so these need GW2_TEST_INDEX_DB
/// as well as Gw2.dat, and skip without them. Exact counts are checked only against
/// the archive revision they were measured on (2026-12-16); another archive prints
/// its own.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/db/sniff.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2_audio.hpp"
#include "extract/internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

namespace {

/// The archive the exact counts below were measured on.
constexpr const char* kMeasuredRevision =
    "cmrev1:823655:1129291:a9b50cc672fff79d1c3cd4a0366736d2862865d161771e4a3bf01bb6c6e03868";

/// @brief The archive under test, opened once; skips without one.
Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

/// @brief GW2_TEST_INDEX_DB, open and bound to the archive under test, until scope
///        exit; skips without one. revision is the archive's.
struct TestIndex {
    std::string revision;
    explicit TestIndex(Gw2Dat& dat) {
        const char* idx = std::getenv("GW2_TEST_INDEX_DB");
        if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
        std::string err;
        const std::string s(idx);
        if (!db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
        revision = db::archive_identity_of(dat).to_string();
        db::bind_archive(revision);
        std::string why;
        if (!db::usable_for_archive(&why)) {
            close();
            castlemist::test::fail(__FILE__, __LINE__, "GW2_TEST_INDEX_DB is not for this Gw2.dat: " + why);
        }
    }
    ~TestIndex() { close(); }
    static void close() {
        db::close();
        db::bind_archive("");
    }
    bool measured() const { return revision == kMeasuredRevision; }
};

std::vector<uint8_t> bytes_of_base(Gw2Dat& dat, uint32_t base) {
    uint32_t row = 0;
    CHECK(mft_row_of_base_id(dat, base, row));
    return gw2::row_bytes(dat, row);
}

/// @brief The bytes the index builder classifies for @p base (index_builder.cpp,
///        process_entry): decompressed when flagged and decodable, otherwise with the
///        CRC framing stripped -- row_bytes() keeps the CRCs of a stored entry.
std::vector<uint8_t> indexed_bytes(Gw2Dat& dat, uint32_t base) {
    uint32_t row = 0;
    CHECK(mft_row_of_base_id(dat, base, row));
    const MftData& e = dat.mft_data_list[row];
    if (e.size == 0) return {};
    const std::vector<uint8_t> raw = read_entry_bytes(dat.file_info.file_path, e);
    if (e.compression_flag != 0 && castlemist::cmp::unframed_size(raw.size()) >= 8) {
        try {
            return castlemist::cmp::decompress_entry(raw);
        } catch (const std::exception&) {
        }
    }
    return castlemist::cmp::strip_crc32(raw);
}

} // namespace

// ---- PIMG solid-colour pages

// Every PIMG in the archive: how many pages carry a solid colour instead of a texture.
// Measured 2026-12-16 with the struct template's PagedImageTableDataV3 reader as well
// (Extractor::parsePagedImage), which agrees: 3,313 atlases, 15 of them without a
// page (parse_pimg rejects those), 82,910 pages, 8,841 of them solid in 428 atlases,
// 8 atlases of solid pages only. 7,490 of the solid pages, in 183 atlases, lie outside
// the textured pages' rectangle: a uniform border in five colours (128,128,128,128
// x4,342; opaque black x2,694; clear x428; 129,128,129 at alpha 255 and at alpha 128,
// 13 each). Both preview modes are checked on every atlas: the full atlas has no page
// outside its extent; the default crop is the textured rectangle, leaves out exactly
// those solid pages and names them all in its info line.
CM_TEST(pimg_dat, solid_colour_pages_across_every_atlas) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    const auto bases = db::query_base_ids("", "PIMG", 0, false, false, 1 << 30);
    size_t atlases = 0, empty = 0, pages = 0, solid = 0, with_solid = 0, solid_only = 0;
    size_t outer = 0, with_outer = 0, outside = 0;  // past the textured rectangle; past the full extent
    size_t crop_mismatch = 0, textured_cropped = 0, unreported = 0, wrong_canvas = 0;
    std::map<uint32_t, size_t> outer_colours;  // R, G, B, A from the high byte down -> pages
    Gw2Dat none;  // composites with no archive: no texture decodes, the canvas and note are the same
    // The canvas composite_pimg makes for a grid of gw x gh pages.
    auto canvas = [](const ex::PimgAtlas& a, long long gw, long long gh) {
        const long long fw = gw * a.shownLayers() * a.tileW, fh = gh * a.tileH;
        const double scale = std::min(1.0, 2048.0 / double(std::max(fw, fh)));
        return std::make_pair(uint32_t(std::max(1, int(fw * scale))), uint32_t(std::max(1, int(fh * scale))));
    };
    for (uint32_t base : bases) {
        ex::PimgAtlas atlas;
        if (!ex::parse_pimg(bytes_of_base(dat, base), atlas)) {  // no pages at all
            ++empty;
            continue;
        }
        ++atlases;
        pages += atlas.pages.size();
        const size_t s = std::count_if(atlas.pages.begin(), atlas.pages.end(),
                                       [](const ex::PimgAtlas::Page& p) { return p.fileId == 0; });
        solid += s;
        with_solid += s > 0;
        solid_only += s == atlas.pages.size();
        int tx0 = 1 << 30, tx1 = -(1 << 30), ty0 = 1 << 30, ty1 = -(1 << 30);
        for (const auto& p : atlas.pages) {
            if (p.fileId == 0) continue;
            tx0 = std::min(tx0, p.cx); tx1 = std::max(tx1, p.cx);
            ty0 = std::min(ty0, p.cy); ty1 = std::max(ty1, p.cy);
        }
        if (tx0 > tx1) {  // solid pages only: the crop is the full extent
            tx0 = atlas.minX; tx1 = atlas.maxX; ty0 = atlas.minY; ty1 = atlas.maxY;
        }
        crop_mismatch += atlas.cropMinX != tx0 || atlas.cropMaxX != tx1 || atlas.cropMinY != ty0 ||
                         atlas.cropMaxY != ty1;
        size_t here = 0, cropped = 0;
        for (const auto& p : atlas.pages) {
            outside += p.cx < atlas.minX || p.cx > atlas.maxX || p.cy < atlas.minY || p.cy > atlas.maxY;
            const bool out = p.cx < atlas.cropMinX || p.cx > atlas.cropMaxX || p.cy < atlas.cropMinY ||
                             p.cy > atlas.cropMaxY;
            cropped += out;
            textured_cropped += out && p.fileId != 0;
            here += p.fileId == 0 && (p.cx < tx0 || p.cx > tx1 || p.cy < ty0 || p.cy > ty1);
        }
        outer += here;
        with_outer += here > 0;
        const auto colours = ex::pimg_outer_solid_pages(atlas);
        size_t reported = 0;
        for (const auto& c : colours) {
            reported += c.count;
            outer_colours[(uint32_t(c.rgba[0]) << 24) | (uint32_t(c.rgba[1]) << 16) | (uint32_t(c.rgba[2]) << 8) |
                          c.rgba[3]] += c.count;
        }
        unreported += reported != here || cropped != here;
        if (here == 0) continue;
        // Both modes on the atlases with pages outside the crop: the canvas, and the note.
        for (const bool full : {false, true}) {
            ExtractedEntry e;
            ex::composite_pimg(atlas, none, e, full);
            const auto want = full ? canvas(atlas, atlas.maxX - atlas.minX + 1, atlas.maxY - atlas.minY + 1)
                                   : canvas(atlas, tx1 - tx0 + 1, ty1 - ty0 + 1);
            wrong_canvas += e.preview_width != want.first || e.preview_height != want.second;
            unreported += e.preview_note != ex::describe_outer_solid_pages(colours, full) ||
                          e.preview_note.find(std::to_wstring(here) + L" outer solid page") != 0;
        }
    }
    std::printf("    %zu PIMG atlases (and %zu without pages), %zu pages: %zu solid-colour pages in %zu atlases "
                "(%zu solid only)\n",
                atlases, empty, pages, solid, with_solid, solid_only);
    std::printf("    %zu solid pages outside the textured pages' rectangle, in %zu atlases; %zu pages outside the "
                "full atlas's extent\n",
                outer, with_outer, outside);
    for (const auto& [key, n] : outer_colours)
        std::printf("      outer colour %u,%u,%u,%u: %zu pages\n", key >> 24, (key >> 16) & 0xFF, (key >> 8) & 0xFF,
                    key & 0xFF, n);
    std::printf("    %zu crops off the textured rectangle, %zu textured pages cropped, %zu atlases misreported, "
                "%zu wrong canvases\n",
                crop_mismatch, textured_cropped, unreported, wrong_canvas);
    CHECK(solid > 0);
    CHECK_EQ(outside, size_t(0));
    CHECK_EQ(crop_mismatch, size_t(0));
    CHECK_EQ(textured_cropped, size_t(0));
    CHECK_EQ(unreported, size_t(0));
    CHECK_EQ(wrong_canvas, size_t(0));
    if (index.measured()) {
        CHECK_EQ(atlases, size_t(3298));
        CHECK_EQ(empty, size_t(15));
        CHECK_EQ(pages, size_t(82910));
        CHECK_EQ(solid, size_t(8841));
        CHECK_EQ(with_solid, size_t(428));
        CHECK_EQ(solid_only, size_t(8));
        CHECK_EQ(outer, size_t(7490));
        CHECK_EQ(with_outer, size_t(183));
        CHECK_EQ(outer_colours.size(), size_t(5));
        CHECK_EQ(outer_colours[0x80808080u], size_t(4342));
        CHECK_EQ(outer_colours[0x000000FFu], size_t(2694));
        CHECK_EQ(outer_colours[0x00000000u], size_t(428));
    }
}

// A world map with solid pages (the Super Adventure Box overworld, fileId 563107; a
// full 48x48 grid of 2,304 pages of which 2,097 are solid). Its textured pages fill the
// top-left 19x13; 2,057 opaque black pages fill the rest. Before solid pages were
// painted, its 2048x1401 preview (the textured rectangle) had 499,305 fully transparent
// pixels: whole pages missing, among them a light-blue sky page, and one-pixel seams
// between tiles. Now the default preview is that rectangle, 2048x1401, with none: the
// sky page has its colour, and the info line names the 2,057 black pages left out.
// "Full atlas" previews the whole grid, 2048x2048, also with none, the border black.
CM_TEST(pimg_dat, world_map_composite_has_no_gaps) {
    constexpr uint32_t kWorldMap = 563107;
    Gw2Dat& dat = shared_dat();
    const uint32_t row = FIXTURE_ROW(dat, kWorldMap, "PIMG");
    ex::PimgAtlas atlas;
    CHECK(ex::parse_pimg(gw2::row_bytes(dat, row), atlas));
    CHECK_EQ(atlas.maxX - atlas.minX + 1, 48);
    CHECK_EQ(atlas.maxY - atlas.minY + 1, 48);
    CHECK_EQ(atlas.cropMaxX - atlas.cropMinX + 1, 19);
    CHECK_EQ(atlas.cropMaxY - atlas.cropMinY + 1, 13);
    CHECK(!pimg_full_atlas());  // the default
    const ExtractedEntry crop = extract_entry(dat, row);
    set_pimg_full_atlas(true);
    const ExtractedEntry e = extract_entry(dat, row);
    set_pimg_full_atlas(false);
    auto clear_pixels = [](const ExtractedEntry& x) {
        size_t clear = 0;
        for (size_t i = 3; i < x.preview_pixels.size(); i += 4) clear += x.preview_pixels[i] == 0;
        std::printf("    %ux%u preview, %zu fully transparent pixels\n", x.preview_width, x.preview_height, clear);
        return clear;
    };
    CHECK(crop.is_image);
    CHECK(crop.is_pimg_atlas);
    CHECK_EQ(crop.preview_width, 2048u);
    CHECK_EQ(crop.preview_height, 1401u);
    CHECK_EQ(clear_pixels(crop), size_t(0));
    CHECK(crop.preview_note == L"2057 outer solid pages not shown (opaque black \u00D72057)");
    CHECK(e.is_image);
    CHECK_EQ(e.preview_width, 2048u);
    CHECK_EQ(e.preview_height, 2048u);
    CHECK_EQ(clear_pixels(e), size_t(0));
    CHECK(e.preview_note == L"2057 outer solid pages shown (opaque black \u00D72057)");

    // A page's centre in a preview whose canvas starts at grid (x0, y0).
    auto centre = [&](const ExtractedEntry& x, int x0, int y0, int cols, int cx, int cy) {
        const double scale = std::min(1.0, 2048.0 / (double(cols) * atlas.tileW));
        const int px = int((cx - x0 + 0.5) * atlas.tileW * scale);
        const int py = int((cy - y0 + 0.5) * atlas.tileH * scale);
        return &x.preview_pixels[(size_t(py) * x.preview_width + px) * 4];
    };
    auto pixel = [&](int cx, int cy) { return centre(e, atlas.minX, atlas.minY, 48, cx, cy); };
    // The sky page: stored EF A6 63 FF (B, G, R, A), its neighbours' facing edges (99, 166, 239).
    const auto sky = std::find_if(atlas.pages.begin(), atlas.pages.end(), [](const ex::PimgAtlas::Page& p) {
        return p.fileId == 0 && p.rgba[0] == 99 && p.rgba[1] == 166 && p.rgba[2] == 239;
    });
    CHECK(sky != atlas.pages.end());
    const uint8_t* px = pixel(sky->cx, sky->cy);
    CHECK_EQ(int(px[0]), 99);
    CHECK_EQ(int(px[1]), 166);
    CHECK_EQ(int(px[2]), 239);
    CHECK_EQ(int(px[3]), 255);
    // ...and inside the crop, in the default preview too.
    px = centre(crop, atlas.cropMinX, atlas.cropMinY, 19, sky->cx, sky->cy);
    CHECK_EQ(int(px[0]), 99);
    CHECK_EQ(int(px[1]), 166);
    CHECK_EQ(int(px[2]), 239);
    CHECK_EQ(int(px[3]), 255);
    // A border page past the textured ones, bottom right: opaque black.
    px = pixel(atlas.maxX, atlas.maxY);
    CHECK_EQ(int(px[0]) + int(px[1]) + int(px[2]), 0);
    CHECK_EQ(int(px[3]), 255);
}

// ---- AMSP sound-id reader: the version gate

// The chunk versions of every AMSP, and what each reader finds in the older ones.
// 2026-12-16: v33 21,193, v30 1, v29 6, v28 1. On the eight older files the v33 hand
// reader finds no sound at all (seven have 32-bit pointers); the template reader
// finds 4, 126 and 48 distinct sounds in three of them and none in the five small
// ones (148 to 1,644 bytes, no metaSound with a file), and every fileId it returns is
// a playable audio entry.
CM_TEST(amsp_dat, older_versions_read_through_the_template) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("set GW2_TEST_TEMPLATE");
    const nlohmann::json& tpl = *castlemist::tpl::get();
    std::vector<uint32_t> older;
    size_t total = 0;
    {
        TestIndex index(dat);
        for (uint16_t v = 0; v < 64; ++v) {
            const auto bases = db::packfiles_with_chunk("AMSP", v);
            if (bases.empty()) continue;
            std::printf("    AMSP v%u: %zu files\n", unsigned(v), bases.size());
            total += bases.size();
            if (v != 33) older.insert(older.end(), bases.begin(), bases.end());
            if (index.measured() && v == 28) CHECK_EQ(bases.size(), size_t(1));
            if (index.measured() && v == 29) CHECK_EQ(bases.size(), size_t(6));
            if (index.measured() && v == 30) CHECK_EQ(bases.size(), size_t(1));
            if (index.measured() && v == 33) CHECK_EQ(bases.size(), size_t(21193));
        }
        if (index.measured()) CHECK_EQ(older.size(), size_t(8));
    }
    CHECK(total > 0);
    size_t with_sounds = 0;
    for (uint32_t base : older) {
        const auto bytes = bytes_of_base(dat, base);
        std::string why;
        CHECK(ex::parse_amsp_sound_ids(bytes, nullptr, &why).empty());
        CHECK_FALSE(why.empty());
        const auto ids = ex::parse_amsp_sound_ids(bytes, &tpl, &why);
        CHECK(why.empty());
        for (uint32_t id : ids) {
            uint32_t b = 0, row = 0;
            CHECK(mft_row_of_file_id(dat, id, b, row));
            const auto sound = gw2::row_bytes(dat, row);
            CHECK(castlemist::audio::isAudio(sound.data(), sound.size()));
        }
        std::printf("    baseId %u (%zu bytes, PF flags %u): %zu sounds\n", base, bytes.size(),
                    unsigned(bytes[2] | (bytes[3] << 8)), ids.size());
        with_sounds += !ids.empty();
    }
    if (!older.empty()) CHECK(with_sounds > 0);
}

// One older script end to end: AMSP v29, fileId 1946181 (baseId 444674), 23,264 bytes,
// 30 metaSounds naming 126 distinct sounds. It previewed as hex only before; now it is
// a sound bank whose clips are those sounds.
CM_TEST(amsp_dat, a_v29_script_plays_its_sounds) {
    constexpr uint32_t kV29 = 1946181;
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("set GW2_TEST_TEMPLATE");
    const uint32_t row = FIXTURE_ROW(dat, kV29, "AMSP");
    const auto bytes = gw2::row_bytes(dat, row);
    const auto ids = ex::parse_amsp_sound_ids(bytes, castlemist::tpl::get().get());
    CHECK_EQ(ids.size(), size_t(126));
    const ExtractedEntry e = extract_entry(dat, row);
    std::printf("    %zu sound ids, %zu clips\n", ids.size(), e.audio_clips.size());
    CHECK(e.kind == PreviewKind::Audio);
    CHECK(e.audio_clips.size() >= ids.size());
}

// ---- The index's type sniffer

// Every row an index files under a type the sniffer may now name differently (parser
// 2's binary, riff, exe, asnd and empty, and parser 3's newer types, so either index
// works), sniffed again from its bytes. Each must keep its type or move only to one of
// the newer types its old one could hide; the census prints every move and its first
// rows. Measured 2026-12-16 against a parser 2 index (3,375 rows: 2,869 of its 3,220
// binary rows, 111 of 111 riff and 14 of 16 exe then had a newer type). Parser 5
// recognizes a second MP3: an ID3 tag in front of an ASND packfile (baseId 122156).
CM_TEST(sniff_dat, the_newer_types_across_the_archive) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    // What parser 2 filed each newer type under.
    const std::map<std::string, std::string> was = {
        {"webp", "riff"}, {"dll", "exe"},  {"bink", "binary"}, {"ogg", "binary"}, {"mp3", "binary"},
        {"woff", "binary"}, {"ttf", "binary"}, {"eot", "binary"}, {"swf", "binary"}, {"pak", "binary"},
        {"icu", "binary"}, {"v8", "binary"},  {"text", "binary"}};
    std::vector<std::string> types = {"binary", "riff", "exe", "asnd", "empty"};
    for (const auto& [type, old] : was) types.push_back(type);

    std::map<std::string, size_t> now;              // type -> rows, as sniffed now
    std::map<std::string, size_t> moves;            // "old -> new" -> rows
    std::map<std::string, size_t> asnd_codecs;      // container of the raw asnds
    std::map<std::string, std::vector<std::string>> examples;  // "old -> new" -> its first rows
    size_t rows = 0, unexpected = 0;
    for (const std::string& type : types) {
        for (uint32_t base : db::query_base_ids(type, "", 0, false, false, 1 << 30)) {
            const auto bytes = indexed_bytes(dat, base);
            const db::Sniff s = db::sniff_payload(bytes);
            ++rows;
            ++now[s.type];
            if (s.type == "asnd") ++asnd_codecs[s.container];
            // As parser 2 would have filed it: a newer type's row is reported as a move.
            const auto from = was.find(type);
            const std::string before = from == was.end() ? type : from->second;
            if (s.type != before) {
                const std::string m = before + " -> " + s.type;
                ++moves[m];
                if (examples[m].size() < 3)
                    examples[m].push_back(std::to_string(base) + " (" + std::to_string(bytes.size()) + " B)");
            }
            const auto to = was.find(s.type);
            const bool ok = s.type == before || (to != was.end() && to->second == before);
            if (!ok) {
                if (++unexpected <= 10)
                    std::printf("    UNEXPECTED baseId %u: indexed %s, sniffed %s\n", base, type.c_str(), s.type.c_str());
            }
        }
    }
    std::printf("    %zu rows re-sniffed\n", rows);
    for (const auto& [m, n] : moves) {
        std::string first;
        for (const std::string& x : examples[m]) first += (first.empty() ? "" : ", ") + x;
        std::printf("    %-18s %zu  (baseId %s%s)\n", m.c_str(), n, first.c_str(), n > examples[m].size() ? ", ..." : "");
    }
    for (const auto& [c, n] : asnd_codecs) std::printf("    asnd codec \"%s\": %zu\n", c.c_str(), n);
    CHECK_EQ(unexpected, size_t(0));
    if (index.measured()) {
        CHECK_EQ(rows, size_t(3375));
        const std::map<std::string, size_t> measured = {
            {"binary -> bink", 153}, {"binary -> eot", 1},   {"binary -> icu", 1},   {"binary -> mp3", 2},
            {"binary -> pak", 4},    {"binary -> swf", 2},   {"binary -> text", 2695}, {"binary -> ttf", 10},
            {"binary -> v8", 2},     {"binary -> woff", 1},  {"exe -> dll", 14},     {"riff -> webp", 111}};
        CHECK(moves == measured);
        CHECK_EQ(now["binary"], size_t(349));   // of 3,220: all-zero blocks and unknown records
        // Parser 4 counts a vertical tab as text: one row moved, 2,694 -> 2,695 text, 351 -> 350 binary.
        CHECK_EQ(now["exe"], size_t(2));
        CHECK_EQ(now["empty"], size_t(13));
        CHECK_EQ(asnd_codecs["mp3"], size_t(15));  // no Ogg asnd, OggS or FWS in this archive
        CHECK_EQ(now["ogg"], size_t(0));
    }
}

// Parser 5 against the rows it can move. A payload's type changed only if it starts
// with an ID3 tag, and an index files such a payload under binary (parser 4 and older)
// or mp3. So every binary and mp3 row is sniffed again: the moves are counted and
// printed, each row that turns into audio must decode, and no row left under binary
// may be a whole audio file. File 347495 (baseId 122156 on 2026-12-21) is the one row
// that moves in that archive: 349 of the 350 binary rows stay binary.
CM_TEST(sniff_dat, only_the_tagged_sound_leaves_binary_for_audio) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    uint32_t tagged = 0, tagged_row = 0;
    CHECK(mft_row_of_file_id(dat, 347495, tagged, tagged_row));
    size_t binary_rows = 0, stay_binary = 0, to_mp3 = 0, to_other = 0, audio_left = 0, mp3_rows = 0, mp3_lost = 0;
    bool saw_tagged = false;
    auto decodes = [&](uint32_t base, const std::vector<uint8_t>& bytes) {
        const auto clips = castlemist::audio::extract(bytes.data(), bytes.size());
        CHECK_EQ(clips.size(), size_t(1));
        if (clips.size() != 1) return;
        castlemist::snd::Pcm pcm;
        CHECK(castlemist::snd::decode(clips[0].data.data(), clips[0].data.size(), pcm));
        CHECK(pcm.seconds() > 0);
        std::printf("    baseId %u: %zu B, %s clip of %zu B at %zu, %.2f s\n", base, bytes.size(),
                    castlemist::audio::codecName(clips[0].codec), clips[0].data.size(), clips[0].offset, pcm.seconds());
    };
    for (uint32_t base : db::query_base_ids("binary", "", 0, false, false, 1 << 30)) {
        const auto bytes = indexed_bytes(dat, base);
        const db::Sniff s = db::sniff_payload(bytes);
        ++binary_rows;
        if (s.type == "binary") {
            ++stay_binary;
            if (!bytes.empty() &&
                castlemist::audio::classifyAudio(bytes.data(), bytes.size()).kind == castlemist::audio::AudioCheck::Audio) {
                ++audio_left;
                std::printf("    baseId %u stays binary but is a whole audio file\n", base);
            }
        } else if (s.type == "mp3") {
            ++to_mp3;
            saw_tagged = saw_tagged || base == tagged;
            CHECK(bytes.size() > 3 && bytes[0] == 'I' && bytes[1] == 'D' && bytes[2] == '3');
            decodes(base, bytes);
        } else {
            ++to_other;
            std::printf("    baseId %u: binary -> %s\n", base, s.type.c_str());
        }
    }
    for (uint32_t base : db::query_base_ids("mp3", "", 0, false, false, 1 << 30)) {
        const auto bytes = indexed_bytes(dat, base);
        ++mp3_rows;
        if (db::sniff_payload(bytes).type != "mp3") ++mp3_lost;
        if (base == tagged) {
            saw_tagged = true;
            decodes(base, bytes);
        }
    }
    std::printf("    binary rows %zu: %zu stay binary, %zu -> mp3, %zu -> another type; %zu whole audio files left\n",
                binary_rows, stay_binary, to_mp3, to_other, audio_left);
    std::printf("    mp3 rows %zu: %zu no longer mp3\n", mp3_rows, mp3_lost);
    CHECK(saw_tagged);
    CHECK_EQ(to_other, size_t(0));
    CHECK_EQ(audio_left, size_t(0));
    CHECK_EQ(mp3_lost, size_t(0));
    CHECK(to_mp3 <= 1);
}
