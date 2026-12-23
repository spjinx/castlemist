/// @file
/// @brief The text viewer's document, rows and selection (castlemist/ui/shell_text.h).
///        The languages are in shell_text_highlight.cpp.

#include "castlemist/ui/shell_text.h"

#include <algorithm>
#include <cstring>

namespace castlemist::ui::shell {
namespace {

constexpr char32_t kReplacement = 0xFFFD;
constexpr int kTabStop = 4;

void put_utf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

/// One character of @p s at @p i (which moves past it). Bytes that are not UTF-8
/// (a stray continuation byte, an overlong form, a surrogate) read as U+FFFD, one
/// at a time, so any byte string comes through as valid text.
char32_t next_utf8(std::string_view s, size_t& i) {
    const auto b = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    const unsigned char c = b(i);
    if (c < 0x80) {
        ++i;
        return c;
    }
    int more = 0;
    char32_t cp = 0, low = 0;
    if (c >= 0xC2 && c <= 0xDF) {
        more = 1;
        cp = c & 0x1F;
        low = 0x80;
    } else if (c >= 0xE0 && c <= 0xEF) {
        more = 2;
        cp = c & 0x0F;
        low = 0x800;
    } else if (c >= 0xF0 && c <= 0xF4) {
        more = 3;
        cp = c & 0x07;
        low = 0x10000;
    } else {
        ++i;
        return kReplacement;
    }
    if (i + static_cast<size_t>(more) >= s.size()) {  // not enough bytes left for this form
        ++i;
        return kReplacement;
    }
    for (int k = 1; k <= more; ++k) {
        const unsigned char n = b(i + static_cast<size_t>(k));
        if ((n & 0xC0) != 0x80) {
            ++i;
            return kReplacement;
        }
        cp = (cp << 6) | (n & 0x3F);
    }
    if (cp < low || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        ++i;
        return kReplacement;
    }
    i += static_cast<size_t>(more) + 1;
    return cp;
}

/// Takes the characters of a text one by one and writes what the viewer shows:
/// '\r\n' and a lone '\r' as '\n', NUL as U+FFFD, nothing past the show limit.
struct Intake {
    std::string& out;
    size_t limit;
    size_t total = 0, shown = 0;
    bool cr = false;

