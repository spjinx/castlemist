/// @file
/// @brief long_path(): the extended-length form of a path past MAX_PATH.
/// @ingroup core
///
/// Win32 file APIs stop at 260 characters unless the process is long-path aware
/// *and* the LongPathsEnabled registry switch is on. An extended-length path
/// (`\?\C:\...`, backslashes only, absolute) works without either. Moved here
/// from exportgltf/long_path.h (C2 item 3) so the shared atomic writer
/// (core/write_atomic.h) and every layer above core can use it.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace castlemist::core {

/// Below this many characters a path is used as it is (MAX_PATH 260 less the
/// 12 a directory must leave for an 8.3 file name).
inline constexpr size_t kLongPathAt = 248;

/// @p p unchanged when short; else `\?\` + its absolute form with backslashes
/// (a UNC path becomes `\?\UNC\server\share\...`). Not for display: callers
/// keep reporting the plain path.
/// @p always: prefix a short path too (for a walk whose children may be long).
inline std::filesystem::path long_path(const std::filesystem::path& p, bool always = false) {
#ifdef _WIN32
    if (p.native().rfind(L"\\\\?\\", 0) == 0) return p;
    if (!always && p.is_absolute() && p.native().size() < kLongPathAt) return p;
    std::error_code ec;
    std::filesystem::path a = std::filesystem::absolute(p, ec);
    if (ec || (!always && a.native().size() < kLongPathAt)) return p;
    a.make_preferred();
    std::wstring w = a.lexically_normal().native();
    while (w.size() > 3 && w.back() == L'\\') w.pop_back();   // no trailing separator after a name
    if (!always && w.size() < kLongPathAt) return std::filesystem::path(w);
    if (w.rfind(L"\\\\", 0) == 0) return std::filesystem::path(L"\\\\?\\UNC\\" + w.substr(2));
    return std::filesystem::path(L"\\\\?\\" + w);
#else
    (void)always;
    return p;
#endif
}

/// create_directories that also works past MAX_PATH: the levels that exist or
/// are short are made as usual, the rest one at a time through long_path().
inline bool make_dirs(const std::filesystem::path& p, std::error_code& ec) {
    namespace fs = std::filesystem;
    ec.clear();
    fs::path a = fs::absolute(p, ec);
    if (ec) return false;
#ifdef _WIN32
    // On a drive that is not there libstdc++ says "Filename too long".
    if (a.has_root_directory() && a.root_name().native().size() == 2 && !fs::exists(a.root_path(), ec)) {
        ec = std::error_code(15, std::system_category());   // ERROR_INVALID_DRIVE
        return false;
    }
    ec.clear();
#endif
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

/// @p p as UTF-8, for a message.
inline std::string path_text(const std::filesystem::path& p) {
    const std::u8string t = p.generic_u8string();
    return {t.begin(), t.end()};
}

} // namespace castlemist::core
