/// @file
/// @brief The browser shell's web browser viewers, below the Slint surface: which
///        entries they take, the chips, rows and facts they show for an ICU data file,
///        a Chromium resource pack, a V8 startup snapshot or a Flash movie, and the
///        font sample sheet a pack's fonts are drawn as.
/// @ingroup ui
///
/// The readers are castlemist/format/web_*.h; the Slint half is src/shell/shell_web.*
/// over ui/web.slint. Everything here but the bridge (web_doc_entry) and the sheet
/// (which uses GDI and DirectWrite) is pure and tested headless
/// (tests/test_ui_shell_web.cpp).

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/format/web_icu.h"
#include "castlemist/format/web_pak.h"
#include "castlemist/format/web_swf.h"
#include "castlemist/format/web_v8.h"
#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_text.h"

namespace castlemist::ui::shell {

/// The web browser documents.
enum class WebDoc : int { None = 0, Icu = 1, Pak = 2, V8 = 3, Swf = 4 };

/// Which document @p d is, by its own bytes (the readers' checks).
WebDoc web_doc_of(const uint8_t* d, size_t n);

// ----------------------------------------------------------------- labels --

/// "80 B", "8.81 KiB", "9.97 MiB": three significant digits past 1 KiB.
std::string web_size_label(uint64_t bytes);
/// "1,955".
std::string web_count_label(uint64_t n);

// ------------------------------------------------------------------ chips --

/// One filter chip: "All", "(root)", "brkitr", "png", ...
struct WebChip {
    std::string label;
    size_t count = 0;
    int key = -1;       ///< what the chip selects: -1 all; an ICU tree's index into icu_trees(); a PakKind
};

/// About how wide a chip is drawn, in pixels: its label and "(count)" in the shell's
/// 12 px face, plus its padding. An estimate from per-character widths (no font is
/// measured here), slightly generous so a line never runs over.
float web_chip_width(const std::string& label, const std::string& count);
/// Where each chip of @p widths goes in a strip @p strip_width wide: left to right,
/// a new line when the next does not fit. Returns {x, y} per chip; @p height is the
/// strip's height for the lines used.
std::vector<std::pair<float, float>> web_chip_layout(const std::vector<float>& widths, float strip_width, float& height);

/// The ICU trees in chip order: "" (the root tree, shown "(root)") first, then the
/// others by name.
std::vector<std::string> icu_trees(const castlemist::format::web::IcuData& icu);
/// "All", then one chip per tree with its item count.
std::vector<WebChip> icu_chips(const castlemist::format::web::IcuData& icu);
/// The entries the list shows: those of chip @p key's tree (-1 every tree) whose name
/// contains @p filter (case ignored), in table order.
std::vector<size_t> icu_filter(const castlemist::format::web::IcuData& icu, int key, const std::string& filter);

/// "All", then one chip per kind the pack holds, most resources first.
std::vector<WebChip> pak_chips(const castlemist::format::web::PakFile& pak);
/// The entries the list shows, by ascending id: those of kind @p key (-1 any) whose id
/// starts with the digits of @p filter ("" any; anything but digits matches none).
std::vector<size_t> pak_filter(const castlemist::format::web::PakFile& pak, int key, const std::string& filter);

// ------------------------------------------------------------------- rows --

/// One line of the entry or resource list.
struct WebRow {
    std::string name;     ///< "af.res", "12168"
    std::string kind;     ///< "png", "resource bundle"
    std::string size;     ///< "3.91 KiB"
    std::string note;     ///< "gzip", "alias of 12100", "FLAC audio"
    bool muted = false;   ///< nothing to show beyond hex
};
WebRow icu_row(const castlemist::format::web::IcuData& icu, size_t index);
WebRow pak_row(const castlemist::format::web::PakFile& pak, size_t index);

// ------------------------------------------------------------------ facts --

/// One line of a facts table.
struct WebFact {
    std::string label;
    std::string value;
    bool mono = false;       ///< numbers and ids in the fixed-width face
    bool unproven = false;   ///< inferred, not read: shown with the UNPROVEN mark
    std::string tip;
};

std::vector<WebFact> v8_facts(const castlemist::format::web::V8Snapshot& s, size_t size);
std::vector<WebFact> swf_facts(const castlemist::format::web::SwfMovie& m);
/// What the viewer says about playing the movie: what plays and what does not.
std::string swf_playback_note(const castlemist::format::web::SwfMovie& m);
/// The movie's contents as text for the text viewer: its tags, classes, packages, the
/// ActionScript string pool and the metadata.
std::string swf_outline(const castlemist::format::web::SwfMovie& m, size_t limit = size_t(1) << 20);

// --------------------------------------------------------------- contents --

/// @p n bytes as a hex dump ("00000000  89 50 4E 47 ...  .PNG..."), at most
/// @p limit bytes, with a last line saying how many more there are.
std::string web_hex_dump(const uint8_t* d, size_t n, size_t limit = 64 * 1024);

/// The pixel size a PNG, JPEG, GIF, WebP or AVIF header declares, read before decoding;
/// false when the header does not say.
bool probe_image_size(const uint8_t* d, size_t n, uint32_t& width, uint32_t& height);
/// The maximum width or height of a decoded image.
constexpr uint32_t kMaxWebImageDimension = 8192;
/// A PNG, JPEG, GIF, WebP or AVIF as RGBA8 (Castlemist's image decoders), refused before
/// decoding when either dimension exceeds kMaxWebImageDimension or its size is unknown.
bool web_decode_image(const uint8_t* d, size_t n, ImagePixels& out, std::string& why);

/// The text viewer's language for a resource of @p kind; Plain when it is not text.
TextLang pak_text_lang(castlemist::format::web::PakKind kind);

/// A font drawn as a sample sheet: the family, then the alphabet and a pangram at
/// several sizes, black on white, @p width pixels wide. WOFF and WOFF2 are unpacked
/// with DirectWrite (IDWriteFactory5::UnpackFontFile, Windows 10 1703 and later),
/// TrueType and OpenType used as they are; the font is installed privately to the
/// process for the drawing and removed after. False, with @p why, when it does not
/// load. Any thread.
bool font_sample_sheet(const uint8_t* d, size_t n, int width, ImagePixels& out, std::string& family, std::string& why);
/// A WOFF or WOFF2 font unpacked to its sfnt (TrueType or OpenType) by DirectWrite,
/// after the same length checks the sheet makes. Any thread.
bool web_font_sfnt(const uint8_t* d, size_t n, std::vector<uint8_t>& sfnt, std::string& why);
/// The family and subfamily names of an sfnt font (the 'name' table, Windows Unicode
/// records first); empty when it has none.
std::string sfnt_family(const uint8_t* d, size_t n, std::string* subfamily = nullptr);

// ----------------------------------------------------------------- bridge --

/// The document the classic pane holds, for the viewer.
struct WebDocEntry {
    WebDoc kind = WebDoc::None;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;  ///< shared ownership of the decompressed entry
};
/// The current entry's kind (the viewer registry's fact).
WebDoc web_doc_kind();
WebDocEntry web_doc_entry();

} // namespace castlemist::ui::shell
