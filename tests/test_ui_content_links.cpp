/// @file
/// @brief Tests for the info panel's "Game content" section (detail/content_links.h):
///        what a file is used by, with names and chat links, from gathered data.

#include "test_framework.h"

#include "detail/content_folders.h"
#include "detail/content_links.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <unordered_map>
#include <string>

using namespace castlemist::ui;
namespace cmap = castlemist::cmap;

namespace {

bool has(const std::wstring& text, const wchar_t* part) { return text.find(part) != std::wstring::npos; }

} // namespace

CM_TEST(content_links, lists_each_user_with_its_name_and_chat_link) {
    std::map<uint64_t, std::string> names{{content_name_key(cmap::CONTENT_TYPE_SKIN, 6506), "Astralaria"},
                                          {content_name_key(cmap::CONTENT_TYPE_ITEM, 76158), "Astralaria"}};
    NameLookup lookup = [&](uint32_t type, uint32_t id) -> const std::string* {
        auto it = names.find(content_name_key(type, id));
        return it == names.end() ? nullptr : &it->second;
    };
    std::vector<LinkedObject> users{{{cmap::CONTENT_TYPE_SKIN, 6506}, {{cmap::CONTENT_TYPE_ITEM, 76158}}}};
    std::wstring t = format_content_links(users, users.size(), lookup);
    CHECK(has(t, L"Skin 6506"));
    CHECK(has(t, L"Astralaria"));
    CHECK(has(t, L"[&CmoZAAA=]"));
    CHECK(has(t, L"Item 76158"));
    CHECK(has(t, L"[&AgF+KQEA]"));
}

CM_TEST(content_links, a_name_not_yet_fetched_says_so_and_an_unknown_one_is_blank) {
    std::string none;
    NameLookup lookup = [&](uint32_t, uint32_t id) -> const std::string* { return id == 1 ? &none : nullptr; };
    std::vector<LinkedObject> users{{{cmap::CONTENT_TYPE_ITEM, 1}, {}}, {{cmap::CONTENT_TYPE_ITEM, 2}, {}}};
    std::wstring t = format_content_links(users, users.size(), lookup);
    CHECK(has(t, L"Item 2  (looking up name"));
    CHECK_FALSE(has(t, L"Item 1  (looking up name"));
}

CM_TEST(content_links, types_without_an_api_id_show_their_number_and_no_link) {
    NameLookup lookup = [](uint32_t, uint32_t) -> const std::string* { return nullptr; };
    std::vector<LinkedObject> users{{{147, 70}, {}}};
    std::wstring t = format_content_links(users, users.size(), lookup);
    CHECK(has(t, L"Color Palette #70"));
    CHECK_FALSE(has(t, L"[&"));
    CHECK_FALSE(has(t, L"looking up"));
}

CM_TEST(content_links, says_how_many_more_there_are_past_the_shown_ones) {
    NameLookup lookup = [](uint32_t, uint32_t) -> const std::string* { return nullptr; };
    std::vector<LinkedObject> users{{{147, 1}, {}}};
    std::wstring t = format_content_links(users, 500, lookup);
    CHECK(has(t, L"500"));
    CHECK(has(t, L"499 more"));
}

CM_TEST(content_links, nothing_uses_it) {
    NameLookup lookup = [](uint32_t, uint32_t) -> const std::string* { return nullptr; };
    std::wstring t = format_content_links({}, 0, lookup);
    CHECK(has(t, L"No content object"));
    CHECK_FALSE(has(t, L"Content folder"));
}

