/// @file
/// @brief Text and JSON that somebody else may have written: the checks the stores share.
///
/// @warning Not a public header -- internal to `src/character/`.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace castlemist::character {

/// @p text as one line: no line breaks and other control characters, no marks that turn the
/// direction of a line, one space at most between words, at most @p most letters.
inline std::string one_line(std::string_view text, size_t most) {
    std::string out;
    size_t letters = 0;
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        const size_t n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 0;   // 0: not the start of a letter
        if (!n || i + n > text.size()) {
            ++i;
            continue;
        }
        const std::string_view letter = text.substr(i, n);
        i += n;
        // Control characters, the C1 ones too, and the marks that turn the direction of a line.
        const bool turn = letter >= "\xE2\x80\xA8" && letter <= "\xE2\x80\xAE";
        const bool turn2 = letter >= "\xE2\x81\xA6" && letter <= "\xE2\x81\xA9";
        if (c < 0x20 || c == 0x7F || (n == 2 && c == 0xC2 && static_cast<unsigned char>(letter[1]) < 0xA0) || (n == 3 && (turn || turn2))) {
            if (!out.empty() && out.back() != ' ') out += ' ', ++letters;
            continue;
        }
        if (letter == " " && (out.empty() || out.back() == ' ')) continue;
        if (++letters > most) break;
        out += letter;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

/// More than 32 lists and objects inside each other: nothing of ours, and the reader would go as deep.
inline bool too_deep(std::string_view s) {
    int depth = 0;
    bool in_text = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (in_text) {
            if (c == '\\') ++i;
            else if (c == '"') in_text = false;
        } else if (c == '"') {
            in_text = true;
        } else if (c == '[' || c == '{') {
            if (++depth > 32) return true;
        } else if (c == ']' || c == '}') {
            --depth;
        }
    }
    return false;
}

} // namespace castlemist::character
