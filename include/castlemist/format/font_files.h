/// @file
/// @brief The archive's font files: the bitmap font table (AFNT), the glyph files it
///        names, and what an outline font (TrueType, OpenType, WOFF, EOT) says of
///        itself.
/// @ingroup format
///
/// The layouts were worked out from the files (docs/research/gw2-fonts.md); the
/// packfile template has no AFNT struct. In short:
///
/// AFNT (a packfile, chunk "AFNT" version 0, 32-bit offsets):
///   u32 count, ptr fonts[count]; each font is 68 bytes:
///     u8 group, u8 sizeClass, u8 key[12], u8 width, u8 height, fileref slot[13]
///   A slot is one character range (afnt_range()); every slot of every font that is
///   set names a glyph file with exactly that range's number of glyphs.
///
/// Glyph file (no header, no table; glyphs follow each other to the end of the file):
///   u8 top, u8 width - 1, u8 height - 1, u8 mode, then the pixels as runs
///     mode 1: grey. A byte is one pixel's coverage, except 0x00 and 0xFF, which are
///             followed by a count: that many more of the same.
///     mode 0: two-level, starting clear. Counts only: (count + 1) pixels clear,
///             then filled, then clear, ...
///     mode 255: two-level, starting filled.
///   A count byte of 255 is followed by another that adds to it.
///
/// Every reader here is bounded: it never reads past @p n, never trusts a size or a
/// count before checking it, and says in plain words why a file did not read.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format::font {

// ------------------------------------------------------------------- AFNT --

/// The character range of one AFNT slot.
struct AfntRange {
    uint32_t first = 0;
    uint32_t last = 0;
    const char* name = "";
};
constexpr int kAfntSlots = 13;
/// Slot @p slot's range (0..12); an empty range for any other number.
const AfntRange& afnt_range(int slot);
/// How many characters slot @p slot holds.
size_t afnt_range_size(int slot);
/// The slots whose range holds exactly @p glyphs characters (three slots hold 94).
std::vector<int> afnt_slots_of_count(size_t glyphs);
/// "U+4E00-U+9FA5".
std::string afnt_range_label(int slot);

/// One font of the table.
struct AfntFont {
    uint8_t group = 0;          ///< 0, 1, 5 or 6 in the 2026-12 archive (which client text it serves is not proven)
    uint8_t size_class = 0;     ///< 0, 1, 2: three sizes of the same style
    std::array<uint8_t, 12> key{};   ///< the style's bytes, the same across groups and sizes (meaning not proven)
    uint8_t width = 0;          ///< byte 14: a little more than the widest Latin glyph (meaning not proven)
    uint8_t height = 0;         ///< byte 15: the cell height; no glyph of the font's Latin file is taller
    std::array<uint32_t, kAfntSlots> files{};   ///< file id per slot; 0 when the font has none
};

struct AfntTable {
    bool ok = false;
    std::string error;
    std::vector<AfntFont> fonts;
};

/// The slot whose range holds the character @p c; -1 when no range does.
int afnt_slot_of_char(uint32_t c);

/// True when @p d is a packfile of type AFNT.
bool is_afnt(const uint8_t* d, size_t n);
AfntTable read_afnt(const uint8_t* d, size_t n);

/// Where a glyph file is used: by which fonts and in which slot.
struct AfntUse {
    int slot = -1;              ///< -1: more than one slot names the file (see slots)
    std::vector<int> slots;
    std::vector<int> fonts;
};
AfntUse afnt_use_of(const AfntTable& t, uint32_t file_id);

// ----------------------------------------------------------------- glyphs --

struct Glyph {
    uint32_t offset = 0;        ///< of its 4-byte header in the file
    uint32_t size = 0;          ///< header and runs
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t top = 0;            ///< rows above it in its cell
    uint8_t mode = 0;           ///< 0, 1 or 255
    bool blank = false;         ///< no pixel set
};

struct GlyphFile {
    bool ok = false;
    std::string error;
    std::vector<Glyph> glyphs;
    int cell_width = 0;         ///< the widest glyph
    int cell_height = 0;        ///< the lowest glyph bottom (top + height)
    size_t grey = 0;            ///< glyphs in mode 1
    size_t blank = 0;
};

/// The most glyphs one file may hold (the largest range holds 20,902).
constexpr size_t kMaxGlyphs = 65536;
/// Walks the whole file. ok only when every glyph's runs fill its size exactly and
/// the last glyph ends on the file's last byte.
GlyphFile read_glyph_file(const uint8_t* d, size_t n, size_t max_glyphs = kMaxGlyphs);
/// Glyph @p g of @p d as coverage, one byte a pixel, top row first: g.width * g.height
/// bytes into @p out. False when @p out_size is too small or the runs do not fit.
bool decode_glyph(const uint8_t* d, size_t n, const Glyph& g, uint8_t* out, size_t out_size);

// ---------------------------------------------------------- outline fonts --

enum class FontFormat { None, TrueType, OpenType, Collection, Woff, Woff2, Eot };
/// By the file's own first bytes.
FontFormat font_format_of(const uint8_t* d, size_t n);
/// "TrueType", "OpenType (CFF)", "TrueType collection", "WOFF", "WOFF2", "EOT".
const char* font_format_label(FontFormat f);

/// What an sfnt (a TrueType or OpenType font) says of itself.
struct SfntInfo {
    bool ok = false;
    std::string error;
    bool cff = false;               ///< PostScript outlines ('CFF ' table)
    uint32_t glyphs = 0;            ///< maxp.numGlyphs
    std::string family, subfamily, full_name, version;
    std::string copyright, trademark, license, license_url;
    std::vector<uint32_t> chars;    ///< every character the cmap gives a glyph, ascending
};
/// The most characters read_sfnt() lists.
constexpr size_t kMaxFontChars = 200000;
SfntInfo read_sfnt(const uint8_t* d, size_t n);

/// An Embedded OpenType file's header.
struct EotInfo {
    bool ok = false;
    std::string error;
    uint32_t version = 0;           ///< 0x00010000, 0x00020001 or 0x00020002
    uint32_t flags = 0;
    bool compressed = false;        ///< MicroType Express (flag 0x4)
    bool scrambled = false;         ///< XOR 0x50 (flag 0x10000000)
    uint32_t font_offset = 0;       ///< where the font data starts
    uint32_t font_size = 0;
    std::string family, style, version_name, full_name;
};
EotInfo read_eot(const uint8_t* d, size_t n);

} // namespace castlemist::format::font