// The section must not deny a user the Name column shows the folder of.
CM_TEST(content_links, a_known_folder_is_shown_and_never_denied) {
    NameLookup lookup = [](uint32_t, uint32_t) -> const std::string* { return nullptr; };
    std::wstring t = format_content_links({}, 0, lookup, true, L"Gw2.Common.Effect.MTX");
    CHECK(has(t, L"Content folder: Gw2.Common.Effect.MTX"));
    CHECK_FALSE(has(t, L"No content object"));
    CHECK(has(t, L"does not say which object"));
    // Used, by something whose folder has no known name.
    t = format_content_links({}, 0, lookup, true);
    CHECK_FALSE(has(t, L"No content object"));
    CHECK_FALSE(has(t, L"Content folder"));
    // With its users listed, the folder is one more line.
    t = format_content_links({{{147, 70}, {}}}, 1, lookup, true, L"Gw2.Common.Effect.MTX");
    CHECK(has(t, L"Content folder: Gw2.Common.Effect.MTX"));
    CHECK(has(t, L"Color Palette #70"));
}

// ---- content folders (detail/content_folders.h) -----------------------------------------------

namespace {

// Files 1-6 are used by an object of these folders; 7 by one of an unknown folder; 8 by none.
const CodeNames kTestCodeNames{{1, "armor.aaaaa"}, {2, "mtxef.aaaaa"}, {3, "mtxsk.aaaaa"}, {4, "commn.aaaaa"},
                               {5, "style.aaaaa"}, {6, "world.aaaaa"}, {7, "nobdy.aaaaa"}};

std::optional<ContentFolders::NamesByCode> test_folder_names() {
    return ContentFolders::NamesByCode{{"armor", "Gw2.Common.Skin.Armor"}, {"mtxef", "Gw2.Common.Effect.MTX"},
                                       {"mtxsk", "Gw2.Common.Skin.MTX"},   {"commn", "Gw2.Common"},
                                       {"style", "Gw2.Common.Item.MTX.Style"}, {"world", "Gw2.World.Halloween"}};
}

} // namespace

CM_TEST(content_folders, content_folder_of_gives_the_first_named_folder_and_its_label) {
    ContentFolders f;
    CHECK(f.of({1}, kTestCodeNames) == nullptr);           // nothing read yet
    f.refresh("A", 0, test_folder_names);
    const auto label = [&](std::vector<uint32_t> ids) {
        const auto* n = f.of(ids, kTestCodeNames);
        return n ? n->label : std::wstring();
    };
    CHECK(label({1}) == L"Armor");                         // the last part
    CHECK(label({2}) == L"Effect.MTX");                    // two folders end in MTX: the part above too
    CHECK(label({3}) == L"Skin.MTX");
    CHECK(label({5}) == L"MTX.Style");                     // a plain word, though only one folder has it
    CHECK(label({6}) == L"Halloween");
    CHECK(label({4}) == L"Common");
    CHECK(f.of({1}, kTestCodeNames)->full == L"Gw2.Common.Skin.Armor");
    CHECK(label({8, 7, 1, 2}) == L"Armor");                // the first of the row's files that has one
    CHECK(f.of({7}, kTestCodeNames) == nullptr);           // a folder without a known name
    CHECK(f.of({8}, kTestCodeNames) == nullptr);           // no user
    CHECK(f.of({}, kTestCodeNames) == nullptr);
}

