/// @file
/// @brief Real-data checks for the game's paged pictures (castlemist/world/map_pictures.h): every
///        PIMG file of the archive has a name, how many there are of each kind, and what the
///        alpha of each kind holds: water only in the explored floors.
///
/// Needs Gw2.dat, the struct template and an index (GW2_TEST_INDEX_DB, for the list of PIMG files).
/// The exact counts are checked only against the archive they were measured on (2026-12-20).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/pimg_paged.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/map_pictures.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace ex = castlemist::extract;
namespace fmt = castlemist::format;
using Kind = fmt::MapPictureKind;

namespace {

constexpr const char* kMeasuredRevision = "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    if (dat.mft_data_list.empty()) {
        const char* path = std::getenv("GW2_TEST_DAT");
        if (castlemist::test::gate_data_free() || !path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
        load_dat_file(dat, path);
    }
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("set GW2_TEST_TEMPLATE");
    return dat;
}

const fmt::MapPictures& pictures() {
    static const fmt::MapPictures all = castlemist::world::read_map_pictures(shared_dat(), 6);
    return all;
}

/// What the alpha of some pages holds.
struct Alpha {
    size_t pictures = 0, pages = 0, pixels = 0, none = 0, full = 0;
    size_t with_clear = 0;     ///< pictures with a pixel below 250
    size_t solid_clear = 0;    ///< solid pages that are not opaque
    double part(size_t n) const { return pixels ? 100.0 * n / pixels : 0; }
};

} // namespace

CM_TEST(map_pictures_dat, every_paged_picture_has_a_name) {
    Gw2Dat& dat = shared_dat();
    const fmt::MapPictures& all = pictures();
    CHECK_EQ(all.error, std::string());
    const auto name = [&](uint32_t file) { return all.find(file) ? all.find(file)->name : std::string(); };
    CHECK_EQ(name(100139), std::string("Tyria (Surface), floor 1, explored, zoom 0"));
    CHECK_EQ(name(100054), std::string("Tyria (Surface), floor 1, explored, far view"));
    CHECK(name(96113).starts_with("World map, not explored"));
    CHECK(name(97460).starts_with("World map, not explored"));
    CHECK_EQ(name(99660), std::string("Inside a building, Brisban Wildlands, floor 1"));
    // The note counted 63 insides in Divinity's Reach, 9 of them on floor 2.
    size_t reach = 0, upstairs = 0;
    for (const auto& p : all.all())
        if (p.kind == Kind::Inside && p.map == 18) ++reach, upstairs += p.floor == 2;
    std::printf("    insides of Divinity's Reach: %zu, on floor 2: %zu\n", reach, upstairs);
    CHECK(reach > 40 && upstairs > 0);
    CHECK(name(157365) == "World map, clouds" && name(157366) == "World map, clouds");
    std::array<size_t, fmt::kMapPictureKinds> kinds{};
    size_t unnamed = 0;
    for (const auto& p : all.all()) {
        ++kinds[static_cast<size_t>(p.kind)];
        CHECK(!p.name.empty());
        unnamed += p.kind != Kind::Cloud && p.kind != Kind::Plain && p.kind != Kind::Unexplored && p.place.empty();
    }
    for (size_t k = 0; k < kinds.size(); ++k) std::printf("    %-18s %zu\n", fmt::map_picture_kind_name(static_cast<Kind>(k)), kinds[k]);
    std::printf("    without a place's name: %zu; pages: %zu\n", unnamed, all.pages().size());

    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (idx && *idx) {
        std::string err;
        const std::string s(idx);
        CHECK(db::open(std::wstring(s.begin(), s.end()), err));
        db::bind_archive(db::archive_identity_of(dat).to_string());
        const auto bases = db::query_base_ids("", "PIMG", 0, false, false, 1 << 30);
        db::close();
        db::bind_archive("");
        size_t missing = 0;
        for (const uint32_t base : bases) {
            const std::vector<uint32_t> files = get_by_file_id(dat, base);
            if (std::any_of(files.begin(), files.end(), [&](uint32_t f) { return all.find(f) != nullptr; })) continue;
            if (++missing <= 10) std::printf("    no name: base %u, file %u\n", base, files.empty() ? 0 : files.front());
        }
        std::printf("    paged pictures in the index: %zu, without a name: %zu\n", bases.size(), missing);
        CHECK_EQ(missing, size_t(0));
    }
    // The table comes back from its file as it was.
    const std::string text = fmt::map_pictures_text(all, "x");
    std::printf("    the file: %zu bytes\n", text.size());
    const fmt::MapPictures back = fmt::parse_map_pictures(text, "x");
    CHECK_EQ(back.all().size(), all.all().size());
    CHECK(back.pages() == all.pages());
}

