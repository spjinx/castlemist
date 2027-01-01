/// @file
/// @brief Small text helpers of All chat links.
#pragma once

#include "app_state.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>

// A namespace of its own: other files have private helpers with the same names.
namespace castlemist::ui::shell::link_words {

inline std::string lower(std::string_view s) {
    std::string out(s);
    if (std::ranges::all_of(s, [](char c) { return static_cast<unsigned char>(c) < 0x80; })) {
        for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }
    std::wstring w = utf8_to_wide(out);
    if (!w.empty()) CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
    return wide_to_utf8(w);
}

inline std::string trimmed(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

inline std::optional<uint32_t> number(const std::string& s) {
    if (s.empty() || s.size() > 9 || !std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
    return static_cast<uint32_t>(std::stoul(s));
}

} // namespace castlemist::ui::shell::link_words