CM_TEST(content_folders, search_finds_only_rows_that_show_the_folder_and_never_the_prefix) {
    ContentFolders f;
    f.refresh("A", 0, test_folder_names);
    std::vector<MftBaseIdData> rows;
    for (uint32_t i = 1; i <= 8; ++i) {
        MftBaseIdData e{};
        e.base_id = 100 + i;
        e.file_id = {i};
        rows.push_back(e);
    }
    std::vector<uint32_t> asked;
    const auto search = [&](const wchar_t* text) {
        asked.clear();
        return rows_matching_name(rows, {}, &f, kTestCodeNames, name_query_key(text), [&](uint32_t base) {
            asked.push_back(base);
            return base != 103;                            // base 103 shows a better name
        });
    };
    using Ids = std::vector<uint32_t>;
    CHECK(search(L"Armor") == Ids({101}));
    CHECK(search(L"mtx") == Ids({102, 105}));              // not 103, whose folder matches too
    CHECK(asked == Ids({102, 103, 105}));                  // only the rows whose folder matches are asked
    CHECK(search(L"skin.armor") == Ids({101}));
    CHECK(search(L"halloween") == Ids({106}));
    for (const wchar_t* prefix : {L"gw2", L"Gw2.Common", L"common", L"world", L"gw2.world", L"2.c", L"nothing"}) {
        CHECK(search(prefix).empty());
        CHECK(asked.empty());
    }
    // Two folders on one row: the one it shows (its first file's) counts, not the other.
    rows[0].file_id = {1, 2};
    CHECK(search(L"mtx") == Ids({102, 105}));
    CHECK(search(L"armor") == Ids({101}));
    // The highest file id given by the caller changes nothing.
    CHECK(rows_matching_name(rows, {}, &f, kTestCodeNames, L"halloween", [](uint32_t) { return true; }, 8) == Ids({106}));
    CHECK(rows_matching_name(rows, {}, nullptr, kTestCodeNames, L"armor", [](uint32_t) { return true; }).empty());
}

CM_TEST(content_folders, a_failed_read_is_tried_again_later_not_on_every_row) {
    ContentFolders f;
    int reads = 0;
    bool locked = true;
    const auto read = [&]() -> std::optional<ContentFolders::NamesByCode> {
        ++reads;
        return locked ? std::nullopt : test_folder_names();
    };
    const uint64_t t = 1000;
    f.refresh("A", t, read);
    for (int row = 0; row < 100; ++row) f.refresh("A", t + ContentFolders::kRetryMs - 1, read);
    CHECK_EQ(reads, 1);
    CHECK(f.of({1}, kTestCodeNames) == nullptr);
    f.refresh("A", t + ContentFolders::kRetryMs, read);    // still locked: the wait starts again
    f.refresh("A", t + ContentFolders::kRetryMs + 1, read);
    CHECK_EQ(reads, 2);
    locked = false;
    f.refresh("A", t + 2 * ContentFolders::kRetryMs, read);
    CHECK_EQ(reads, 3);
    CHECK(f.of({1}, kTestCodeNames) != nullptr);
    f.refresh("A", t + 100 * ContentFolders::kRetryMs, read);  // read once it worked, and kept
    CHECK_EQ(reads, 3);
    // Another archive: read at once, its names replace the old ones.
    f.refresh("B", t, [&]() -> std::optional<ContentFolders::NamesByCode> { ++reads; return ContentFolders::NamesByCode{}; });
    CHECK_EQ(reads, 4);
    CHECK(f.of({1}, kTestCodeNames) == nullptr);
    f.refresh("B", t + 100 * ContentFolders::kRetryMs, read);  // read, with no names: not a failure
    CHECK_EQ(reads, 4);
}

CM_TEST(content_links, text_with_any_non_digit_is_a_name_query) {
    CHECK(is_name_query(L"astralaria"));
    CHECK(is_name_query(L"10 Slot"));
    CHECK_FALSE(is_name_query(L"477426"));
    CHECK_FALSE(is_name_query(L"  4774 "));
    CHECK_FALSE(is_name_query(L""));
    CHECK_FALSE(is_name_query(L"   "));
}

CM_TEST(content_links, name_match_ignores_case_and_finds_substrings) {
    const std::wstring q = name_query_key(L"  ASTRAL ");
    CHECK(name_matches("Astralaria", q));
    CHECK(name_matches("The astral one", q));
    CHECK_FALSE(name_matches("Bolt", q));
    CHECK_FALSE(name_matches("", q));
    CHECK(name_matches("Piñata Smashing", name_query_key(L"PIÑATA")));
    // A plain key in a name with other letters, the other way round, and at the very end.
    CHECK(name_matches("PIÑATA Smashing", name_query_key(L"smash")));
    CHECK_FALSE(name_matches("Pinata Smashing", name_query_key(L"piñ")));
    CHECK(name_matches("Bolt [Z]@", name_query_key(L"[z]@")));
    CHECK_FALSE(name_matches("Bol", name_query_key(L"bolt")));
    CHECK_FALSE(name_matches("Bolt", L""));
}