    void take(char32_t cp) {
        if (cr) {
            cr = false;
            if (cp == U'\n') return;  // the '\n' of a '\r\n': already written
        }
        if (cp == U'\r') {
            cr = true;
            cp = U'\n';
        }
        if (cp == 0) cp = kReplacement;
        ++total;
        if (shown >= limit) return;
        ++shown;
        put_utf8(out, cp);
    }
};

bool is_word(char32_t cp) {
    return (cp >= U'0' && cp <= U'9') || (cp >= U'a' && cp <= U'z') || (cp >= U'A' && cp <= U'Z') || cp == U'_' ||
           cp == U'-' || cp >= 0x80;
}

/// Walks the characters of a row with the column each starts at.
struct RowWalk {
    std::string_view text;
    size_t i, end;
    int col = 0;
    RowWalk(const TextDocument& doc, const TextRowSpan& r) : text(doc.text()), i(r.start), end(r.end) {}
    bool done() const { return i >= end; }
    /// The next character: its offset, its columns (a tab's reach to the next stop).
    char32_t next(size_t& at, int& cols) {
        at = i;
        const char32_t cp = next_utf8(text, i);
        cols = cp == U'\t' ? kTabStop - col % kTabStop : text_char_cols(cp);
        col += cols;
        return cp;
    }
};

} // namespace

int text_char_cols(char32_t cp) {
    if (cp < 0x300) return 1;
    // Combining marks, zero-width spaces and joiners, variation selectors.
    if ((cp >= 0x300 && cp <= 0x36F) || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
        (cp >= 0x2060 && cp <= 0x2064) || (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0xFEFF ||
        (cp >= 0x1AB0 && cp <= 0x1AFF) || (cp >= 0x1DC0 && cp <= 0x1DFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
        (cp >= 0xE0100 && cp <= 0xE01EF))
        return 0;
    // East Asian wide and full-width (Unicode UAX #11, the ranges in use).
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0x303E) || (cp >= 0x3041 && cp <= 0x33FF) ||
        (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xA000 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) ||
        (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) ||
        (cp >= 0x1F900 && cp <= 0x1F9FF) || (cp >= 0x20000 && cp <= 0x3FFFD))
        return 2;
    return 1;
}

std::string text_count(size_t n) {
    std::string digits = std::to_string(n), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return out;
}

// ---------------------------------------------------------------- document --

std::shared_ptr<const TextDocument> TextDocument::build(std::string_view utf8, const TextOptions& options) {
    auto doc = std::make_shared<TextDocument>();
    doc->text_.reserve(std::min(utf8.size(), options.show_limit * 2));
    Intake in{doc->text_, options.show_limit};
    size_t i = 0;
    // A byte order mark is not text.
    if (utf8.size() >= 3 && std::memcmp(utf8.data(), "\xEF\xBB\xBF", 3) == 0) i = 3;
    while (i < utf8.size()) in.take(next_utf8(utf8, i));
    doc->total_chars_ = in.total;
    doc->shown_chars_ = in.shown;
    doc->finish(options, utf8);
    return doc;
}

std::shared_ptr<const TextDocument> TextDocument::build_pieces(const std::function<bool(std::wstring&)>& next,
                                                               const TextOptions& options) {
    auto doc = std::make_shared<TextDocument>();
    Intake in{doc->text_, options.show_limit};
    std::wstring piece;
    char32_t high = 0;   // a high surrogate waiting for its pair
    bool first = true;
    while (next(piece)) {
        for (const wchar_t wc : piece) {
            char32_t cp = static_cast<char16_t>(wc);
            if (first) {
                first = false;
                if (cp == 0xFEFF) continue;
            }
            if (high) {
                const bool low = cp >= 0xDC00 && cp <= 0xDFFF;
                in.take(low ? 0x10000 + ((high - 0xD800) << 10) + (cp - 0xDC00) : kReplacement);
                high = 0;
                if (low) continue;
            }
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                high = cp;
                continue;
            }
            if (cp >= 0xDC00 && cp <= 0xDFFF) cp = kReplacement;
            in.take(cp);
        }
    }
    if (high) in.take(kReplacement);
    doc->total_chars_ = in.total;
    doc->shown_chars_ = in.shown;
    doc->finish(options, doc->text_);
    return doc;
}

std::shared_ptr<const TextDocument> TextDocument::build(std::wstring_view utf16, const TextOptions& options) {
    auto doc = std::make_shared<TextDocument>();
    doc->text_.reserve(std::min(utf16.size() + utf16.size() / 8, options.show_limit * 2));
    Intake in{doc->text_, options.show_limit};
    size_t i = 0;
    if (!utf16.empty() && utf16[0] == 0xFEFF) i = 1;
    for (; i < utf16.size(); ++i) {
        char32_t cp = static_cast<char16_t>(utf16[i]);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < utf16.size()) {
            const char32_t lo = static_cast<char16_t>(utf16[i + 1]);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            } else {
                cp = kReplacement;
            }
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = kReplacement;
        }
        in.take(cp);
    }
    doc->total_chars_ = in.total;
    doc->shown_chars_ = in.shown;
    doc->finish(options, doc->text_);
    return doc;
}

TextLang text_language(core::TextKind kind) {
    switch (kind) {
        case core::TextKind::ActionScript: return TextLang::ActionScript;
        case core::TextKind::Css: return TextLang::Css;
        case core::TextKind::Documentation: return TextLang::Documentation;
        case core::TextKind::Html: return TextLang::Html;
        case core::TextKind::JavaScript: return TextLang::JavaScript;
        case core::TextKind::Json: return TextLang::Json;
        case core::TextKind::Php: return TextLang::Php;
        case core::TextKind::License: return TextLang::License;
        case core::TextKind::Xml: return TextLang::Xml;
        default: return TextLang::Text;
    }
}

