/// @file
/// @brief Tests for the info panel's "Game content" section (detail/content_links.h):
///        what a file is used by, with names and chat links, from gathered data.

#include "test_framework.h"

#include "detail/content_links.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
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
    CHECK(has(t, L"Type 147 #70"));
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
