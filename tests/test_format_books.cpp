/// @file
/// @brief The in-game books out of the content packs (castlemist/format/books.h), on made-up packs
///        and texts.

#include "book_fixture.h"
#include "test_framework.h"

#include <algorithm>

namespace {
using namespace castlemist;
using namespace castlemist::book;

const Books& books() {
    static const Books got = test::BookContent().load();
    return got;
}
size_t at(uint32_t id) {
    return static_cast<size_t>(std::ranges::find(books().list, id, &Book::id) - books().list.begin());
}
std::vector<BookText> texts() { return read_books(books().list, test::BookContent::texts()); }

} // namespace

CM_TEST(books, are_listed_by_number) {
    CHECK(books().error.empty());
    std::vector<uint32_t> ids;
    for (const Book& b : books().list) ids.push_back(b.id);
    CHECK(ids == (std::vector<uint32_t>{3, 4, 5, 7, 9}));
    const Book& snow = books().list[at(7)];
    CHECK_EQ(snow.title_text, 1u);
    CHECK_EQ(snow.body_text, 2u);
    CHECK_EQ(snow.place.pack_file_id, uint32_t(cschema::CONTENT_ROOT_FILE_ID));
    CHECK_EQ(books().list[at(4)].place.offset, 512u);
    CHECK(books().list[at(3)].part_texts == (std::vector<uint32_t>{4, 9, 5}));
}

CM_TEST(books, the_achievement_with_the_lowest_number_counts_a_book) {
    CHECK_EQ(books().list[at(7)].achievement, 90u);
    CHECK_EQ(books().list[at(7)].achievement_text, 7u);
    CHECK_EQ(books().list[at(4)].achievement, 0u);
}

CM_TEST(books, texts_keep_their_lines_and_marks) {
    const auto t = texts();
    CHECK_EQ(t[at(7)].title, std::string("Snow"));
    CHECK_EQ(t[at(7)].text, std::string("The first snow fell.  \nWe *ran*.\n\n**Then** it stopped."));
    CHECK_EQ(t[at(7)].achievement, std::string("Reader"));
    CHECK_EQ(t[at(4)].text, std::string("Look:\n\n![alt](https://example.com/a.png)\n\nGone."));
}

CM_TEST(books, a_text_in_parts_is_one_text_and_says_what_is_locked) {
    const BookText t = texts()[at(3)];
    CHECK_EQ(t.text, std::string("Part one.\n\nPart three."));
    CHECK_EQ(t.text_locked, 9u);
    CHECK(t.readable());
    CHECK_EQ(no_text_reason(t), std::string());
}

CM_TEST(books, locked_and_empty_ones_say_so) {
    const auto t = texts();
    CHECK_FALSE(t[at(5)].readable());
    CHECK_EQ(shown_title(t[at(5)]), std::string("Locked (text 9)"));
    CHECK_EQ(no_text_reason(t[at(5)]), std::string("Locked (text 9)"));
    CHECK_EQ(shown_title(t[at(9)]), std::string("No title"));
    CHECK_EQ(no_text_reason(t[at(9)]), std::string("This book has no text in the game files."));
}

CM_TEST(books, with_title_and_text_swapped_are_put_right) {
    cmap::TextSource s;
    s.manifest.per_file = 16;
    s.manifest.languages = {{70}};
    s.read = [](uint32_t) {
        const std::vector<std::wstring> all = {L"", std::wstring(400, L'x') + L"\n\nThe end.", L"The Scream", L"One line.\nTwo lines."};
        std::vector<uint8_t> b{'s', 't', 'r', 's'};
        for (const std::wstring& t : all) {
            const size_t len = 6 + t.size() * 2;
            for (const size_t v : {len & 255, len >> 8, size_t{0}, size_t{0}, size_t{16}, size_t{0}}) b.push_back(static_cast<uint8_t>(v));
            for (const wchar_t c : t) b.push_back(static_cast<uint8_t>(c)), b.push_back(0);
        }
        return b;
    };
    const auto got = read_books({{.id = 1, .title_text = 1, .body_text = 2}, {.id = 2, .title_text = 1, .body_text = 3}, {.id = 3, .title_text = 2, .body_text = 1}}, s);
    CHECK_EQ(got[0].title, std::string("The Scream"));
    CHECK(got[0].text.ends_with("The end."));
    CHECK_EQ(shown_title(got[1]), std::string("No title"));   // two lines are no title
    CHECK_EQ(got[2].title, std::string("The Scream"));
}

CM_TEST(books, find_the_item_of_the_same_name) {
    auto t = texts();
    find_book_items(books(), t, test::BookContent::texts());
    CHECK_EQ(t[at(7)].item, 60u);   // the same text
    CHECK_EQ(t[at(4)].item, 61u);   // the same words, the lowest number; the quotes do not count
    CHECK_EQ(t[at(3)].item, 0u);
    CHECK_EQ(t[at(9)].item, 0u);
}

CM_TEST(books, say_why_there_are_none) {
    CHECK_EQ(load_books([](uint32_t) { return std::vector<uint8_t>(); }).error, std::string("This archive has no content database."));
    CHECK_EQ(load_books([](uint32_t) { return std::vector<uint8_t>(64, 7); }).error, std::string("The first content pack did not read."));
    CHECK(load_books([](uint32_t) { return std::vector<uint8_t>(); }, {}, [] { return true; }).stopped);
    CHECK(read_books(books().list, test::BookContent::texts(), [] { return true; }).empty());
}

CM_TEST(books, a_cut_pack_reads_without_harm) {
    const test::BookContent content;
    for (size_t n = 0; n < content.root.size(); n += 61) {
        const Books got = load_books([&](uint32_t id) {
            return id == cschema::CONTENT_ROOT_FILE_ID ? std::vector<uint8_t>(content.root.begin(), content.root.begin() + static_cast<std::ptrdiff_t>(n))
                                                       : content.read(id);
        });
        CHECK(got.list.size() <= books().list.size());
    }
}