void TextDocument::finish(const TextOptions& options, std::string_view source) {
    line_numbers_ = options.line_numbers;
    highlight_limit_ = options.highlight_limit;
    lines_.push_back(0);
    for (size_t i = 0; i < text_.size(); ++i)
        if (text_[i] == '\n') lines_.push_back(static_cast<uint32_t>(i + 1));
    lines_.push_back(static_cast<uint32_t>(text_.size() + 1));
    lang_ = options.lang;
    if (options.detect) {
        lang_ = text_language(core::classify_text(
            {reinterpret_cast<const uint8_t*>(source.data()), source.size()}));
    }
    too_large_ = lang_ != TextLang::Plain && shown_chars_ > highlight_limit_;
    if (lang_ != TextLang::Plain && !too_large_) tokens_ = text_highlight(text_, lang_);
}

std::shared_ptr<const TextDocument> TextDocument::with_lang(TextLang lang) const {
    auto doc = std::make_shared<TextDocument>(*this);
    doc->lang_ = lang;
    doc->tokens_.clear();
    doc->too_large_ = lang != TextLang::Plain && shown_chars_ > highlight_limit_;
    if (lang != TextLang::Plain && !doc->too_large_) doc->tokens_ = text_highlight(doc->text_, lang);
    return doc;
}

uint32_t TextDocument::line_end(size_t i) const { return lines_[i + 1] - 1; }

std::string TextDocument::note() const {
    if (!truncated()) return {};
    return "Showing the first " + text_count(shown_chars_) + " of " + text_count(total_chars_) + " characters";
}

std::string text_plain(const TextDocument& doc) {
    const std::string& t = doc.text();
    if (t.find(kTextHeadingMark) == std::string::npos) return t;
    std::string out;
    out.reserve(t.size());
    for (char c : t)
        if (c != kTextHeadingMark) out += c;
    return out;
}

// -------------------------------------------------------------------- rows --

TextLayout text_layout(const TextDocument& doc, int wrap_cols) {
    TextLayout out;
    out.wrap_cols = wrap_cols > 0 ? std::max(wrap_cols, 8) : 0;
    const int limit = out.wrap_cols > 0 ? out.wrap_cols : kTextMaxRowCols;
    const bool soft = out.wrap_cols > 0;
    const size_t max_chars = static_cast<size_t>(limit) * 4;
    const std::string_view text = doc.text();
    out.rows.reserve(doc.line_count() + doc.line_count() / 8 + 1);
    for (size_t li = 0; li < doc.line_count(); ++li) {
        TextRowSpan row;
        row.line = static_cast<uint32_t>(li);
        row.start = doc.line_start(li);
        const uint32_t end = doc.line_end(li);
        if (row.start < end && text[row.start] == kTextHeadingMark) {
            row.heading = true;
            ++row.start;
        }
        size_t i = row.start;
        int col = 0;
        size_t chars = 0;   // characters in the row: zero-width ones never move `col`
        size_t brk = 0;     // offset after the last space of this row, 0 = none
        int brk_col = 0;    // the column there
        while (i < end) {
            const size_t at = i;
            const char32_t cp = next_utf8(text, i);
            int w = cp == U'\t' ? kTabStop - col % kTabStop : text_char_cols(cp);
            // A row also ends at max_chars characters, so a run of combining marks or
            // zero-width joiners cannot hand one row's millions of characters to the
            // renderer. Looped: what is carried over may still not leave room.
            while ((col + w > limit || chars >= max_chars) && at > row.start) {
                // Break at the last space when it leaves the row at least half full.
                const bool at_space = soft && brk > row.start && brk_col * 2 >= limit;
                row.end = static_cast<uint32_t>(at_space ? brk : at);
                out.max_cols = std::max(out.max_cols, at_space ? brk_col : col);
                out.rows.push_back(row);
                row.start = row.end;
                row.first = false;
                row.heading = false;
                brk = 0;
                // The carried-over characters start the next row at column 0: their
                // tabs reach other stops there, so they are measured again.
                col = 0;
                chars = 0;
                for (size_t k = row.start; k < at;) {
                    const char32_t c = next_utf8(text, k);
                    col += c == U'\t' ? kTabStop - col % kTabStop : text_char_cols(c);
                    ++chars;
                    if (c == U' ') {
                        brk = k;
                        brk_col = col;
                    }
                }
                if (cp == U'\t') w = kTabStop - col % kTabStop;
            }
            col += w;
            ++chars;
            if (cp == U' ') {
                brk = i;
                brk_col = col;
            }
        }
        row.end = end;
        out.max_cols = std::max(out.max_cols, col);
        out.rows.push_back(row);
    }
    return out;
}

