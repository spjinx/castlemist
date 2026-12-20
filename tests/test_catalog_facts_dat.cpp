/// @file
/// @brief The catalogue's index facts (db/catalog_facts.h, extract read_index_clues) on
///        a real Gw2.dat, and the category tree an index with them gives.
///
/// What is checked holds whatever a patch adds: the text-pack manifest lists string
/// tables under five languages, every file it lists is a string table, the bitmap font
/// table's references are files the archive has. With GW2_TEST_INDEX_DB (an index of
/// clue revision 5 or later) the catalogue is built from it, its tree printed with the
/// counts for the branch report, and every entry that needs a fact has one.
///
/// Skips without a Gw2.dat; each fixture is a fileId (gw2_fixture.h).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/catalog_facts.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

/// CHECK with a message saying which case of a loop failed.
#define CHECK_MSG(expr, msg)     do {         if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg));     } while (0)

namespace {

namespace ex = castlemist::extract;
namespace cat = castlemist::ui::shell;

constexpr const char* kDefaultDat = R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

/// The text-pack manifest (txtm) `gw2dat_cli text-base` reads by default.
constexpr uint32_t kTextManifest = 110865;
/// The bitmap font table (AFNT).
constexpr uint32_t kFontTable = 154945;

Gw2Dat& facts_dat() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried) {
        tried = true;
        if (!::castlemist::test::gate_data_free()) {
            const char* env = std::getenv("GW2_TEST_DAT");
            const std::string path = (env && *env) ? env : kDefaultDat;
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                try {
                    load_dat_file(dat, path);
                    ok = !dat.mft_data_list.empty();
                } catch (const std::exception&) {
                    ok = false;
                }
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

/// The type tag of the entry @p file_id names; "" when the archive has none.
std::string tag_of_file(Gw2Dat& dat, uint32_t file_id) {
    const uint32_t base = get_by_base_id(dat, file_id);
    if (base == 0 || base > dat.mft_data_list.size()) return {};
    return castlemist::test::gw2::type_tag(castlemist::test::gw2::row_bytes(dat, base - 1));
}

} // namespace

CM_TEST(catalog_facts_dat, the_text_manifest_lists_each_languages_string_tables) {
    Gw2Dat& dat = facts_dat();
    const std::vector<uint8_t> txtm = castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, kTextManifest, "txtm"));
    const auto files = ex::read_text_manifest_files(txtm, castlemist::db::kMaxClueLinks);
    std::map<uint32_t, size_t> per_language;
    for (const auto& [f, language] : files) ++per_language[language];
    for (const auto& [language, n] : per_language)
        std::printf("    language %u: %zu string tables\n", language, n);
    // English, French, German, Spanish and Chinese; the Korean list is empty.
    for (uint32_t language : {0u, 2u, 3u, 4u, 5u}) CHECK_MSG(per_language[language] > 100, std::to_string(language));
    CHECK_EQ(per_language[0], per_language[5]);
    // Every file it lists is a string table: a spread sample of them.
    for (size_t i = 0; i < files.size(); i += 97)
        CHECK_MSG(tag_of_file(dat, files[i].first) == "strs", "fileId " + std::to_string(files[i].first));
    // The index's clue reader stores the same files, tagged 1 + language.
    castlemist::db::EntryClues clues;
    ex::read_index_clues("packfile", "txtm", txtm, nlohmann::json::object(), clues);
    CHECK(clues.status == castlemist::db::ClueRead::Ok);
    CHECK_EQ(clues.links.size(), files.size());
    if (!clues.links.empty() && !files.empty()) {
        CHECK_EQ(clues.links.front().file_id, files.front().first);
        CHECK_EQ(clues.links.front().tag, files.front().second + 1);
    }
}

CM_TEST(catalog_facts_dat, the_font_tables_references_are_files_of_the_archive) {
    Gw2Dat& dat = facts_dat();
    const std::vector<uint8_t> afnt = castlemist::test::gw2::row_bytes(dat, FIXTURE_ROW(dat, kFontTable, "AFNT"));
    const std::vector<uint32_t> links = ex::read_font_links(afnt, castlemist::db::kMaxClueLinks);
    std::map<std::string, size_t> tags;
    for (uint32_t f : links) ++tags[tag_of_file(dat, f)];
    for (const auto& [tag, n] : tags) std::printf("    %-8s %zu\n", tag.empty() ? "(none)" : tag.c_str(), n);
    CHECK(std::is_sorted(links.begin(), links.end()));
    // The scan by encoding (UNPROVEN layout, name_guess.h) also finds values that only
    // look like references: they resolve to no file, and the catalogue ignores them. The
    // ones that resolve are the glyph pages, headerless files the sniffer calls binary.
    size_t resolved = 0;
    for (const auto& [tag, n] : tags) resolved += tag.empty() ? 0 : n;
    CHECK(resolved >= 300);
}

