/// @file
/// @brief The pages of an in-game book, made as the game's own book window makes them: one
///        column of 348 x 498 on a paper of 420 x 560, the game's font at 16, a line every 20
///        (docs/research/gw2-books.md). A book has no pages of its own; they come from the length
///        of its text.
///
/// Drawn with DirectWrite. The ink is black on nothing, so it can lie on the game's paper.
#pragma once

#include "castlemist/format/book_text.h"
#include "castlemist/ripper/atlas.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::ui {

/// The paper, and the text on it, in units of the game's window.
inline constexpr float kPaperWidth = 420, kPaperHeight = 560, kPageLeft = 36, kPageTop = 36, kPageWidth = 348, kPageHeight = 498;

/// Something that stays on one page: a line of text, a picture.
struct BookLine {
    float before = 0;   ///< the room above it; none at the top of a page
    float height = 0;
};
/// Where each line goes: its page, and how far down.
std::vector<std::pair<size_t, float>> place_book_lines(std::span<const BookLine> lines, float page_height);

/// A picture's place on the paper.
struct BookPicture {
    std::string url;
    float x = 0, y = 0, w = 0, h = 0;
};

/// A book in pages. Never changes once made.
class BookPages {
public:
    BookPages();
    ~BookPages();
    size_t count() const;   ///< 1 at least
    std::string words(size_t page) const;
    const std::vector<BookPicture>& pictures(size_t page) const;

private:
    friend class BookPress;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// One thread at a time.
class BookPress {
public:
    /// @p font: the game's font file. Without one that Windows can read, Segoe UI stands in.
    explicit BookPress(std::span<const uint8_t> font);
    ~BookPress();
    bool own_font() const;

    /// The pictures lie on the game's web server, not in the archive: each gets room for a frame.
    std::shared_ptr<const BookPages> lay(const std::vector<book::Block>& blocks) const;
    /// The ink of a page on the whole paper; @p scale: pixels for one unit.
    ripper::ImageRgba draw(const BookPages& pages, size_t page, float scale) const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

} // namespace castlemist::ui