TextRowView text_row(const TextDocument& doc, const TextLayout& layout, size_t row, bool highlight, int col_from,
                     int col_to) {
    TextRowView out;
    if (row >= layout.rows.size()) return out;
    const TextRowSpan& span = layout.rows[row];
    out.heading = span.heading;
    if (span.first && !span.heading && doc.line_numbers()) out.number = std::to_string(span.line + 1);

    // The first token that ends after the row's start.
    const std::vector<TextToken>& tokens = doc.tokens();
    size_t tk = tokens.size();
    if (highlight && !tokens.empty()) {
        tk = static_cast<size_t>(std::upper_bound(tokens.begin(), tokens.end(), span.start,
                                                  [](uint32_t at, const TextToken& t) { return at < t.start + t.length; }) -
                                 tokens.begin());
    }

    RowWalk walk(doc, span);
    TextRun run;
    int run_wide = -1;   // the width class of the run in hand: 1, 2, or -1 for none
    int run_chars = 0;
    const auto flush = [&] {
        if (!run.text.empty()) out.runs.push_back(std::move(run));
        run = {};
        run_wide = -1;
        run_chars = 0;
    };
    while (!walk.done()) {
        const int col = walk.col;
        size_t at = 0;
        int w = 0;
        const char32_t cp = walk.next(at, w);
        if (cp == U'\t') {
            flush();
            continue;
        }
        if (col < col_from || col + std::max(w, 1) > col_to) {   // outside the window
            flush();
            continue;
        }
        TextTone tone = TextTone::Plain;
        while (tk < tokens.size() && tokens[tk].start + tokens[tk].length <= at) ++tk;
        if (tk < tokens.size() && tokens[tk].start <= at) tone = tokens[tk].tone;
        // Punctuation is drawn in the text's own colour: in a minified script every
        // other character is one, and each change of colour is one more run to draw.
        if (tone == TextTone::Punct) tone = TextTone::Plain;
        // A run keeps one colour and one cell width, so what follows it starts on its
        // own column whatever the font made of the run. Wide runs stay short for that.
        const int wide = w == 2 ? 2 : 1;
        if (run_wide != -1 && (tone != run.tone || (w != 0 && wide != run_wide) || (run_wide == 2 && run_chars >= 8))) flush();
        if (run_wide == -1) {
            run.col = col;
            run.tone = tone;
            run_wide = wide;
        }
        // Control characters have no glyph: a middle dot stands for each.
        if (cp < 0x20 || cp == 0x7F)
            run.text += "\xC2\xB7";
        else
            put_utf8(run.text, cp);
        ++run_chars;
    }
    flush();
    out.cols = walk.col;
    return out;
}

// --------------------------------------------------------------- selection --

