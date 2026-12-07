/// @file
/// @brief Paths past MAX_PATH for the export writers (world export review I4).
///
/// Win32 file APIs stop at 260 characters unless the process is long-path aware
/// *and* the LongPathsEnabled registry switch is on. An extended-length path
/// (`\\?\C:\...`, backslashes only, absolute) works without either, so every
/// writer that may land deep (a world export under a Unity project's Assets/)
/// opens its files through long_path(). Measured with this toolchain (MinGW
/// libstdc++, 2026-10-15): ofstream, ifstream, rename, status, exists and
/// create_directory accept the prefixed form; create_directories and remove_all
/// do not (they walk the prefix as path elements and fail or loop), and
/// symlink_status / remove fail past 260 characters even when prefixed. So
/// make_dirs() creates the missing levels one at a time, and walk_files() /
/// remove_tree() go through Win32 directly (long_path.cpp).
/// @ingroup exportgltf
#pragma once

#include "castlemist/core/long_path.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

namespace castlemist::exportgltf {

/// long_path() and kLongPathAt live in core (core/long_path.h) since C2 item 3,
/// so the shared atomic writer below exportgltf can use them.
using core::kLongPathAt;
using core::long_path;

/// create_directories that also works past MAX_PATH: the levels that exist or
/// are short are made as usual, the rest one at a time through long_path().
inline bool make_dirs(const std::filesystem::path& p, std::error_code& ec) {
    namespace fs = std::filesystem;
    ec.clear();
    fs::path a = fs::absolute(p, ec);
    if (ec) return false;
    if (a.native().size() < kLongPathAt) {
        fs::create_directories(p, ec);
        return !ec;
    }
    a = a.lexically_normal();
    fs::path cur;
    std::vector<fs::path> tail;
    for (const fs::path& part : a) {
        if (part.empty()) continue;
        if (tail.empty() && (cur / part).native().size() < kLongPathAt) cur /= part;
        else tail.push_back(part);
    }
    if (!cur.empty()) {
        fs::create_directories(cur, ec);   // false with no error when it exists
        if (ec) return false;
    }
    for (const fs::path& part : tail) {
        cur /= part;
        const fs::path lp = long_path(cur);
        std::error_code e2;
        if (fs::is_directory(lp, e2)) continue;
        fs::create_directory(lp, ec);
        if (ec) return false;
    }
    return true;
}

/// Every regular file under @p dir (any depth): fn(path, bytes), the path in
/// extended-length form. Reparse points (junctions, symlinks) are not followed.
/// False (with @p ec) when a directory could not be listed. long_path.cpp: Win32
/// FindFirstFileW, because libstdc++'s status / symlink_status / remove fail on
/// some prefixed paths past MAX_PATH (measured: "No such file or directory").
bool walk_files(const std::filesystem::path& dir, std::error_code& ec,
                const std::function<void(const std::filesystem::path&, uint64_t)>& fn);

/// remove_all that also works past MAX_PATH: children first, each through its
/// extended-length path; a reparse point is removed itself, never followed.
/// Each child's attributes are read again just before it is deleted or
/// descended into, so a folder swapped for a junction after the listing is
/// unlinked, not followed. That narrows the race but does not close it: a
/// swap between that re-check and the delete is still followed (path-based
/// Win32 calls; the skybox export uses handle-relative I/O instead).
/// True when nothing is left (or nothing was there).
bool remove_tree(const std::filesystem::path& p, std::error_code& ec);

/// What is at a path, without following a link.
enum class EntryKind { None, File, Directory, Link, Error };

/// The kind of @p p, past MAX_PATH too; a reparse point (symlink, junction)
/// is Link and is never followed. Error (with @p ec) when it cannot be read.
EntryKind entry_kind(const std::filesystem::path& p, std::error_code& ec);

/// The entries of folder @p dir (not "." or ".."), each as @p dir's
/// extended-length path plus its name. False (with @p ec) when it cannot be
/// listed. Use this, not std::filesystem::directory_iterator, for a folder
/// that may be past MAX_PATH: with this toolchain (MinGW libstdc++, GCC 16.1,
/// measured 2026-12-04, B02-F01) directory_iterator over an extended-length
/// path of 260+ characters lists the *current* folder's entry names joined
/// onto @p dir (paths that do not exist), not @p dir's own entries, and
/// reports no error. Win32 FindFirstFileExW (long_path.cpp).
bool list_entries(const std::filesystem::path& dir, std::vector<std::filesystem::path>& out, std::error_code& ec);

/// One entry list_entries() found, with what the listing said it is.
struct DirEntry {
    std::filesystem::path path;   ///< @p dir's extended-length path plus the name
    EntryKind kind = EntryKind::File;   ///< File, Directory or Link (a reparse point)
    uint64_t size = 0;            ///< bytes, for a File
};

/// list_entries() with each entry's kind and size, from the same listing.
bool list_entries(const std::filesystem::path& dir, std::vector<DirEntry>& out, std::error_code& ec);

} // namespace castlemist::exportgltf
