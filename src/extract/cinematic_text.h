/// @file
/// @brief Limits on CSCN strings after following repeated references.
#pragma once

#include <cstddef>
#include <string>

namespace castlemist::extract {

// Each projection has its own budget. One short list of resources can still
// expand into thousands of copies through visibility steps or repeated loads.
constexpr size_t kMaxCinematicTextUnits = 1 << 20;

class CinematicTextBudget {
public:
    std::wstring copy(const std::wstring& text) {
        if (text.size() > remaining_) {
            remaining_ = 0;
            return L"[text truncated]";
        }
        remaining_ -= text.size();
        return text;
    }

private:
    size_t remaining_ = kMaxCinematicTextUnits;
};

} // namespace castlemist::extract