uint32_t text_offset(const TextDocument& doc, const TextLayout& layout, size_t row, int col) {
    if (layout.rows.empty()) return 0;
    if (row >= layout.rows.size()) return layout.rows.back().end;
    const TextRowSpan& span = layout.rows[row];
    RowWalk walk(doc, span);
    while (!walk.done()) {
        const int before = walk.col;
        size_t at = 0;
        int w = 0;
        walk.next(at, w);
        // The nearer edge of the character the column falls in.
        if (col < before + w) return static_cast<uint32_t>(col * 2 < before * 2 + w || w == 0 ? at : walk.i);
    }
    return span.end;
}

std::pair<size_t, int> text_position(const TextDocument& doc, const TextLayout& layout, uint32_t offset) {
    if (layout.rows.empty()) return {0, 0};
    // The last row that starts at or before the offset.
    const auto it = std::upper_bound(layout.rows.begin(), layout.rows.end(), offset,
                                     [](uint32_t at, const TextRowSpan& r) { return at < r.start; });
    const size_t row = it == layout.rows.begin() ? 0 : static_cast<size_t>(it - layout.rows.begin()) - 1;
    RowWalk walk(doc, layout.rows[row]);
    while (!walk.done() && walk.i < offset) {
        size_t at = 0;
        int w = 0;
        walk.next(at, w);
    }
    return {row, walk.col};
}

std::string text_selection(const TextDocument& doc, const TextLayout& layout, size_t row_a, int col_a, size_t row_b,
                           int col_b) {
    if (layout.rows.empty()) return {};
    if (row_a > row_b || (row_a == row_b && col_a > col_b)) {
        std::swap(row_a, row_b);
        std::swap(col_a, col_b);
    }
    return text_between(doc, text_offset(doc, layout, row_a, col_a), text_offset(doc, layout, row_b, col_b));
}

std::string text_between(const TextDocument& doc, uint32_t a, uint32_t b) {
    const uint32_t size = static_cast<uint32_t>(doc.text().size());
    if (a > b) std::swap(a, b);
    a = std::min(a, size);
    b = std::min(b, size);
    std::string out;
    out.reserve(b - a);
    for (uint32_t i = a; i < b; ++i)
        if (doc.text()[i] != kTextHeadingMark) out += doc.text()[i];
    return out;
}

size_t utf8_piece_end(std::string_view v, size_t end) {
    if (end == 0 || end >= v.size()) return std::min(end, v.size());
    // The lead byte at most three bytes back; continuation bytes are 10xxxxxx.
    size_t lead = end;
    while (lead > 0 && end - lead < 4 && (static_cast<uint8_t>(v[lead - 1]) & 0xC0) == 0x80) --lead;
    if (lead == 0 || end - lead >= 4) return end;
    --lead;
    const uint8_t b = static_cast<uint8_t>(v[lead]);
    const size_t need = b >= 0xF0 && b <= 0xF4 ? 4 : b >= 0xE0 && b <= 0xEF ? 3 : b >= 0xC2 && b <= 0xDF ? 2 : 0;
    if (need == 0 || end - lead >= need) return end;   // not a lead, or complete
    return lead > 0 ? lead : end;
}

std::pair<int, int> text_word_at(const TextDocument& doc, const TextLayout& layout, size_t row, int col) {
    if (row >= layout.rows.size()) return {0, 0};
    RowWalk walk(doc, layout.rows[row]);
    int word_from = -1;   // the column the word in hand starts at
    while (!walk.done()) {
        const int before = walk.col;
        size_t at = 0;
        int w = 0;
        const char32_t cp = walk.next(at, w);
        if (!is_word(cp)) {
            if (word_from >= 0 && col < before) return {word_from, before};
            word_from = -1;
            if (col < before + w) return {before, before};  // on a space or a mark
            continue;
        }
        if (word_from < 0) word_from = before;
    }
    if (word_from >= 0 && col >= word_from && col < walk.col) return {word_from, walk.col};
    return {walk.col, walk.col};
}

} // namespace castlemist::ui::shell
