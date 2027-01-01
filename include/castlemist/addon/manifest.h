/// @file
/// @brief An add-on's addon.json: what it is called, which files it is for and how it is started.
/// @ingroup addon
///
/// An add-on is a folder with an addon.json and a program of somebody else's. This header reads
/// the one and says whether it fits a file; it starts nothing. docs/addons.md has the fields as a
/// writer of add-ons needs them. Everything here is checked: the file is not ours.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::addon {

/// The number of the contract between Castlemist and an add-on ("addon": 1): the fields of
/// addon.json and request.json and what is read back. A field may be added without a new number.
inline constexpr int kContract = 1;
inline constexpr size_t kManifestLimit = 64 * 1024;
inline constexpr int kSecondsDefault = 30, kSecondsMost = 300;

/// What a file is, for an add-on to choose by.
struct FileFacts {
    std::string type;   ///< as castlemist/db/sniff.h names it: "packfile", "texture", "png", "text", ...
    std::string code;   ///< its four letters: a packfile's kind ("MODL"), else its first four bytes ("ATEX")
};
FileFacts facts_of(std::span<const uint8_t> bytes);

struct Manifest {
    std::string name, version, author, about;
    std::vector<std::string> files;     ///< "for": four-letter codes, file types, or "*"
    std::string program;                ///< "run": a file in the add-on's folder, with '/' between folders
    std::string with;                   ///< "python", "node", "java" or "dotnet"; "" for an .exe
    std::vector<std::string> args;
    int seconds = kSecondsDefault;
    std::vector<std::string> unknown;   ///< fields this version does not know; they change nothing
};

/// Reads an addon.json. Without a manifest, @p error says what is wrong in one plain sentence.
std::optional<Manifest> read_manifest(std::string_view json, std::string& error);

bool fits(const Manifest& m, const FileFacts& file);
/// "AMAT, MODL"; "every file".
std::string files_text(const Manifest& m);

/// Whether @p path names a file inside the folder it is relative to: no drive, no "..", no name
/// Windows reads as something else.
bool stays_inside(std::string_view path);

} // namespace castlemist::addon
