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

} // namespace castlemist::core
