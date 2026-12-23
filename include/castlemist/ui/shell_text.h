/// @file
/// @brief The text behind the shell's text viewer (src/shell/ui/text_view.slint):
///        a document cut to what is shown, its syntax colours, its rows for a given
///        width, and the text a selection stands for.
/// @ingroup ui
///
/// No Slint and no window here, so all of it is tested headless
/// (tests/test_ui_shell_text.cpp). The viewer's own half is src/shell/text_view.h
/// (TextHub), which builds the document on a worker and serves its rows to Slint.
///
/// The way through, for any text from anywhere:
///   1. TextDocument::build() takes UTF-8 or UTF-16, cuts it at the show limit,
///      finds its lines, picks the language (or takes yours) and colours it, unless
///      it is past the highlight limit;
///   2. text_layout() breaks its lines into rows for a width in columns (0 = no wrap);
///   3. text_row() gives one row as coloured runs, each at its column.
/// The viewer is monospaced: a column is one cell, a wide character (CJK) two.
///
/// Separators: a line that starts with kTextHeadingMark (U+001E, the ASCII record
/// separator) is a heading. The viewer draws it as a ruled title, so records that
/// follow one another (text packs, exported lists) stay visibly apart. The mark is
/// never shown and never copied.

#pragma once

#include "castlemist/core/text_kind.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- language --

enum class TextLang : int {
    Plain,         ///< Castlemist's own words, a listing: never coloured
    Css,
    Html,
    Xml,
    JavaScript,
    Json,
    ActionScript,
    Php,
    Documentation, ///< Markdown and the like: headings, lists, code, links
    License,       ///< a software licence: titles and links
    Text,          ///< a file of plain text: links
    Count
};
/// What the viewer calls it: "CSS", "HTML", "Documentation", "Plain text", ...; "" for
/// Plain, whose text is no file's.
const char* text_lang_label(TextLang lang);
/// The language of a file of that kind, never Plain: the same colours for a loose text entry and one inside a resource pack.
TextLang text_language(core::TextKind kind);

// ----------------------------------------------------------------- colours --

/// What a span of text is. The viewer gives each a colour (text_view.slint, TextTones).
enum class TextTone : uint8_t {
    Plain,
    Comment,
    String,
    Number,
    Keyword,
    Name,       ///< a tag, a selector, a called function
    Attribute,  ///< an attribute, a CSS property, a JSON key
    Punct,
    Meta,       ///< a doctype, a processing instruction, an entity, `<?php`
    Variable,   ///< a PHP variable
    Heading,    ///< a title in a document or a licence
    Link,       ///< a web address
    Count
};

struct TextToken {
    uint32_t start = 0;   ///< byte offset into the text
    uint32_t length = 0;
    TextTone tone = TextTone::Plain;
};
/// The spans of @p text that are not plain, ascending and never overlapping. HTML
/// colours the script and style it embeds, PHP the markup around its blocks. Takes time
/// linear in the text, whatever is in it: a cut-off or malformed text included.
std::vector<TextToken> text_highlight(std::string_view text, TextLang lang);

// ---------------------------------------------------------------- document --

/// Characters shown of a larger text, and characters coloured. Past the first the
/// viewer says "Showing the first ..."; past the second it shows plain text and says
/// so. The first keeps a very large file (a 10 MiB export) from stalling the viewer.
/// All that is shown is coloured: the largest text of the archive (base 700, 3.1 million
/// characters of JSON) must be, and 5 million take a fraction of a second on the worker.
inline constexpr size_t kTextShowLimit = 5'000'000;
inline constexpr size_t kTextHighlightLimit = kTextShowLimit;
/// The longest row, in columns, when lines are not wrapped: a longer line continues on
/// the next row (a minified script is one line of a megabyte).
inline constexpr int kTextMaxRowCols = 2000;
/// A line that starts with this is a heading (see the file comment).
inline constexpr char kTextHeadingMark = '\x1E';

