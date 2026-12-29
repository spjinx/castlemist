/// @file
/// @brief The browser shell's font viewers, below the Slint surface: which entries
///        they take, an outline font (TrueType, OpenType, WOFF, EOT) opened from memory
///        and drawn as sample lines and a character grid, the bitmap font table's rows,
///        the user's own text drawn with a bitmap font, and a glyph file drawn as pages.
/// @ingroup ui
///
/// The readers are castlemist/format/font_files.h; the Slint half is
/// src/shell/shell_font.* over ui/font.slint.
///
/// Outline fonts are drawn with DirectWrite from the file's own bytes
/// (IDWriteInMemoryFontFileLoader): the font is never installed, no text layout runs,
/// and nothing falls back to another font. A character the font has no glyph for is
/// drawn as an empty box. The font is let go when the last OutlineFont pointer goes.
///
/// An outline font's pictures are white with the coverage as alpha, so the page can
/// tint them with the theme's own colours. A glyph page is white on black and opaque:
/// it is also what the PNG export writes.
///
/// The pure half is tested headless (tests/test_ui_shell_font.cpp); the drawing and
/// the archive's own files in tests/test_ui_shell_font_dat.cpp.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/format/font_files.h"
#include "castlemist/ui/shell_image.h"

namespace castlemist::ui::shell {

namespace fontfmt = castlemist::format::font;

/// The font documents.
enum class FontDoc : int { None = 0, Outline = 1, Table = 2, Glyphs = 3 };

/// Which document @p d is, by its own bytes. A glyph file has no magic: it is one
/// when the whole file reads as glyphs and their number is one a character range
/// holds. @p glyphs, when given, receives that reading.
FontDoc font_doc_of(const uint8_t* d, size_t n, std::shared_ptr<const fontfmt::GlyphFile>* glyphs = nullptr);

// ----------------------------------------------------------------- labels --

/// "0041", "1F600".
std::string font_code_label(uint32_t c);
/// @p c as UTF-8.
std::string font_char_utf8(uint32_t c);
/// UTF-8 to characters; a damaged byte becomes U+FFFD. At most @p max characters.
/// A line break becomes a space, or stays as '\n' with @p keep_lines.
std::u32string font_text_chars(const std::string& utf8, size_t max = 512, bool keep_lines = false);
/// "1,955".
std::string font_count_label(uint64_t n);

// ---------------------------------------------------------- outline fonts --

/// An outline font held in memory for drawing. Opaque; made by font_open().
struct OutlineFont;

struct FontOpened {
    std::shared_ptr<const OutlineFont> font;   ///< null when it did not open
    std::string error;                         ///< why, in plain words
    fontfmt::FontFormat format = fontfmt::FontFormat::None;
    fontfmt::SfntInfo info;                    ///< of the font inside (after unpacking)
    fontfmt::EotInfo eot;                      ///< format Eot only
};
/// Opens @p d: a TrueType or OpenType font as it is, WOFF and WOFF2 unpacked by
/// DirectWrite, EOT unpacked (plain, or MicroType Express through Windows' t2embed,
/// which loads it privately to this process for a moment to hand back the font).
/// Any thread.
FontOpened font_open(const uint8_t* d, size_t n);

/// "Eason Pro Webfont", "YUI Paginator Regular", or "Name hidden by the font".
std::string font_title(const FontOpened& f);
/// "TrueType · 235 glyphs · 231 characters".
std::string font_summary(const FontOpened& f);
/// The font's own copyright, trademark and licence lines, one a line; "" when none.
std::string font_notice(const FontOpened& f);

/// @p text on one line at @p px pixels an em, at most @p max_width pixels wide (the
/// rest is cut). A character without a glyph is an empty box; @p missing counts them.
bool font_draw_line(const OutlineFont& font, const std::u32string& text, float px, int max_width, ImagePixels& out,
                    int* missing = nullptr);

/// How a page of the character grid is laid out.
struct FontGrid {
    int cols = 0, rows = 0;
    int cell = 0;           ///< a cell's width and height in pixels
    int width = 0, height = 0;
};
/// The most characters on one grid page.
constexpr size_t kFontGridPage = 480;
/// The grid for @p count characters in a view @p width_px wide, at @p scale device
/// pixels a logical pixel (cells are 56 logical pixels).
FontGrid font_grid_layout(size_t count, int width_px, float scale);
/// The pages @p chars characters take.
size_t font_grid_pages(size_t chars);
/// Draws @p count characters into two layers of the same size: @p glyphs (each
/// character in its cell) and @p frame (the cell lines and each character's code).
bool font_draw_grid(const OutlineFont& font, const uint32_t* chars, size_t count, const FontGrid& grid, float scale,
                    ImagePixels& glyphs, ImagePixels& frame);

// ------------------------------------------------------------- font table --

/// One font of the table, as the list shows it.
struct FontTableRow {
    std::string name;       ///< "Font 7"
    std::string group;      ///< "Group 0, size 1"
    std::string cell;       ///< "40 × 37"
    std::string key;        ///< "A80492DC 0101 0000 0000 0000"
    std::string files;      ///< "5 ranges"
};
FontTableRow font_table_row(const fontfmt::AfntTable& t, size_t index);
/// "156 fonts · 13 character ranges each · 347 glyph files".
std::string font_table_summary(const fontfmt::AfntTable& t);
/// Every file id the table names, once each, ascending.
std::vector<uint32_t> font_table_files(const fontfmt::AfntTable& t);

/// One slot of a font.
struct FontSlotRow {
    int slot = 0;
    std::string range;      ///< "Basic Latin"
    std::string codes;      ///< "U+0021-U+007E"
    std::string count;      ///< "94"
    uint32_t file_id = 0;   ///< 0: the font has no file for the range
};
std::vector<FontSlotRow> font_slot_rows(const fontfmt::AfntFont& f);

// ------------------------------------------------ text with a bitmap font --

/// One character range of a bitmap font: its glyph file, read.
struct BitmapRange {
    std::vector<uint8_t> bytes;
    fontfmt::GlyphFile glyphs;   ///< not ok: the file did not read (glyphs.error)
};
std::shared_ptr<const BitmapRange> bitmap_range(std::vector<uint8_t> bytes);

/// A font of the table with the ranges at hand; a null range has no file.
struct BitmapFont {
    int height = 0;              ///< a line, in pixels (AfntFont::height)
    std::array<std::shared_ptr<const BitmapRange>, fontfmt::kAfntSlots> ranges;
};
/// The most characters bitmap_text_draw() is given.
constexpr size_t kBitmapTextMax = 2000;
/// No side of its picture is longer: a longer line goes on in the next one.
constexpr int kBitmapTextSide = 4096;
/// The ranges @p text needs, each once, and always Basic Latin (it sets the spacing).
std::vector<int> bitmap_text_slots(const std::u32string& text);
/// The clear columns between two letters. No file stores a distance: letters are cut to
/// their ink, but digits keep the room beside them, and theirs is taken as the font's.
int bitmap_font_gap(const BitmapFont& font);
/// The rows range @p slot is moved down (or up) to share Basic Latin's line: each file
/// counts its rows from its own highest glyph. Letters with a twin in Basic Latin give
/// it by their bottoms; East Asian ranges are centred on the capitals. 0: not known.
int bitmap_range_shift(const BitmapFont& font, int slot);

struct BitmapText {
    ImagePixels image;           ///< white, the ink as alpha, clear around it
    size_t missing = 0;          ///< characters without a glyph, drawn as an empty box
    bool cut = false;            ///< the text was longer than the picture can be
};
/// Draws @p text, '\n' starting a new line. False when there is nothing to draw.
bool bitmap_text_draw(const BitmapFont& font, const std::u32string& text, BitmapText& out);
/// "3 letters are not in this font. They show as empty boxes."; "" for a whole text.
std::string bitmap_text_note(const BitmapText& t);

// ------------------------------------------------------------ glyph pages --

/// How a glyph file is cut into pages.
struct GlyphPaging {
    int cols = 32;
    int rows = 24;
    int cell_w = 0, cell_h = 0;   ///< the widest glyph and the lowest bottom, plus a 1-pixel gap
    size_t per_page = 0;
    size_t pages = 0;
};
/// @p max_cols and @p max_rows: fewer glyphs a page for a small view.
GlyphPaging glyph_paging(const fontfmt::GlyphFile& f, int max_cols = 32, int max_rows = 24);
/// The glyphs page @p page shows: [first, first + count).
void glyph_page_span(const GlyphPaging& p, size_t glyphs, size_t page, size_t& first, size_t& count);
/// Page @p page as an image: one cell a glyph, left to right, top to bottom.
bool glyph_page_image(const uint8_t* d, size_t n, const fontfmt::GlyphFile& f, const GlyphPaging& p, size_t page,
                      ImagePixels& out);

/// What is known of a glyph file's place in the font table.
struct GlyphPlace {
    int slot = -1;                  ///< the range; -1 when it is not known
    bool from_table = false;        ///< the table names the file (else: by the glyph count alone)
    std::vector<int> candidates;    ///< slot -1: the ranges the glyph count fits
    std::vector<int> fonts;         ///< the fonts that use it
};
/// @p use is the table's word (empty fonts: the file is not in a table at hand).
GlyphPlace glyph_place(const fontfmt::GlyphFile& f, const fontfmt::AfntUse& use);
/// "CJK Unified Ideographs" / "Basic Latin, Latin-1 Supplement or Hangul Compatibility Jamo".
std::string glyph_range_name(const GlyphPlace& p);
/// "U+4E00-U+9FA5"; "" when the range is not known.
std::string glyph_range_codes(const GlyphPlace& p);
/// "used by fonts 7, 8, 21 and 9 more"; "" when no table names it.
std::string glyph_fonts_label(const GlyphPlace& p, size_t max_listed = 12);
/// "Page 2 of 28 · U+5100-U+53FF" (the codes left out when the range is not known).
std::string glyph_page_label(const GlyphPlace& place, const GlyphPaging& p, size_t glyphs, size_t page);
/// "20,902 glyphs · 44 × 47 cells · grey" and how many are blank.
std::string glyph_file_summary(const fontfmt::GlyphFile& f);

// ----------------------------------------------------------------- bridge --

/// The document the classic pane holds, for the viewer.
struct FontDocEntry {
    FontDoc kind = FontDoc::None;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;        ///< shared ownership of the decompressed entry
    std::shared_ptr<const fontfmt::GlyphFile> glyphs;         ///< kind Glyphs: the reading font_doc_of() made
};
/// The current entry's kind (the viewer registry's fact). UI thread.
FontDoc font_doc_kind();
FontDocEntry font_doc_entry();
/// Entry @p base of the open archive, decompressed; empty when it does not read or is
/// larger than @p max_size. UI thread; meant for the font table (a few kilobytes).
std::vector<uint8_t> font_read_entry(uint32_t base, size_t max_size = size_t(4) << 20);

/// Entry @p base as something any thread can read later: called, it gives what
/// font_read_entry() gives. Empty when the archive has no such entry. UI thread.
std::function<std::vector<uint8_t>()> font_entry_reader(uint32_t base, size_t max_size = size_t(64) << 20);

/// Saves @p image as a PNG. False, with @p why, when it cannot be written.
bool font_save_png(const ImagePixels& image, const std::wstring& path, std::string& why);

} // namespace castlemist::ui::shell