CM_TEST(map_pictures_dat, only_explored_floors_hold_water) {
    Gw2Dat& dat = shared_dat();
    const ex::PagedSource source(dat.file_info.file_path);
    std::array<Alpha, fmt::kMapPictureKinds> kinds;
    size_t stacked = 0;
    for (const auto& p : pictures().all()) {
        const auto bytes = castlemist::world::read_file_bytes(dat, p.file);
        ex::PagedImage grid;
        if (!bytes || !ex::parse_paged_image(*bytes, true, grid) || grid.data) continue;
        Alpha& a = kinds[static_cast<size_t>(p.kind)];
        ++a.pictures;
        bool clear = false;
        std::vector<ex::PagedImage::Page> textured;
        for (const auto& page : grid.pages) {
            stacked += page.next >= 0;
            if (page.file_id) textured.push_back(page);
            else a.solid_clear += page.rgba[3] != 255;
        }
        constexpr size_t kLook = 3;   // pages of each picture, spread over it
        constexpr int kSide = 128;
        for (size_t i = 0; i < std::min(kLook, textured.size()); ++i) {
            ex::PagedImage::Page page = textured[i * textured.size() / std::min(kLook, textured.size())];
            const uint32_t base = get_by_base_id(dat, page.file_id);
            if (!base) continue;
            const MftData& e = dat.mft_data_list[base - 1];
            page.offset = e.offset, page.size = e.size, page.compressed = e.compression_flag != 0;
            std::vector<uint8_t> px(size_t(kSide) * kSide * 4);
            if (!source.decode(page, kSide, kSide, px.data(), true)) continue;
            ++a.pages;
            for (size_t k = 3; k < px.size(); k += 4) {
                ++a.pixels;
                a.none += px[k] <= 2;
                a.full += px[k] >= 253;
                clear |= px[k] < 250;
            }
        }
        a.with_clear += clear;
    }
    for (size_t k = 0; k < kinds.size(); ++k) {
        const Alpha& a = kinds[k];
        std::printf("    %-18s %5zu pictures, %5zu pages looked at: alpha 0 %5.1f %%, 255 %5.1f %%, between %5.1f %%; not solid: %zu; clear solid pages: %zu\n",
                    fmt::map_picture_kind_name(static_cast<Kind>(k)), a.pictures, a.pages, a.part(a.none), a.part(a.full),
                    a.part(a.pixels - a.none - a.full), a.with_clear, a.solid_clear);
    }
    std::printf("    pages with another over them: %zu\n", stacked);
    // The painted world before it is explored has no see-through part.
    CHECK_EQ(kinds[static_cast<size_t>(Kind::Unexplored)].with_clear, size_t(0));
}

CM_TEST(map_pictures_dat, the_land_is_whole) {
    Gw2Dat& dat = shared_dat();
    fmt::set_loaded_map_pictures(std::make_shared<const fmt::MapPictures>(fmt::parse_map_pictures(fmt::map_pictures_text(pictures(), "x"), "x")));
    const auto entry = [&](uint32_t file) { return extract_entry(dat, get_by_base_id(dat, file) - 1); };
    const auto see_through = [](const std::vector<uint8_t>& px) {
        size_t n = 0;
        for (size_t i = 3; i < px.size(); i += 4) n += px[i] != 255;
        return n;
    };
    // The large map is handed to the viewer as water; one of its pages is painted alone too.
    const ExtractedEntry map = entry(100139);
    CHECK(map.map_water && map.pimg_paged && map.pimg_paged->water);
    size_t looked = 0;
    for (const auto& page : map.pimg_paged->pages) {
        if (!page.file_id || ++looked % 400 != 1) continue;
        const ExtractedEntry e = entry(page.file_id);
        CHECK(e.map_water && e.is_image);
        CHECK_EQ(see_through(e.preview_pixels), size_t(0));
        CHECK_EQ(e.stored_pixels.size(), e.preview_pixels.size());
        for (size_t i = 0; i < e.stored_pixels.size(); i += 4)
            if (e.stored_pixels[i + 3] == 0) CHECK(std::equal(&e.stored_pixels[i], &e.stored_pixels[i] + 3, &e.preview_pixels[i]));
    }
    // A building's inside keeps its own see-through parts.
    const ExtractedEntry inside = entry(99660);
    CHECK(!inside.map_water && inside.stored_pixels.empty());
    CHECK(see_through(inside.preview_pixels) > 0);
    fmt::set_loaded_map_pictures(nullptr);
}
