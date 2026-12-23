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
#include "castlemist/ui/shell_text_search.h"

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
        {"actionscript", Lang::ActionScript}, {"css", Lang::Css}, {"documentation", Lang::Documentation},
        {"html", Lang::Html}, {"javascript", Lang::JavaScript}, {"json", Lang::Json},
        {"license", Lang::License}, {"php", Lang::Php}, {"plain", Lang::Text}, {"xml", Lang::Xml},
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

// Files of each of the ten kinds, the largest first: the viewer names the kind, code is
// coloured, prose hardly, and the rows a view in the middle asks for are made at once.
CM_TEST(shell_text_dat, files_of_every_kind_are_coloured_for_what_they_are) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    using castlemist::core::TextKind;
    using Clock = std::chrono::steady_clock;
    const auto ms_since = [](Clock::time_point t0) {
        return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    };
    struct File {
        uint32_t base;
        std::vector<uint8_t> bytes;
    };
    std::map<TextKind, std::vector<File>> files;
    for (uint32_t base : db::query_base_ids("text", "", 0, false, false, 1 << 30)) {
        std::vector<uint8_t> bytes = bytes_of_base(dat, base);
        const TextKind kind = castlemist::core::classify_text(bytes);
        files[kind].push_back({base, std::move(bytes)});
    }
    CHECK_EQ(files.size(), static_cast<size_t>(TextKind::Count));   // the archive has all ten
    constexpr size_t kSample = 12;
    size_t largest = 0;
    double largest_ms = 0;
    uint32_t largest_base = 0;
    for (auto& [kind, list] : files) {
        std::sort(list.begin(), list.end(), [](const File& a, const File& b) { return a.bytes.size() > b.bytes.size(); });
        const bool prose = kind == TextKind::Documentation || kind == TextKind::License || kind == TextKind::Plain;
        std::printf("    %s, %zu files:", castlemist::core::kTextKinds[static_cast<int>(kind)], list.size());
        for (size_t i = 0; i < std::min(kSample, list.size()); ++i) {
            const File& f = list[i];
            const auto t0 = Clock::now();
            const auto doc = shell::text_document_from_bytes(f.bytes);
            const double built = ms_since(t0);
            const shell::TextLayout rows = shell::text_layout(*doc, 0);
            if (f.bytes.size() > largest) {
                largest = f.bytes.size();
                largest_ms = built;
                largest_base = f.base;
            }
            CHECK(doc->lang() == shell::text_language(kind));
            CHECK_FALSE(doc->too_large_to_highlight());
            size_t coloured = 0, linked = 0;
            for (const shell::TextToken& t : doc->tokens()) {
                if (t.tone != shell::TextTone::Punct) coloured += t.length;
                if (t.tone == shell::TextTone::Link) linked += t.length;
            }
            const double share = 100.0 * static_cast<double>(coloured) / static_cast<double>(std::max<size_t>(doc->text().size(), 1));
            std::printf(" %u (%.0f%%)", f.base, share);
            if (kind == TextKind::Plain) CHECK_EQ(coloured, linked);
            else CHECK(coloured > 0);
            if (!prose) CHECK(share > 5);
            if (kind == TextKind::License) CHECK(share < 15);
            if (kind == TextKind::Documentation) CHECK(share < 40);
            // 60 rows of 200 columns from the middle, as a scroll there draws them.
            const auto t1 = Clock::now();
            const size_t middle = rows.rows.size() / 2;
            for (size_t r = middle; r < std::min(middle + 60, rows.rows.size()); ++r) shell::text_row(*doc, rows, r, true, 640, 840);
            CHECK(ms_since(t1) < 50);
        }
        std::printf("\n");
    }
    std::printf("    largest text: base %u, %zu bytes, built and coloured in %.0f ms\n", largest_base, largest, largest_ms);
    CHECK(largest_ms < 2000);
}

// The search on the largest text and on the one with the longest line: the count agrees
// with a plain scan, and the time is printed.
CM_TEST(shell_text_dat, the_largest_texts_search_fast) {
    Gw2Dat& dat = shared_dat();
    TestIndex index(dat);
    std::shared_ptr<const shell::TextDocument> largest, longest;
    uint32_t largest_base = 0, longest_base = 0, longest_line = 0;
    for (uint32_t base : db::query_base_ids("text", "", 0, false, false, 1 << 30)) {
        shell::TextOptions o;
        o.highlight_limit = 0;   // no colours: only the text matters here
        const auto doc = shell::text_document_from_bytes(bytes_of_base(dat, base), o);
        if (!largest || doc->text().size() > largest->text().size()) {
            largest = doc;
            largest_base = base;
        }
        for (size_t i = 0; i < doc->line_count(); ++i) {
            if (doc->line_end(i) - doc->line_start(i) <= longest_line) continue;
            longest_line = doc->line_end(i) - doc->line_start(i);
            longest = doc;
            longest_base = base;
        }
    }
    CHECK(largest && longest);
    if (!largest || !longest) return;
    const auto look = [](const char* what, uint32_t base, const shell::TextDocument& doc) {
        std::printf("    %s: base %u, %zu bytes, %zu lines\n", what, base, doc.text().size(), doc.line_count());
        shell::TextSearchOptions o;
        o.limit = size_t(1) << 30;
        o.match_case = true;
        for (const char* needle : {"e", "return", "a text that is not there"}) {
            size_t plain = 0;
            const std::string_view n(needle);
            for (size_t at = 0; (at = doc.text().find(n, at)) != std::string::npos; at += n.size()) ++plain;
            const shell::TextSearchResult exact = shell::text_search(doc.text(), n, o);
            const shell::TextSearchResult any = shell::text_search(doc.text(), n);
            std::printf("      \"%s\": %zu matches in %.1f ms; either case, as the bar: %zu%s in %.1f ms\n", needle,
                        exact.matches.size(), exact.ms, any.matches.size(), any.more ? " (first)" : "", any.ms);
            CHECK_EQ(exact.matches.size(), plain);
        }
    };
    look("largest text", largest_base, *largest);
    look("longest line", longest_base, *longest);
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