struct TextOptions {
    bool detect = true;                 ///< pick the language from the text
    TextLang lang = TextLang::Plain;    ///< the language when `detect` is off
    bool line_numbers = true;
    size_t show_limit = kTextShowLimit;
    size_t highlight_limit = kTextHighlightLimit;
};

/// A text as the viewer shows it. Immutable once built; build() is the heavy part and
/// may run on any thread.
class TextDocument {
public:
    static std::shared_ptr<const TextDocument> build(std::string_view utf8, const TextOptions& options = {});
    static std::shared_ptr<const TextDocument> build(std::wstring_view utf16, const TextOptions& options = {});
    /// UTF-16 handed over a piece at a time: @p next fills its argument and returns
    /// true, or returns false at the end. Only the shown characters are kept, all are
    /// counted, so a converter need never hold the whole text (a pair split between
    /// two pieces is joined).
    static std::shared_ptr<const TextDocument> build_pieces(const std::function<bool(std::wstring&)>& next,
                                                            const TextOptions& options = {});
    /// The same text read as another language (the user's pick).
    std::shared_ptr<const TextDocument> with_lang(TextLang lang) const;

    /// What is shown: valid UTF-8, lines ended by '\n', cut at the show limit.
    const std::string& text() const { return text_; }
    size_t total_chars() const { return total_chars_; }
    size_t shown_chars() const { return shown_chars_; }
    bool truncated() const { return shown_chars_ < total_chars_; }
    size_t line_count() const { return lines_.empty() ? 0 : lines_.size() - 1; }
    /// Byte range of line @p i, without its '\n'.
    uint32_t line_start(size_t i) const { return lines_[i]; }
    uint32_t line_end(size_t i) const;
    TextLang lang() const { return lang_; }
    /// The text has colours to show: false for plain text, for a text past the highlight
    /// limit, and for one with nothing in it to colour.
    bool highlighted() const { return !tokens_.empty(); }
    bool too_large_to_highlight() const { return too_large_; }
    bool line_numbers() const { return line_numbers_; }
    const std::vector<TextToken>& tokens() const { return tokens_; }
    /// "Showing the first 5,000,000 of 10,912,345 characters", or "" when all is shown.
    std::string note() const;

private:
    std::string text_;
    std::vector<uint32_t> lines_;   ///< start of each line, then text_.size() + 1
    std::vector<TextToken> tokens_;
    size_t total_chars_ = 0, shown_chars_ = 0;
    size_t highlight_limit_ = kTextHighlightLimit;
    TextLang lang_ = TextLang::Plain;
    bool too_large_ = false;
    bool line_numbers_ = true;

    void finish(const TextOptions& options, std::string_view source);
};

// -------------------------------------------------------------------- rows --

/// One row of the viewer: a line, or a piece of a line that was broken.
struct TextRowSpan {
    uint32_t start = 0;   ///< byte range in TextDocument::text()
    uint32_t end = 0;
    uint32_t line = 0;    ///< the line it belongs to
    bool first = true;    ///< the line's first row (it carries the line number)
    bool heading = false; ///< a heading line (kTextHeadingMark); `start` is past the mark
};
struct TextLayout {
    std::vector<TextRowSpan> rows;
    int max_cols = 0;     ///< the widest row
    int wrap_cols = 0;    ///< what it was made for; 0 = not wrapped
};
/// @p wrap_cols > 0: lines are broken to that many columns, at a space when one lies
/// in the row's second half. 0: lines stay whole up to kTextMaxRowCols.
/// Either way a row also ends at 4 x its column limit in characters, so zero-width
/// characters (combining marks, joiners) cannot make one row unbounded.
TextLayout text_layout(const TextDocument& doc, int wrap_cols);

