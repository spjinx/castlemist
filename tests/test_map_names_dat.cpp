/// @file
/// @brief Real-data checks for the map names (castlemist/format/map_names.h): the content
///        database's map objects and the text files of every language.
///
/// Needs Gw2.dat and its index. The exact counts are checked only against the archive
/// they were measured on (2026-12-22, the archive patched 2026-12-20) and without string keys.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map_guids.h"
#include "castlemist/format/map_metadata.h"
#include "castlemist/format/map_names.h"
#include "castlemist/format/strs_keys.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace fmt = castlemist::format;
namespace fixture = castlemist::test::gw2;

namespace {

constexpr const char* kMeasuredRevision = "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";
constexpr uint32_t kMapList = 198302;   // mMet

} // namespace

CM_TEST(map_names_dat, maps_have_their_names_in_five_languages) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat and an index");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");

    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    struct CloseIndex {
        ~CloseIndex() {
            db::close();
            db::bind_archive({});
        }
    } close;
    std::string error;
    if (!db::open(std::filesystem::path(index_path).wstring(), error)) castlemist::test::fail(__FILE__, __LINE__, error);
    const std::string revision = db::archive_identity_of(dat).to_string();
    db::bind_archive(revision);

    const auto file_bytes = [&](uint32_t file) {
        uint32_t row = 0;
        const uint32_t base = get_by_base_id(dat, file);
        return base && mft_row_of_base_id(dat, base, row) ? fixture::row_bytes(dat, row) : std::vector<uint8_t>();
    };
    const auto start = std::chrono::steady_clock::now();
    std::vector<std::pair<uint32_t, uint32_t>> packs;   // (lowest file id, base)
    for (uint32_t base : db::packfiles_with_chunk("Main", 0)) {
        if (db::lookup(base).container != "cntc") continue;
        const auto ids = get_by_file_id(dat, base);
        packs.emplace_back(ids.empty() ? UINT32_MAX : *std::min_element(ids.begin(), ids.end()), base);
    }
    std::sort(packs.begin(), packs.end());
    fmt::ContentMapDirectory dir;
    for (const auto& [fid, base] : packs) {
        uint32_t row = 0;
        CHECK(mft_row_of_base_id(dat, base, row));
        dir.add_pack(fixture::row_bytes(dat, row));
    }
    dir.finish();
    const fmt::TextManifest texts = fmt::read_text_manifest(file_bytes(fmt::kTextManifestFile));
    CHECK_EQ(texts.per_file, 1024u);
    CHECK_EQ(texts.languages.size(), size_t{6});
    const fmt::MapNames en = fmt::name_maps(dir, texts, 0, file_bytes, &error);
    CHECK(!en.empty());
    const auto named = [](const fmt::MapNames& n) {
        return static_cast<size_t>(std::count_if(n.maps().begin(), n.maps().end(), [](const fmt::MapName& m) { return !m.name.empty(); }));
    };
    size_t files_named = 0;
    for (uint32_t f : en.files()) files_named += !en.file_name(f).empty();
    std::printf("\n  %zu maps, %zu named; %zu map files, %zu named; %.1f s\n", en.maps().size(), named(en), en.files().size(), files_named,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());

    // Whatever the patch: a map, a city, a raid, a fractal.
    const auto is = [&](uint32_t id, uint32_t file, uint32_t type, const char* name) {
        const fmt::MapName* m = en.by_id(id);
        CHECK(m != nullptr);
        if (!m) return;
        CHECK_EQ(m->file_id, file);
        CHECK_EQ(m->type, type);
        CHECK_EQ(m->name, std::string(name));
    };
    is(15, 192711, 5, "Queensdale");
    is(50, 191000, 5, "Lion's Arch");
    is(1147, 1151420, 5, "Spirit Vale");
    is(1177, 1605344, 4, "Fractals of the Mists");
    CHECK_EQ(en.file_name(192711), std::string("Queensdale"));
    CHECK_EQ(en.file_name(1151420), std::string("Spirit Vale"));
    CHECK_EQ(en.file_label(1605344), std::string("Fractals of the Mists \xC2\xB7 map 1177"));
    // A map file without a name keeps only the developers' word.
    CHECK_EQ(en.file_name(1796999), std::string());
    CHECK_EQ(en.file_codename(1796999), std::string("ValleyArchKiel"));

    const char* const queensdale[] = {"Queensdale", nullptr, "La Vall\xC3\xA9" "e de la reine", "K\xC3\xB6nigintal", "Valle de la Reina",
                                      "\xE5\xA5\xB3\xE7\x8E\x8B\xE8\xB0\xB7"};
    for (uint32_t l = 2; l < 6; ++l) {
        const fmt::MapNames n = fmt::name_maps(dir, texts, l, file_bytes);
        CHECK_EQ(n.file_name(192711), std::string(queensdale[l]));
        CHECK_EQ(named(n), named(en));
        for (const fmt::MapName& m : n.maps()) CHECK(m.name.find('[') == std::string::npos);   // no grammar marks
    }
    CHECK(fmt::name_maps(dir, texts, 1, file_bytes).empty());   // Korean: the archive has no text

    // The game's own list of maps: every id is known here, with the same type.
    const fmt::MapMetadata list = fmt::read_map_metadata(file_bytes(kMapList));
    CHECK(list.ok);
    size_t listed_named = 0;
    for (const fmt::MapMetadataEntry& e : list.maps) {
        const fmt::MapName* m = en.by_id(e.map_id);
        CHECK(m != nullptr);
        if (!m) continue;
        CHECK_EQ(m->type, uint32_t{e.type});
        listed_named += !m->name.empty();
    }
    std::printf("  the game's list: %zu maps, %zu named\n", list.maps.size(), listed_named);

    // What the app keeps reads back the same.
    const fmt::MapNames kept = fmt::parse_map_names(fmt::map_names_text(en, revision), revision);
    CHECK_EQ(kept.maps().size(), en.maps().size());
    CHECK_EQ(kept.file_label(1605344), en.file_label(1605344));

    if (revision != kMeasuredRevision || castlemist::skeys::key_count()) {
        std::printf("  Another archive, or string keys loaded: the counts are printed, not checked.\n");
        return;
    }
    CHECK_EQ(en.maps().size(), size_t{1560});
    CHECK_EQ(en.files().size(), size_t{289});
    CHECK_EQ(named(en), size_t{1356});
}