// CASTLEMIST_TEXT_CENSUS=<file>: every text entry's kind and its first bytes, one per
// line, to judge text_kind()'s rules on the whole archive (needs GW2_TEST_INDEX_DB).
CM_TEST(catalog_facts_dat, text_census) {
    const char* out_path = std::getenv("CASTLEMIST_TEXT_CENSUS");
    if (!out_path || !*out_path) SKIP_NO_DATA("set CASTLEMIST_TEXT_CENSUS=<file> to write the census");
    Gw2Dat& dat = facts_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    const std::string s = idx;
    if (!castlemist::db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    std::vector<uint32_t> bases;
    castlemist::db::load_meta_map([&](uint32_t base, const char* type, const char*) {
        if (type && std::string(type) == "text") bases.push_back(base);
    });
    castlemist::db::bind_archive("");
    castlemist::db::close();
    FILE* out = std::fopen(out_path, "wb");
    CHECK(out != nullptr);
    if (!out) return;
    for (uint32_t base : bases) {
        if (base == 0 || base > dat.mft_data_list.size()) continue;
        const std::vector<uint8_t> d = castlemist::test::gw2::row_bytes(dat, base - 1);
        std::string head;
        for (size_t i = 0; i < d.size() && head.size() < 160; ++i)
            head += d[i] == '\n' ? std::string("\\n")
                    : d[i] == '\r' || d[i] == '\t' ? std::string(" ")
                                                    : std::string(1, static_cast<char>(d[i]));
        std::fprintf(out, "%u\t%s\t%zu\t%s\n", base, castlemist::db::text_kind(d), d.size(), head.c_str());
        // CASTLEMIST_TEXT_DUMP=<dir>: each text whole, as <base>.txt, to study the rules.
        if (const char* dir = std::getenv("CASTLEMIST_TEXT_DUMP"); dir && *dir)
            if (FILE* f = std::fopen((std::string(dir) + "/" + std::to_string(base) + ".txt").c_str(), "wb")) {
                std::fwrite(d.data(), 1, d.size(), f);
                std::fclose(f);
            }
    }
    std::fclose(out);
    std::printf("    %zu text entries -> %s\n", bases.size(), out_path);
}

CM_TEST(catalog_facts_dat, an_index_with_facts_files_every_entry) {
    Gw2Dat& dat = facts_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB (an index of clue revision 5 or later)");
    std::string err;
    const std::string s = idx;
    if (!castlemist::db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    const auto status = castlemist::db::status();
    if (!status.fact_tables ||
        castlemist::db::clue_revision_of(status.clue_provenance) < castlemist::db::kModelAnimationClueRevision) {
        castlemist::db::bind_archive("");
        castlemist::db::close();
        SKIP_NO_DATA("GW2_TEST_INDEX_DB predates the updated catalogue facts (clue revision 5): update it");
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto last = t0;
    std::string stage, stages;  // the time each stage took, for the branch report
    const auto c = cat::load_catalog_from_index([&](const char* what, float) {
        const auto now = std::chrono::steady_clock::now();
        if (!stage.empty())
            stages += "      " + stage + ": " +
                      std::to_string(static_cast<long>(std::chrono::duration<double, std::milli>(now - last).count())) +
                      " ms\n";
        stage = what;
        last = now;
    });
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    catalogue: %zu rows, %zu nodes, %.0f ms\n%s", c->rows(), c->nodes.size(), ms, stages.c_str());
    for (size_t i = 0; i < c->nodes.size(); ++i) {
        const cat::Node& n = c->nodes[i];
        // The size nodes are many: the report wants the categories.
        if (n.depth > 0 && !n.has_children && n.label.find("\u00D7") != std::string::npos) continue;
        std::printf("    %*s%s  %s\n", n.depth * 2, "", n.label.c_str(), cat::format_count(n.count).c_str());
    }
    std::map<cat::Kind, size_t> kinds;
    for (uint32_t r = 0; r < c->rows(); ++r) ++kinds[c->kind_of_row(r)];
    // Every entry that needs a fact has one: no model with meshes left unsorted, no packed
    // sound without its codec, no string table without its language, no unsorted text.
    CHECK_EQ(kinds[cat::Kind::Meshes], 0u);
    CHECK_EQ(kinds[cat::Kind::Packed], 0u);
    CHECK_EQ(kinds[cat::Kind::Strings], 0u);
    CHECK_EQ(kinds[cat::Kind::Text], 0u);
    CHECK(kinds[cat::Kind::FontGlyphs] > 100);
    // Each size node's rows have that size: Generic Textures is split.
    CHECK(c->nodes[c->node_of_kind(cat::Kind::TexGeneric)].has_children);
    // All entries is every row, and the top categories share them out.
    size_t top = 0;
    for (size_t i = 1; i < c->nodes.size(); ++i)
        if (c->nodes[i].parent < 0) top += c->nodes[i].count;
    CHECK_EQ(top, c->rows());
    castlemist::db::bind_archive("");
    castlemist::db::close();
}
