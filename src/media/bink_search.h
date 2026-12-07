// bink_search.h -- where the Bink runtime loader looks, for tests (private to the media layer).
//
// After GW2_BINK_DLL the loader (video_player.cpp, load_runtime()) searches a list of
// roots, each with bink2w64.dll and dumps\binaries\bink2w64.dll up to three folders up:
// by default the executable's folder and the working directory. A test that must not
// find a real runtime on disk (the data-free gate, the missing-path case) replaces them
// with an isolated folder, or with none at all.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace castlemist::vid::detail {

/// Replaces the search roots (std::nullopt restores the default: the executable's folder
/// and the working directory). An empty list searches nothing after GW2_BINK_DLL. Drops
/// any loaded runtime, so the next query searches again.
void set_search_roots(std::optional<std::vector<std::wstring>> roots);

/// The roots set by set_search_roots(), or std::nullopt for the default.
const std::optional<std::vector<std::wstring>>& search_roots();

} // namespace castlemist::vid::detail
