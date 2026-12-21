/// @file
/// @brief Chromium resource packs (.pak, versions 4 and 5): the resource table, each
///        resource's kind from its own bytes, and a resource's unpacked bytes.
/// @ingroup format
///
/// The layout is Chromium's public one (ui/base/resource/data_pack.cc):
///   v4: u32 version, u32 count, u8 encoding; then count + 1 entries {u16 id, u32 offset}
///   v5: u32 version, u8 encoding, 3 pad bytes, u16 count, u16 aliases; then count + 1
///       entries {u16 id, u32 offset}, then aliases {u16 id, u16 entry index}
/// Offsets are from the start of the file; the extra entry's offset ends the last
/// resource. A resource may be stored gzip- or brotli-packed (web_inflate.h).
///
/// The kind of a resource is read from its unpacked bytes, never from a name (a pack
/// stores none): an image or font by its signature, text by validating UTF-8 or the pack's UTF-16,
/// and the text's language by what it starts with and which constructs it holds.
/// Everything here bounds counts and offsets against the payload before reading.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "castlemist/core/text_kind.h"
#include "castlemist/format/web_inflate.h"

namespace castlemist::format::web {

enum class PakKind : int {
    ActionScript = static_cast<int>(core::TextKind::ActionScript),
    Css = static_cast<int>(core::TextKind::Css),
    Documentation = static_cast<int>(core::TextKind::Documentation),
    Html = static_cast<int>(core::TextKind::Html),
    JavaScript = static_cast<int>(core::TextKind::JavaScript),
    Json = static_cast<int>(core::TextKind::Json),
    License = static_cast<int>(core::TextKind::License),
    Php = static_cast<int>(core::TextKind::Php),
    Plain = static_cast<int>(core::TextKind::Plain),
    Xml = static_cast<int>(core::TextKind::Xml),
    Png = static_cast<int>(core::TextKind::Count),
    Binary,
    Webp,
    Font,
    Jpeg,
    Gif,
    Avif,
    Count
};
/// The catalogue kind for text, otherwise the resource type in lower case.
const char* pak_kind_label(PakKind k);
/// Images the image viewer shows (PNG, JPEG, GIF, WebP, AVIF).
bool pak_kind_is_image(PakKind k);
/// Any of the shared text kinds.
bool pak_kind_is_text(PakKind k);

struct PakEntry {
    uint16_t id = 0;
    uint32_t offset = 0;        ///< where the stored bytes start
    uint32_t stored = 0;        ///< stored length
    int alias_of = -1;          ///< an alias: the index (in PakFile::entries) of the resource it repeats
    // Filled by classify_pak():
    Packing packing = Packing::None;
    uint64_t size = 0;          ///< unpacked length (the stored length when not packed)
    PakKind kind = PakKind::Binary;
    bool classified = false;
    std::string note;           ///< "FLAC audio", or why it did not unpack
};

struct PakFile {
    bool ok = false;
    std::string error;
    uint32_t version = 0;
    uint32_t encoding = 0;      ///< 0 binary, 1 UTF-8, 2 UTF-16 (what the pack's text resources use)
    size_t resources = 0;       ///< stored resources (not counting aliases)
    size_t aliases = 0;
    std::vector<PakEntry> entries;   ///< resources then aliases, each run by ascending id
};

/// "binary", "UTF-8", "UTF-16"; "unknown (N)".
std::string pak_encoding_label(uint32_t encoding);

/// The resource table of @p d (no resource is unpacked).
PakFile read_pak(const uint8_t* d, size_t n);
/// Validate the resource table without allocating.
bool is_pak(const uint8_t* d, size_t n);

/// Unpacks and sniffs every resource of @p pak (aliases take their target's kind).
/// A resource over @p limit unpacked, or one that fails to unpack, is Binary with a
/// note. Compressed attempts spend stored + declared bytes from @p budget.
/// The callback can stop a superseded classification between resources.
void classify_pak(PakFile& pak, const uint8_t* d, size_t n, size_t limit = kMaxUnpacked,
                  size_t budget = size_t(512) << 20, const std::function<bool()>& cancelled = {});

/// The kind of unpacked resource bytes, and a note for what it cannot show
/// ("FLAC audio", "empty").
PakKind sniff_resource(const uint8_t* d, size_t n, std::string* note = nullptr, uint32_t encoding = 1);

/// The unpacked bytes of entry @p index (an alias's target's), at most @p limit.
Unpacked pak_resource(const PakFile& pak, const uint8_t* d, size_t n, size_t index, size_t limit = kMaxUnpacked);

} // namespace castlemist::format::web
