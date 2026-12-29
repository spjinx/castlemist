/// @file
/// @brief The game's own load lists: the ARMF directory and the MFST lists it names.
/// @ingroup format
///
/// Local.dat (the game's own small archive, not Gw2.dat) holds one directory of named groups
/// and one list per group: every file the game loads for a map, for its sounds, for its
/// windows, for a language. This reads those two kinds of file and nothing else. It is not
/// the lower-case `mfst` of the Game Content Portal (portal_manifest.h).
///
/// Ported from upstream: Ridwan Hidayatullah (MIT), commit aa1986f, src/core/asset_manifest.cpp,
/// with the layout from the same author's research note. Written again over a bounded reader,
/// and checked against Local.dat here (docs/research/gw2-load-lists.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format {

/// One file of a list. The game names a file by @ref asset_id, which stays the same over
/// updates, and by @ref file_id, which is the version this list wants.
struct ManifestFile {
    uint32_t asset_id = 0;
    uint32_t file_id = 0;
    uint32_t size = 0;     ///< unpacked bytes
    uint32_t flags = 0;
    bool operator==(const ManifestFile&) const = default;
};

/// A texture and the file that holds its larger picture, both by asset id.
struct ManifestStream {
    uint32_t parent = 0, stream = 0;
    auto operator<=>(const ManifestStream&) const = default;
};

/// One group of the directory.
struct ManifestGroup {
    uint32_t asset_id = 0;   ///< the group's own number
    uint32_t file_id = 0;    ///< its list, in the same archive
    uint32_t size = 0;       ///< unpacked bytes of that list
    uint32_t flags = 0;
    std::string name;        ///< UTF-8: "Global", "MapCanthaKaineng"
    /// A group of one language (the client's test at group flag 8).
    bool language() const { return (flags & 8) != 0; }
};

enum class ManifestRead {
    Ok,
    NotManifest,   ///< another kind of file
    Newer,         ///< the right kind, in a version this reader does not know
    Damaged,       ///< cut short, or a count or pointer that does not fit
};

struct ManifestDirectory {
    ManifestRead status = ManifestRead::NotManifest;
    uint32_t build = 0;
    std::vector<ManifestGroup> groups;
};

struct ManifestList {
    ManifestRead status = ManifestRead::NotManifest;
    uint32_t build = 0;
    uint64_t record_bytes = 0;            ///< what the list itself says its files add up to
    std::vector<ManifestFile> files;
    std::vector<ManifestStream> streams;  ///< sorted, each once
};

/// The most groups and the longest name a directory may have (307 and 25 in December 2026).
inline constexpr size_t kManifestMaxGroups = 4096;
inline constexpr size_t kManifestMaxName = 256;

/// Reads the directory (an ARMF file with an ARMF chunk, version 1).
ManifestDirectory read_manifest_directory(const std::vector<uint8_t>& bytes);
/// Reads one group's list (an ARMF file with an MFST chunk, version 6).
ManifestList read_manifest_list(const std::vector<uint8_t>& bytes);

} // namespace castlemist::format
