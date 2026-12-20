/// @file
/// @brief Flash movies (SWF): the header, the tag list, what the first frame places,
///        and what the ActionScript 3 code names.
/// @ingroup format
///
/// From Adobe's public SWF File Format Specification (version 19) and the AVM2 overview:
///   "FWS" (stored) or "CWS" (zlib after the 8-byte header) or "ZWS" (LZMA), u8 version,
///   u32 file length (unpacked, header included); then a RECT stage in twips, an 8.8
///   frame rate, a u16 frame count, and the tags {u16 code << 6 | length, [u32 length]}.
/// LZMA movies are recognised and not unpacked. The body is unpacked to its declared
/// length and no further (web_inflate.h), at most kMaxSwfBody.
///
/// Castlemist does not run ActionScript or draw shapes: the reader says what a movie
/// holds so the viewer can say what plays and what does not.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format::web {

constexpr size_t kMaxSwfBody = size_t(64) << 20;

struct SwfTag {
    uint16_t code = 0;
    uint32_t offset = 0;        ///< of the tag's data in the unpacked movie (header included)
    uint32_t length = 0;
};
/// "ShowFrame", "DefineShape3", "DoABC", ...; "Tag N" for a code the spec does not name.
std::string swf_tag_name(uint16_t code);

struct SwfMovie {
    bool ok = false;
    std::string error;
    char compression = 0;       ///< 'F' none, 'C' zlib, 'Z' LZMA
    uint8_t version = 0;
    uint32_t file_length = 0;   ///< as the header declares (unpacked, header included)
    uint32_t stored_length = 0;
    int32_t xmin = 0, xmax = 0, ymin = 0, ymax = 0;   ///< the stage, twips
    double frame_rate = 0;
    uint16_t frames = 0;
    std::vector<SwfTag> tags;
    bool tags_complete = false; ///< the list reached an End tag inside the body

    // What the tags say.
    bool has_background = false;
    uint32_t background = 0;    ///< 0xRRGGBB
    bool as3 = false;           ///< FileAttributes: ActionScript 3
    bool use_network = false;   ///< FileAttributes: network access when run locally
    bool has_metadata = false;
    std::string metadata;       ///< the Metadata tag's XML
    std::string title, description;   ///< dc:title, dc:description from it
    std::vector<std::string> frame_labels;
    std::vector<std::string> symbol_classes;   ///< SymbolClass names (the movie's own classes)
    size_t shapes = 0, sprites = 0, texts = 0, fonts = 0, bitmaps = 0, sounds = 0, videos = 0, buttons = 0;
    size_t placements = 0;      ///< PlaceObject* tags
    size_t first_frame_placements = 0;   ///< PlaceObject* before the first ShowFrame
    size_t abc_blocks = 0;      ///< DoABC/DoABC2
    size_t as1_actions = 0;     ///< DoAction/DoInitAction (ActionScript 1/2)

    // The ActionScript 3 constant pools (every DoABC block).
    std::vector<std::string> abc_strings;      ///< the string pool, in order (bounded)
    std::vector<std::string> abc_packages;     ///< package namespaces named, sorted, unique
    bool abc_complete = true;   ///< every block's pools read
};

/// Reads @p d. A movie whose body does not unpack, or whose header is short, is !ok
/// with error; a tag list that runs past the body keeps the tags before it.
SwfMovie read_swf(const uint8_t* d, size_t n);
/// The signature alone: "FWS"/"CWS"/"ZWS" and a version 1..64.
bool is_swf(const uint8_t* d, size_t n);

} // namespace castlemist::format::web
