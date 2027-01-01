/// @file
/// @brief The add-ons a user has: the folders, the switch of each, and the fingerprint that
///        switches one off again when its files change.
/// @ingroup addon
///
/// Every add-on is off until the user switches it on. The switch is kept with a SHA-256 over all
/// files of the add-on's folder (names, sizes and contents), not over addon.json and the program
/// alone: a script may load another file beside it. run() (castlemist/addon/run.h) checks the
/// fingerprint again on the very copy it starts.
///
/// Links are never followed: a folder with one in it is not an add-on.

#pragma once

#include "castlemist/addon/manifest.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::addon {

inline constexpr size_t kFolderFilesMost = 1000;
inline constexpr uint64_t kFolderBytesMost = 200ull * 1024 * 1024;

/// The fingerprint of @p folder as 64 hex digits; "" with @p error when it cannot be made: a link,
/// too many files, too large, a file that does not read. @p copy_to: also writes a copy there, of
/// exactly the bytes the fingerprint is of; it must not exist yet.
std::string fingerprint(const std::filesystem::path& folder, std::string& error, const std::filesystem::path& copy_to = {});

/// Which add-ons are on: a small JSON file with a fingerprint by folder name.
class Switches {
public:
    /// A file that is not there or does not read means: everything is off.
    explicit Switches(std::filesystem::path file);
    /// The fingerprint @p id was switched on with, or "".
    std::string on_with(const std::string& id) const;
    /// @p fingerprint "" switches it off. False with @p error when it could not be saved: then
    /// nothing changed.
    bool set(const std::string& id, const std::string& fingerprint, std::string& error);

private:
    std::filesystem::path file_;
    std::map<std::string, std::string> on_;
};

enum class State {
    Broken,    ///< cannot be used: Listed::why
    Off,
    On,
    Changed,   ///< was on, and its files are others now: off until it is switched on again
};

struct Listed {
    std::string id;                    ///< the folder's name (UTF-8)
    std::filesystem::path folder;
    std::optional<Manifest> manifest;  ///< not for one whose addon.json does not read
    State state = State::Off;
    std::string why;                   ///< for Broken and Changed: one plain sentence
};

/// One add-on's folder. @p switches null: it is never on. The fingerprint is made only for one
/// that was switched on.
Listed look_at(const std::filesystem::path& folder, const Switches* switches);
/// Every folder in @p root, by name. A root that is not there has none.
std::vector<Listed> list_addons(const std::filesystem::path& root, const Switches& switches);

/// @name Files somebody else wrote
/// @{
/// Deletes @p folder and all in it. A link in it is removed, never what it points at. True when
/// it is gone.
bool remove_tree(const std::filesystem::path& folder);
struct TreeSize {
    uint64_t bytes = 0;
    size_t files = 0;
};
/// What @p folder holds, without following links; stops counting at @p most_files.
TreeSize tree_size(const std::filesystem::path& folder, size_t most_files);
/// Reads the file @p name of @p folder: a plain file that lies there, no link of any kind, at most
/// @p most bytes. False with @p why, a few words.
bool read_plain_file(const std::filesystem::path& folder, const std::filesystem::path& name, uint64_t most,
                     std::vector<uint8_t>& out, std::string& why);
/// @}

} // namespace castlemist::addon