// ---- R10: the name cache file: a torn last record is cut off, never completed ----------------

namespace {

std::filesystem::path names_scratch(const char* test) {
    const std::filesystem::path d = std::filesystem::temp_directory_path() / (std::string("cm_test_names_") + test);
    std::filesystem::remove_all(d);
    std::filesystem::create_directories(d);
    return d / "content_names.tsv";
}

void write_bytes(const std::filesystem::path& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary);
    f << s;
}

std::string read_bytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

} // namespace

// A crash left "123<TAB>456<TAB>Par" (no newline). Startup skips it; the next append cuts it off
// instead of ending it, so the following startup does not show the truncated name "Par".
CM_TEST(content_names, crash_tail_is_cut_before_append_and_never_loaded) {
    const std::filesystem::path f = names_scratch("crash_tail");
    write_bytes(f, "1\t2\tAlpha\n123\t456\tPar");
    std::unordered_map<uint64_t, std::string> first;
    CHECK(load_name_cache(f.wstring(), first));
    CHECK_EQ(first.size(), size_t{1});
    CHECK(first.count(content_name_key(123, 456)) == 0);

    std::string err;
    CHECK(append_name_cache(f.wstring(), "7\t8\tBeta\n", &err));
    CHECK_EQ(read_bytes(f), std::string("1\t2\tAlpha\n7\t8\tBeta\n"));

    std::unordered_map<uint64_t, std::string> second;
    CHECK(load_name_cache(f.wstring(), second));
    CHECK_EQ(second.size(), size_t{2});
    CHECK(second.count(content_name_key(123, 456)) == 0);   // never "Par"
    CHECK_EQ(second[content_name_key(7, 8)], std::string("Beta"));
}

// The web API answers "((1203710))" for a name it does not have. Kept, it stands for "no name".
CM_TEST(content_names, a_number_in_brackets_is_no_name) {
    const std::filesystem::path f = names_scratch("missing");
    write_bytes(f, "1\t2\t((1203710))\n1\t3\tAlpha ((2))\n");
    std::unordered_map<uint64_t, std::string> names;
    CHECK(load_name_cache(f.wstring(), names));
    CHECK(names.count(content_name_key(1, 2)) == 1 && names[content_name_key(1, 2)].empty());
    CHECK_EQ(names[content_name_key(1, 3)], std::string("Alpha ((2))"));
}

// A file that is nothing but a torn line, one whose torn tail is longer than one read block, a
// whole file, and a missing file.
CM_TEST(content_names, append_handles_edge_tails) {
    const std::filesystem::path f = names_scratch("edges");
    write_bytes(f, "123\t456\tPa");
    CHECK(append_name_cache(f.wstring(), "1\t1\tOne\n"));
    CHECK_EQ(read_bytes(f), std::string("1\t1\tOne\n"));

    write_bytes(f, "1\t1\tOne\n9\t9\t" + std::string(10000, 'x'));
    CHECK(append_name_cache(f.wstring(), "2\t2\tTwo\n"));
    CHECK_EQ(read_bytes(f), std::string("1\t1\tOne\n2\t2\tTwo\n"));

    CHECK(append_name_cache(f.wstring(), "3\t3\tThree\n"));   // whole: nothing cut
    CHECK_EQ(read_bytes(f), std::string("1\t1\tOne\n2\t2\tTwo\n3\t3\tThree\n"));

    std::filesystem::remove(f);
    std::unordered_map<uint64_t, std::string> none;
    CHECK_FALSE(load_name_cache(f.wstring(), none));
    CHECK(append_name_cache(f.wstring(), "4\t4\tFour\n"));   // created
    CHECK_EQ(read_bytes(f), std::string("4\t4\tFour\n"));
}
