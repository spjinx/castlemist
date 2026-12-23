/// @file
/// @brief The index's type sniffer: what one decompressed archive payload is,
///        from its own bytes.
///
/// gw2index stores the answer as `entries.type` (and, for packfiles and raw
/// sounds, `entries.container`); the browser's type filter, the texture gallery
/// and extract_entry()'s DB-first routing read it back. It is a pure function of
/// the bytes, so the index builder, the tests and a real-data census all run
/// exactly this code.
///
/// Signatures that are short or common in other data are only taken with a
/// structure check behind them: MP3 is Layer III frames that chain into more
/// frames of the same version and sample rate (after an ID3v2 tag, if any, that
/// fits the payload), or such a tag and then an ASND packfile whose audio is a
/// whole MP3. Bink and Ogg need the whole header their readers use, a font's
/// table directory must fit the file, a pak's resource table must walk to its end, and text must be valid UTF-8 throughout with no control character
/// (C0, DEL or C1) but tab, line feed, form feed and carriage return.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace castlemist::db {

/// @brief What sniff_payload() decides.
struct Sniff {
    /// One of "empty", "packfile", "texture", "dds", "strs", "riff", "webp", "png",
    /// "jpeg", "exe", "dll", "asnd", "bink", "ogg", "mp3", "woff", "ttf", "eot",
    /// "swf", "pak", "icu", "v8", "text", "binary" (type_names.h names each).
    std::string type;
    /// A packfile's container fourcc (bytes 8-11); a raw `asnd`'s codec, "mp3" or
    /// "ogg" (its byte 8: 1 or 2); otherwise empty.
    std::string container;
};

/// @brief The type of one decompressed payload.
///
/// The checks run in a fixed order, the original ones first in their original
/// order (packfile, the ATEX family, DDS, strs, RIFF, PNG, JPEG, MZ, asnd), so a
/// payload one of those took keeps that type; the newer ones -- WebP inside RIFF,
/// DLL versus EXE inside MZ and the asnd codec refine three of them -- only ever
/// take what was "binary" before (archive_identity.h, parser version 3).
Sniff sniff_payload(std::span<const uint8_t> d);

/// @brief The first four bytes of a payload as the index stores them (`entries.magic`):
///        printable ASCII as it is, any other byte as '.'; empty under four bytes.
std::string payload_magic(std::span<const uint8_t> d);

/// @brief One chunk of a packfile as the index stores it (the `chunks` table).
struct PayloadChunk {
    std::string fourcc;  ///< as payload_magic() spells four bytes
    uint32_t size = 0;   ///< the chunk's size field
    int version = 0;     ///< the 16-bit word that opens the chunk's data
};

/// @brief A packfile payload's chunk table, walked from its header size (bytes 6-7):
///        at most 4096 chunks, stopping at the payload's end. Empty under 12 bytes.
std::vector<PayloadChunk> payload_chunks(std::span<const uint8_t> d);

} // namespace castlemist::db
