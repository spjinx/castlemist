/// @file
/// @brief The text of an in-game book, taken apart. The game writes its books in Markdown and
///        its book window turns that into a page (docs/research/gw2-books.md).
///
/// Follows the rules of the game's own reader (Remarkable, with its standard settings) for what
/// the books use: headings, bold, italic, struck out, lists, quotes, lines and pictures. HTML is
/// plain text there, so it is here. Code blocks and tables are not read: no book has one.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::book {

struct Span {
    std::string text;   ///< "\n" is a line break the text asks for
    bool bold = false, italic = false, strike = false, code = false;
    bool operator==(const Span&) const = default;
};

struct Block {
    enum class Kind : uint8_t { Paragraph, Heading, Item, Quote, Rule, Picture };
    Kind kind = Kind::Paragraph;
    int level = 0;             ///< Heading: 1 to 6. Item: how deep, from 0
    std::string mark;          ///< Item: "•" or "3."
    std::vector<Span> spans;
    std::string url;           ///< Picture: where it lies on the web
    std::string words() const; ///< the spans without their looks
    bool operator==(const Block&) const = default;
};

std::vector<Block> read_book_text(std::string_view text);

/// The text to copy: without the marks, an empty line between paragraphs.
std::string plain_book_text(const std::vector<Block>& blocks);

} // namespace castlemist::book