/// A run of one colour, drawn at column `col`. Tabs are not in the text: they move
/// the next run to the next multiple of 4.
struct TextRun {
    int col = 0;
    std::string text;
    TextTone tone = TextTone::Plain;
};
struct TextRowView {
    std::string number;   ///< the line number, "" on a continued row or a heading
    std::vector<TextRun> runs;
    int cols = 0;
    bool heading = false;
};
/// @p col_from and @p col_to keep only the runs of the columns [col_from, col_to): what a
/// view scrolled sideways can show (a character across either edge is left out; `cols`
/// stays the whole row's). A minified script's row of 2,000 columns is then a few
/// dozen runs on screen, not hundreds.
TextRowView text_row(const TextDocument& doc, const TextLayout& layout, size_t row, bool highlight,
                     int col_from = 0, int col_to = 1 << 30);

/// Columns a character takes: 0 (combining marks), 1, or 2 (CJK, full-width forms).
int text_char_cols(char32_t cp);

// --------------------------------------------------------------- selection --

/// The byte offset of column @p col in row @p row (a column inside a wide character
/// or a tab goes to its nearer edge; past the end, to the row's end).
uint32_t text_offset(const TextDocument& doc, const TextLayout& layout, size_t row, int col);
/// The row and column of byte offset @p offset: the inverse of text_offset(), so a
/// selection kept as offsets lands on the same text in another layout (Wrap toggled,
/// the pane resized). At a break between two rows of one line, the later row.
std::pair<size_t, int> text_position(const TextDocument& doc, const TextLayout& layout, uint32_t offset);
/// The text between two positions, in either order: what Ctrl+C copies. Rows of one
/// line join without a line break, heading marks are left out.
std::string text_selection(const TextDocument& doc, const TextLayout& layout, size_t row_a, int col_a, size_t row_b,
                           int col_b);
/// The text between byte offsets @p a and @p b, in either order (clamped to the text),
/// heading marks left out: what Ctrl+C copies of a selection kept as offsets.
std::string text_between(const TextDocument& doc, uint32_t a, uint32_t b);
/// The columns [first, second) of the word at @p col in @p row (letters, digits,
/// '_', '-' and anything above ASCII); an empty range at a space or past the end.
std::pair<int, int> text_word_at(const TextDocument& doc, const TextLayout& layout, size_t row, int col);
/// The whole text as it is copied: heading marks left out.
std::string text_plain(const TextDocument& doc);

/// "1,234,567"
std::string text_count(size_t n);

/// Text of unknown encoding, as GW2 stores it: UTF-8 when the bytes begin with a UTF-8
/// byte order mark (dropped; a malformed sequence after it becomes U+FFFD) or read
/// strictly as UTF-8; else the ANSI code page, as the classic preview reads it,
/// converted a piece at a time so only the shown characters are held. Any thread.
std::shared_ptr<const TextDocument> text_document_from_bytes(const std::vector<uint8_t>& bytes,
                                                             const TextOptions& options = {});
/// Where a piece of UTF-8 @p v ending at @p end should end instead so no character is
/// split across two pieces: @p end moved back to the lead byte of a sequence that
/// starts before it and needs bytes past it. Malformed bytes are left where they are
/// (the decoder makes each a U+FFFD), and a piece is never made empty.
size_t utf8_piece_end(std::string_view v, size_t end);

// ------------------------------------------------------------------ bridge --

/// The text entry on show in the classic pane, for the shell's text viewer.
struct TextEntry {
    bool is_text = false;          ///< the entry previews as text
    uint32_t base = 0;
    /// The file itself is the text (a web page, a script): `bytes` holds it whole.
    /// Otherwise `summary` holds what Castlemist wrote about the file.
    bool raw = false;
    std::vector<uint8_t> bytes;
    std::wstring summary;
    /// A TextPack (txtm, txtv or txtV): `bytes` holds the packfile, for the text pack
    /// view (castlemist/ui/shell_textpack.h). text_entry_listing() turns a txtv or
    /// txtV into every record under its heading (slow: resolves each textId).
    bool textpack = false;
    std::string dat_path;
};
/// UI thread. Copies the text, so ask once per applied entry.
TextEntry text_entry();
/// The TextPack listing of @p e (castlemist/extract/textpack_listing.h). Any thread.
std::wstring text_entry_listing(const TextEntry& e);

} // namespace castlemist::ui::shell
