/// @file
/// @brief The pages of an in-game book (castlemist/ui/book_pages.h): what goes on which page, and the
///        ink on the paper. With Windows' own font: the game's is in the archive.

#include "test_framework.h"

#include "castlemist/ui/book_pages.h"

#include <algorithm>
#include <string>

namespace {
using namespace castlemist;
using namespace castlemist::ui;

const BookPress& press() {
    static const BookPress p({});
    return p;
}
std::shared_ptr<const BookPages> lay(const std::string& text) { return press().lay(book::read_book_text(text)); }

/// The rows and columns with ink: left, top, right, bottom. Empty: all 0.
struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};
Box ink_box(const ripper::ImageRgba& i) {
    Box b{i.w, i.h, 0, 0};
    for (int y = 0; y < i.h; ++y)
        for (int x = 0; x < i.w; ++x)
            if (i.px[(static_cast<size_t>(y) * static_cast<size_t>(i.w) + static_cast<size_t>(x)) * 4 + 3] > 40)
                b = {std::min(b.x0, x), std::min(b.y0, y), std::max(b.x1, x + 1), std::max(b.y1, y + 1)};
    return b.x1 ? b : Box{};
}

} // namespace

CM_TEST(book_pages, lines_go_to_the_next_page_when_they_do_not_fit) {
    const std::vector<BookLine> lines = {{0, 20}, {0, 20}, {20, 20}, {0, 50}, {20, 20}, {0, 200}, {0, 20}};
    const auto at = place_book_lines(lines, 100);
    using P = std::pair<size_t, float>;
    CHECK(at == (std::vector<P>{{0, 0}, {0, 20}, {0, 60}, {1, 0}, {1, 70}, {2, 0}, {3, 0}}));
    CHECK(place_book_lines({}, 100).empty());
}

CM_TEST(book_pages, a_long_text_has_pages_and_loses_nothing) {
    std::string text;
    for (int i = 0; i < 60; ++i) text += "Line " + std::to_string(i) + " of this book.\n\n";
    const auto pages = lay(text);
    // A line and an empty one, 20 each: 12 on a page of 498, 13 when the last needs no room below.
    CHECK_EQ(pages->count(), size_t(5));
    std::string all;
    for (size_t p = 0; p < pages->count(); ++p) all += pages->words(p) + "\n";
    size_t from = 0;
    for (int i = 0; i < 60; ++i) {
        const size_t found = all.find("Line " + std::to_string(i) + " of", from);
        CHECK(found != std::string::npos);
        if (found != std::string::npos) from = found;
    }
    CHECK(pages->words(99).empty());
}

CM_TEST(book_pages, an_empty_book_has_one_page) {
    const auto pages = lay("");
    CHECK_EQ(pages->count(), size_t(1));
    CHECK_EQ(ink_box(press().draw(*pages, 0, 1)).x1, 0);
}

CM_TEST(book_pages, the_ink_stays_in_the_margins) {
    std::string text;
    for (int i = 0; i < 300; ++i) text += "several words ";
    const auto pages = lay(text);
    for (const float scale : {1.0f, 1.5f, 2.0f}) {
        const auto image = press().draw(*pages, 0, scale);
        CHECK_EQ(image.w, static_cast<int>(kPaperWidth * scale));
        CHECK_EQ(image.h, static_cast<int>(kPaperHeight * scale));
        const Box b = ink_box(image);
        CHECK(b.x0 >= (kPageLeft - 2) * scale && b.x1 <= (kPageLeft + kPageWidth + 2) * scale);
        CHECK(b.y0 >= (kPageTop - 1) * scale && b.y1 <= (kPageTop + kPageHeight + 1) * scale);
        CHECK(b.y1 > (kPageTop + kPageHeight - 30) * scale);   // the page is full
    }
}

CM_TEST(book_pages, a_line_is_drawn_where_it_was_put) {
    // The third line alone: 2 x 20 further down than the first.
    const Box one = ink_box(press().draw(*lay("H"), 0, 1));
    const auto three = press().draw(*lay("H  \nH  \nH"), 0, 1);
    const Box all = ink_box(three);
    CHECK_EQ(all.y0, one.y0);
    CHECK_EQ(all.y1, one.y1 + 40);
}

CM_TEST(book_pages, looks_show) {
    const auto ink = [](const std::string& text) {
        size_t n = 0;
        const auto i = press().draw(*lay(text), 0, 2);
        for (size_t k = 3; k < i.px.size(); k += 4) n += i.px[k];
        return n;
    };
    CHECK(ink("**words**") > ink("words") * 11 / 10);
    CHECK(ink("~~words~~") > ink("words") * 11 / 10);
    CHECK(ink("# words") > ink("words") * 2);
    CHECK(ink("*words*") != ink("words"));
    CHECK(ink("a\n\n---\n\nb") > ink("a\n\nb"));
    // An item stands 40 to the right, its mark before it.
    const Box item = ink_box(press().draw(*lay("- H"), 0, 1)), plain = ink_box(press().draw(*lay("H"), 0, 1));
    CHECK(item.x0 > plain.x0 && item.x0 < plain.x0 + 40);
    CHECK_EQ(item.x1, plain.x1 + 40);
}

CM_TEST(book_pages, a_picture_has_room) {
    const auto pages = lay("Before\n\n![p](https://example.com/p.png)\n\nAfter");
    CHECK_EQ(pages->pictures(0).size(), size_t(1));
    const BookPicture p = pages->pictures(0).at(0);
    CHECK_EQ(p.url, std::string("https://example.com/p.png"));
    CHECK_EQ(p.y, kPageTop + 40);
    CHECK_EQ(p.w, kPageWidth);
    CHECK(pages->pictures(5).empty());
    CHECK(ink_box(press().draw(*pages, 0, 1)).y1 > p.y + p.h);
}
