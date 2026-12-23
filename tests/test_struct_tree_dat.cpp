// The Structure tab's parser over the real archive (castlemist/native/BinaryParser.h).
//
// The tab used to read the whole entry in one pass on the UI thread. The parser now
// opens a file level by level; the tree it gives must be the old one, node for node.
// The old parser is kept in tests/reference_binary_parser.cpp as the oracle. Files of
// 25 packfile types (31 files) are compared in full, and the largest files are timed.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/native/BinaryParser.h"
#include "castlemist/ui/struct_tree.h"
#include "reference_binary_parser.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fixture = castlemist::test::gw2;
namespace st = castlemist::structtree;

namespace {

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

struct Sample {
    uint32_t file_id;
    const char* type;
};

// The largest file of its type in the archive of 2026-12 (gw2_index.db, size_final) for
// the types whose largest file the old parser reads in seconds, a mid-size file for the
// others, the map shadow the 10 s freeze was measured on, and the small types.
const Sample kCompared[] = {
    {2414076, "mpsd"}, {197242, "mpsd"},  {1498192, "mpsd"}, {154681, "cmpc"},  {1282830, "cntc"}, {81639, "prlt"},
    {184788, "anic"},  {3747893, "ASND"}, {9144, "ASND"},    {2141258, "hvkC"}, {184691, "ABIX"},  {1002424, "ABNK"},
    {198300, "txtv"},  {47718, "CINP"},   {13211, "AMSP"},   {3376102, "AMAT"}, {45354, "AMAT"},   {97460, "PIMG"},
    {30450, "MODL"},   {13978, "MODL"},   {1956299, "mapc"}, {1472382, "mapc"}, {110865, "txtm"},  {198298, "txtV"},
    {578776, "eula"},  {184803, "emoc"},  {186291, "STAR"},  {154945, "AFNT"},  {198302, "mMet"},  {2591051, "bone"},
    {198320, "cmaC"},
};

// The largest map shadow, map and model: 15 to 34 million rows each. The old parser
// took 42 s, 32 s and 73 s on them (debug build, 2026-12-21), so they are only timed.
const Sample kGiants[] = {{2648247, "mpsd"}, {2645519, "mapc"}, {1213614, "MODL"}};

[[noreturn]] void differ(const std::string& where, const std::string& what) {
    castlemist::test::fail(__FILE__, __LINE__, where + ": " + what);
}

/// Fails unless @p got, opened level by level from @p file, is @p want node for node.
void same_tree(const ParsedNode& want, ParsedFile& file, ParsedNode& got, const std::string& path, size_t& nodes) {
    ++nodes;
    if (want.name != got.name) differ(path, "name '" + got.name + "' for '" + want.name + "'");
    if (want.typeName != got.typeName) differ(path + "/" + want.name, "type '" + got.typeName + "'");
    if (want.valueString != got.valueString)
        differ(path + "/" + want.name, "value '" + got.valueString + "' for '" + want.valueString + "'");
    if (want.offset != got.offset || want.size != got.size) differ(path + "/" + want.name, "offset or size");
    if (want.children.size() != got.childCount())
        differ(path + "/" + want.name, std::to_string(got.childCount()) + " children for " +
                                           std::to_string(want.children.size()));
    if (want.valueString == "(node cap)") differ(path + "/" + want.name, "the old parser hit its node cap");
    if (got.childCount() > 8) file.expand(got, got.childCount() / 3);   // in two steps, as rows are shown in parts
    file.expand(got);
    if (got.pending || got.children.size() != want.children.size()) differ(path + "/" + want.name, "children not built");
    if (want.children.empty()) return;
    const std::string here = path + "/" + want.name;
    for (size_t i = 0; i < want.children.size(); ++i) same_tree(*want.children[i], file, *got.children[i], here, nodes);
}

/// What the tab reads when the file is opened and each chunk is clicked: the root's
/// rows and every chunk's own rows. Returns the row count.
size_t open_chunks(ParsedFile& file) {
    size_t rows = 0;
    for (const st::LevelRow& chunk : st::level_rows(&file, *file.root())) {
        ++rows;
        if (chunk.node) rows += st::level_rows(&file, *chunk.node).size();
    }
    return rows;
}

/// The node with the most children among the rows open_chunks() read and their own rows.
ParsedNode* widest(ParsedFile& file) {
    ParsedNode* best = file.root().get();
    for (const auto& chunk : file.root()->children)
        for (const auto& field : chunk->children) {
            if (field->childCount() > best->childCount()) best = field.get();
            if (field->childCount() > 64) continue;   // a wide one is not opened just to look under it
            file.expand(*field);
            for (const auto& under : field->children)
                if (under->childCount() > best->childCount()) best = under.get();
        }
    return best;
}

} // namespace

