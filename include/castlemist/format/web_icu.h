/// @file
/// @brief ICU common data files (icudt*l.dat): the header, the table of contents, each
///        item's own data header, and resource bundles (.res) as readable text.
/// @ingroup format
///
/// From ICU's public data format (udata.h, ucmndata.h, uresdata.h):
///   - Every data item starts with {u16 headerSize, 0xDA, 0x27} and a UDataInfo
///     {u16 size, u16 reserved, u8 isBigEndian, u8 charsetFamily, u8 sizeofUChar,
///     u8 reserved, char dataFormat[4], u8 formatVersion[4], u8 dataVersion[4]}; a
///     copyright string may follow up to headerSize.
///   - The common file ("CmnD") has, at headerSize, u32 count then count entries
///     {u32 name offset, u32 data offset}, both from the start of that table. Names are
///     "<package>/<tree>/<item>" or "<package>/<item>" (the root tree).
///   - A resource bundle ("ResB", format 2 or 3) is 32-bit resource words over a keys
///     area, a 16-bit units area and the item words. A bundle may share keys and
///     strings with its tree's pool.res (the pool bundle), which the reader then loads
///     from the same common file.
/// Only little-endian data is read (the "l" of icudt71l). Every offset is checked
/// against the item before it is followed, and the text is bounded in size, node
/// count and depth.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format::web {

/// An item's data header.
struct IcuHeader {
    bool ok = false;
    uint16_t header_size = 0;
    std::string data_format;            ///< "CmnD", "ResB", "Brk ", "cvAl", ... as stored
    std::array<uint8_t, 4> format_version{};
    std::array<uint8_t, 4> data_version{};
    bool big_endian = false;
    std::string copyright;              ///< the text after UDataInfo, when there is one
};
/// The header of the item @p d (header_size <= n, the magic, a UDataInfo).
IcuHeader read_icu_header(const uint8_t* d, size_t n);
/// "1.0.0.0".
std::string icu_version_label(const std::array<uint8_t, 4>& v);

struct IcuEntry {
    std::string name;       ///< without the package: "af.res", "brkitr/en.res"
    std::string tree;       ///< "" for the root tree, else "brkitr", "coll", ...
    uint32_t offset = 0;    ///< of the item, from the start of the file
    uint32_t size = 0;      ///< up to the next item (the last: to the end of the file)
};

struct IcuData {
    bool ok = false;
    std::string error;
    IcuHeader header;
    std::string package;    ///< "icudt71l"
    std::vector<IcuEntry> entries;   ///< in table order (sorted by name)
};

/// The common data file @p d: its header and table of contents.
IcuData read_icu_common(const uint8_t* d, size_t n);
bool is_icu_common(const uint8_t* d, size_t n);
/// The item's extension's kind in words: "resource bundle", "break iterator rules",
/// "dictionary", "converter", "normalization data", ...; "" when unknown.
std::string icu_item_kind(const std::string& name);

struct IcuText {
    bool ok = false;
    std::string error;
    std::string text;       ///< UTF-8
    size_t nodes = 0;       ///< resources written
    bool truncated = false; ///< a bound stopped it
    bool uses_pool = false;
    bool has_local_keys = false;
    size_t odd_keys = 0;    ///< key offsets outside the keys area (shown as "?"); 0 when all read
};
/// Resource bundle entry @p index of @p icu (the bytes @p d, @p n are the whole
/// common file) as indented text: tables as "key {", arrays as "key [", strings
/// quoted, aliases as "-> path", binaries and int vectors summarised. At most
/// @p max_bytes of text.
IcuText icu_bundle_text(const IcuData& icu, const uint8_t* d, size_t n, size_t index,
                        size_t max_bytes = size_t(4) << 20);

} // namespace castlemist::format::web
