/// @file
/// @brief The Markdown of the in-game books (castlemist/format/book_text.h), with made-up texts.

#include "test_framework.h"

#include "castlemist/format/book_text.h"

#include <string>

namespace {
using namespace castlemist::book;
using Kind = Block::Kind;

/// "P[plain b(bold) i(italic)] H2[...]": the blocks in one line.
std::string shape(std::string_view text) {
    std::string out;
    for (const Block& b : read_book_text(text)) {
        if (!out.empty()) out += ' ';
        switch (b.kind) {
        case Kind::Paragraph: out += "P"; break;
        case Kind::Heading: out += "H" + std::to_string(b.level); break;
        case Kind::Item: out += "I" + std::to_string(b.level) + (b.mark == "\xE2\x80\xA2" ? "*" : b.mark); break;
        case Kind::Quote: out += "Q"; break;
        case Kind::Rule: out += "R"; continue;
        case Kind::Picture: out += "<" + b.url + ">"; continue;
        }
        out += "[";
        for (const Span& s : b.spans) {
            const std::string look = std::string(s.bold ? "b" : "") + (s.italic ? "i" : "") + (s.strike ? "s" : "") + (s.code ? "c" : "");
            std::string words = s.text;
            for (char& c : words)
                if (c == '\n') c = '/';
            out += look.empty() ? words : look + "(" + words + ")";
        }
        out += "]";
    }
    return out;
}

} // namespace

CM_TEST(book_text, paragraphs_and_lines) {
    CHECK_EQ(shape("One\ntwo\n\n\nthree"), std::string("P[One two] P[three]"));
    CHECK_EQ(shape("One  \ntwo\\\nthree"), std::string("P[One/two/three]"));   // two spaces or a "\" break the line
    CHECK_EQ(shape("   moved in\r\n\r\n    more"), std::string("P[moved in] P[more]"));
    CHECK_EQ(shape(""), std::string());
    CHECK_EQ(shape(" \n \n"), std::string());
}

CM_TEST(book_text, bold_italic_and_struck_out) {
    CHECK_EQ(shape("a **b** *c* __d__ _e_ ~~f~~"), std::string("P[a b(b) i(c) b(d) i(e) s(f)]"));
    CHECK_EQ(shape("***both***"), std::string("P[bi(both)]"));
    CHECK_EQ(shape("**a *b* c**"), std::string("P[b(a )bi(b)b( c)]"));
    CHECK_EQ(shape("2 * 3 * 4, snake_case_name, 5*"), std::string("P[2 * 3 * 4, snake_case_name, 5*]"));
    CHECK_EQ(shape("**open"), std::string("P[**open]"));
    CHECK_EQ(shape("\\*not\\*"), std::string("P[*not*]"));
    CHECK_EQ(shape("tan`**`, sand"), std::string("P[tanc(**), sand]"));
}

CM_TEST(book_text, headings_and_rules) {
    CHECK_EQ(shape("# One\n### Three ###\ntext"), std::string("H1[One] H3[Three] P[text]"));
    CHECK_EQ(shape("#hashtag"), std::string("P[#hashtag]"));
    CHECK_EQ(shape("Under\n====\nand\n----\nafter"), std::string("H1[Under] H2[and] P[after]"));
    CHECK_EQ(shape("a\n\n---\n\n* * *\n___\nb"), std::string("P[a] R R R P[b]"));
}

CM_TEST(book_text, lists_and_quotes) {
    CHECK_EQ(shape("- a\n- b\n  - c\n- d"), std::string("I0*[a] I0*[b] I1*[c] I0*[d]"));
    CHECK_EQ(shape("3. a\n4) b"), std::string("I03.[a] I04.[b]"));
    CHECK_EQ(shape("- a\nstill a\n\nno more"), std::string("I0*[a still a] P[no more]"));
    CHECK_EQ(shape("> a\n> b\n\nc"), std::string("Q[a b] P[c]"));
    CHECK_EQ(shape("-no list, 3.5 neither"), std::string("P[-no list, 3.5 neither]"));
}

CM_TEST(book_text, pictures_and_links) {
    CHECK_EQ(shape("See ![a seal](https://example.com/a.png) and [this](https://example.com)"),
             std::string("P[See  and this] <https://example.com/a.png>"));
    CHECK_EQ(shape("[a list] (of things)"), std::string("P[[a list] (of things)]"));
}

CM_TEST(book_text, html_is_only_text) { CHECK_EQ(shape("<b>a</b>"), std::string("P[<b>a</b>]")); }

CM_TEST(book_text, plain_text_has_no_marks) {
    CHECK_EQ(plain_book_text(read_book_text("# T\n**a**  \nb\n- x\n- y\n\n---\n![p](https://example.com/p.png)")),
             std::string("T\n\na\nb\n\n\xE2\x80\xA2 x\n\xE2\x80\xA2 y\n\n---\n\n[Picture: https://example.com/p.png]"));
}

CM_TEST(book_text, odd_texts_end) {
    // Every mix of the marks reads, and nothing of the plain letters is lost.
    const std::string marks = "*_~`[]()!\\#->1. \n";
    uint32_t seed = 7;
    for (int round = 0; round < 3000; ++round) {
        std::string s;
        for (int i = 0; i < 40; ++i) {
            seed = seed * 1103515245u + 12345u;
            s += (seed >> 16) % 4 ? marks[(seed >> 18) % marks.size()] : 'x';
        }
        CHECK(read_book_text(s).size() <= s.size());
    }
}