CM_TEST(struct_tree_dat, the_tree_is_the_old_parsers_for_31_files_of_25_types) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!fixture::ensure_template()) SKIP_NO_DATA("no struct template");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    std::printf("\n  %-4s %8s %9s %10s | %9s %9s | %8s %9s %9s\n", "type", "file id", "bytes", "rows", "old read",
                "old free", "new open", "+ chunks", "read all");
    size_t total = 0;
    double old_ms = 0, new_ms = 0;
    for (const Sample& s : kCompared) {
        const uint32_t row = FIXTURE_ROW(dat, s.file_id, s.type);
        const auto bytes = std::make_shared<const std::vector<uint8_t>>(fixture::row_bytes(dat, row));
        const std::string name = std::string(s.type) + " " + std::to_string(s.file_id);

        ParsedNodePtr want;
        std::string want_err;
        auto t0 = std::chrono::steady_clock::now();
        const bool want_ok = ReferenceBinaryParser().parse(*bytes, *tpl, want, want_err);
        const double old_read = ms_since(t0);

        std::string err;
        t0 = std::chrono::steady_clock::now();
        const std::shared_ptr<ParsedFile> file = ParsedFile::open(bytes, tpl, err);
        const double open_ms = ms_since(t0);
        CHECK_EQ(file != nullptr, want_ok);
        CHECK_EQ(err, want_err);
        if (!want_ok) castlemist::test::fail(__FILE__, __LINE__, name + " is not read by the old parser: " + want_err);
        t0 = std::chrono::steady_clock::now();
        open_chunks(*file);
        const double chunks_ms = ms_since(t0);

        size_t nodes = 0;
        same_tree(*want, *file, *file->root(), name, nodes);

        // Read whole by the new parser (gw2dat_cli parse): the same tree again, and its time.
        ParsedNodePtr whole;
        t0 = std::chrono::steady_clock::now();
        CHECK(BinaryParser().parse(*bytes, *tpl, whole, err));
        const double all_ms = ms_since(t0);
        CHECK_EQ(whole->children.size(), want->children.size());

        t0 = std::chrono::steady_clock::now();
        want.reset();
        const double old_free = ms_since(t0);
        std::printf("  %-4s %8u %9zu %10zu | %7.0f ms %6.0f ms | %5.1f ms %6.1f ms %6.0f ms\n", s.type, s.file_id,
                    bytes->size(), nodes, old_read, old_free, open_ms, chunks_ms, all_ms);
        std::fflush(stdout);
        total += nodes;
        old_ms += old_read;
        new_ms += open_ms + chunks_ms;
    }
    std::printf("  %zu rows compared; old read %.0f ms in all, new open and chunks %.0f ms\n", total, old_ms, new_ms);
    CHECK(total > 10000000);
}

CM_TEST(struct_tree_dat, the_largest_files_open_at_once) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!fixture::ensure_template()) SKIP_NO_DATA("no struct template");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    std::printf("\n");
    for (const Sample& s : kGiants) {
        const uint32_t row = FIXTURE_ROW(dat, s.file_id, s.type);
        const auto bytes = std::make_shared<const std::vector<uint8_t>>(fixture::row_bytes(dat, row));
        std::string err;
        auto t0 = std::chrono::steady_clock::now();
        const std::shared_ptr<ParsedFile> file = ParsedFile::open(bytes, tpl, err);
        const double open_ms = ms_since(t0);
        CHECK(file != nullptr);
        t0 = std::chrono::steady_clock::now();
        const size_t rows = open_chunks(*file);
        const double chunks_ms = ms_since(t0);
        ParsedNode* wide = widest(*file);
        const size_t wide_count = wide->childCount();
        t0 = std::chrono::steady_clock::now();
        const size_t shown = st::level_rows(file.get(), *wide).size();
        const double wide_ms = ms_since(t0);
        std::printf("  %-4s %8u %9zu bytes: open %.1f ms, its %zu chunk rows %.1f ms, the widest node (%zu rows, "
                    "%zu shown) %.0f ms\n",
                    s.type, s.file_id, bytes->size(), open_ms, rows, chunks_ms, wide_count, shown, wide_ms);
        std::fflush(stdout);
        CHECK(open_ms + chunks_ms < 2000.0);   // 32 to 73 s before, in a debug build
        CHECK(shown <= st::kRowsPerStep + 1);
    }
}
