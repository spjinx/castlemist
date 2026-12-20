/// @file
/// @brief Real-data checks for the shell's text viewer (castlemist/ui/shell_text.h)
///        and the TextPack listing (castlemist/extract/textpack_listing.h).
///
/// Both walk every indexed entry of their kind, so they need GW2_TEST_INDEX_DB as well
/// as Gw2.dat, and skip without them. They print what they find (the language of each
/// text, the records of each text pack); the checks are the properties every text
/// must keep, not counts of one archive revision.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/textpack_listing.h"
#include "castlemist/ui/shell_text.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace db = castlemist::db;
namespace gw2 = castlemist::test::gw2;
namespace shell = castlemist::ui::shell;

namespace {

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

struct TestIndex {
    explicit TestIndex(Gw2Dat& dat) {
        const char* idx = std::getenv("GW2_TEST_INDEX_DB");
        if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
        std::string err;
        const std::string s(idx);
        if (!db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
        db::bind_archive(db::archive_identity_of(dat).to_string());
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
};

std::vector<uint8_t> bytes_of_base(Gw2Dat& dat, uint32_t base) {
    uint32_t row = 0;
    if (!mft_row_of_base_id(dat, base, row)) return {};
    try {
        const MftData& entry = dat.mft_data_list[row];
        const auto raw = read_entry_bytes(dat.file_info.file_path, entry);
        // The preview and index both strip archive framing from uncompressed entries.
        return castlemist::cmp::decode_entry(raw, entry.compression_flag != 0);
    } catch (const std::exception&) {
        return {};
    }
}

} // namespace

// Every text the index holds: which language it reads as, and every document keeps
// its colours inside its text, in order, never overlapping, and its rows cover it.
CM_TEST(shell_text_dat, every_indexed_text_reads_and_colours_cleanly) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    const auto bases = db::query_base_ids("text", "", 0, false, false, 1 << 30);
    CHECK(!bases.empty());
    const auto status = db::status();
    const bool check_facts = status.fact_tables &&
                             db::clue_revision_of(status.clue_provenance) >= db::kModelAnimationClueRevision;
    std::map<uint32_t, std::string> indexed_kinds;
    if (check_facts) {
        CHECK(db::load_entry_facts([&](uint32_t base, const char* kind, uint32_t, uint32_t) {
            if (kind && std::binary_search(bases.begin(), bases.end(), base))
                indexed_kinds.emplace(base, kind);
        }));
        CHECK_EQ(indexed_kinds.size(), bases.size());
    }
    using Lang = shell::TextLang;
    const std::map<std::string_view, Lang> highlight_of{
        {"actionscript", Lang::ActionScript}, {"css", Lang::Css}, {"documentation", Lang::Plain},
        {"html", Lang::Markup}, {"javascript", Lang::JavaScript}, {"json", Lang::Json},
        {"license", Lang::Plain}, {"php", Lang::Php}, {"plain", Lang::Plain}, {"xml", Lang::Markup},
    };
    std::map<std::string, size_t> langs;
    const char* list = std::getenv("CM_TEXT_DAT_LIST");
    size_t unread = 0, truncated = 0, too_large = 0, bad_tokens = 0, bad_rows = 0;
    uint32_t slowest = 0;
    long long slowest_ms = 0;
    for (uint32_t base : bases) {
        const std::vector<uint8_t> bytes = bytes_of_base(dat, base);
        if (bytes.empty()) {
            ++unread;
            continue;
        }
        const auto t0 = std::chrono::steady_clock::now();
        auto doc = shell::text_document_from_bytes(bytes);
        if (check_facts) {
            const auto expect = highlight_of.at(indexed_kinds.at(base));
            if (doc->lang() != expect)
                castlemist::test::fail(__FILE__, __LINE__, "text kind differs for base " + std::to_string(base));
        }
        const shell::TextLayout rows = shell::text_layout(*doc, 0);
        const long long ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        if (ms > slowest_ms) {
            slowest_ms = ms;
            slowest = base;
        }
        const char* label = shell::text_lang_label(doc->lang());
        ++langs[*label ? label : "Plain"];
        // CM_TEXT_DAT_LIST=<language label>: each text read as that language, with its start.
        if (list && std::string(*label ? label : "Plain") == list) {
            std::string head = doc->text().substr(0, 100);
            for (char& c : head)
                if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            std::printf("    base %u, %zu chars: %s\n", base, doc->total_chars(), head.c_str());
        }
        if (doc->truncated()) ++truncated;
        if (doc->too_large_to_highlight()) ++too_large;
        uint32_t end = 0;
        for (const shell::TextToken& t : doc->tokens()) {
            if (t.start < end || t.length == 0 || t.start + t.length > doc->text().size()) {
                ++bad_tokens;
                break;
            }
            end = t.start + t.length;
        }
        // Rows cover the text in order (unwrapped: one or more per line).
        uint32_t at = 0;
        for (const shell::TextRowSpan& r : rows.rows) {
            if (r.start < at || r.end < r.start || r.end > doc->text().size()) {
                ++bad_rows;
                break;
            }
            at = r.end;
        }
    }
    std::printf("    %zu texts:", bases.size());
    for (const auto& [lang, n] : langs) std::printf(" %s %zu,", lang.c_str(), n);
    std::printf(" unread %zu, cut at the show limit %zu, too large to colour %zu\n", unread, truncated, too_large);
    std::printf("    slowest document: base %u, %lld ms\n", slowest, slowest_ms);
    CHECK_EQ(bad_tokens, size_t(0));
    CHECK_EQ(bad_rows, size_t(0));
    CHECK_EQ(unread, size_t(0));
}

// Every text pack: the listing has a heading per record and one for the pack.
CM_TEST(shell_text_dat, every_text_pack_lists_each_record_under_a_heading) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    size_t packs = 0, records = 0, empty = 0;
    for (const char* fourcc : {"txtv", "txtV"}) {
        for (uint32_t base : db::query_base_ids("", fourcc, 0, false, false, 1 << 30)) {
            const std::vector<uint8_t> bytes = bytes_of_base(dat, base);
            // No dat path: the textIds stay unresolved (the string tables are not loaded here).
            const std::wstring s = castlemist::extract::textpack_listing(bytes, "");
            if (s.empty()) {
                ++empty;
                continue;
            }
            ++packs;
            const size_t headings = static_cast<size_t>(std::count(s.begin(), s.end(), castlemist::extract::kListingHeading));
            CHECK(headings >= 1);
            records += headings - 1;
            auto doc = shell::TextDocument::build(std::wstring_view(s));
            const shell::TextLayout rows = shell::text_layout(*doc, 0);
            size_t heading_rows = 0;
            for (const shell::TextRowSpan& r : rows.rows) heading_rows += r.heading ? 1 : 0;
            CHECK_EQ(heading_rows, headings);
        }
    }
    std::printf("    %zu text packs, %zu records listed, %zu that did not list\n", packs, records, empty);
    CHECK(packs > 0);
    CHECK_EQ(empty, size_t(0));
}
