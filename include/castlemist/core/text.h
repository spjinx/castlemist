/// @file
/// @brief Narrow/wide conversion, byte-buffer sniffing and small display formatters.
/// @ingroup core

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::core {

/// @addtogroup core
/// @{

/// @brief Convert UTF-16 to the process ANSI code page (for `char` APIs and file paths). In
///        castlemist.exe that is UTF-8 (castlemist.manifest), so every path has a spelling.
std::string to_ansi(const std::wstring& wide);
/// Decodes a path from the Windows code page used by the native archive reader.
std::wstring from_ansi(const std::string& narrow);

/// @brief Widen a 7-bit ASCII string. Bytes >= 0x80 are copied verbatim.
std::wstring from_ascii(const std::string& ascii);

/// @brief The code page of old Windows text (Western 1252, Japanese 932, ...): the system language's,
///        also in a program whose manifest makes its own ANSI code page UTF-8.
unsigned text_code_page();

/// @brief Convert UTF-8 to UTF-16, falling back to text_code_page().
/// @param data      Raw bytes.
/// @param max_bytes Cap, so a 100 MB entry cannot be pushed into an edit control.
///
/// GW2 text entries are not tagged with an encoding. UTF-8 is tried strictly
/// (`MB_ERR_INVALID_CHARS`); only if that rejects the buffer is it re-read as
/// ANSI, which cannot fail and therefore must never be tried first.
std::wstring bytes_to_wide(const std::vector<uint8_t>& data, size_t max_bytes = 1u << 22);

/// @brief A display label from a UTF-8 string, safe to hand to a fixed-size UI field.
/// @param utf8      Name as stored (GW2 names are not guaranteed to be valid UTF-8).
/// @param max_chars Most UTF-16 units the label may hold. A longer name keeps its first
///                  `max_chars - 1` units and ends in an ellipsis (U+2026); a surrogate
///                  pair is never split. 0 returns an empty label.
/// @param fallback  Used, under the same limit, when @p utf8 is empty or not valid
///                  UTF-8 (strict conversion: `MB_ERR_INVALID_CHARS`).
///
/// The conversion is checked: the result is always complete and terminated, never a
/// partly written buffer.
std::wstring utf8_label(std::string_view utf8, size_t max_chars, std::wstring_view fallback);

/// @brief A UTF-8 text as a window shows it: without its soft hyphens (U+00AD), marks for where a word
///        may be split. Slint would draw them. Copies and exports keep the text as it is stored.
std::string without_soft_hyphens(std::string_view utf8);

/// @brief Heuristic: does @p data look like human-readable text rather than a binary blob?
///
/// Samples the first @p sample_bytes and requires >= 95% of them to be tab,
/// CR, LF, printable ASCII or >= 0x80. Deliberately permissive about high
/// bytes so UTF-8 and Latin-1 both pass.
bool looks_like_text(const std::vector<uint8_t>& data, size_t sample_bytes = 4096);

/// @brief Format @p seconds as `m:ss` for the audio/video transport labels.
std::wstring format_mmss(double seconds);

/// @brief Loudspeaker layout label for a channel count ("Mono", "Stereo", "5.1", ...).
const wchar_t* channel_layout_name(unsigned channels) noexcept;

/// @brief Format a byte count as `1.2 MB` / `345 KB` / `78 B`.
std::wstring format_bytes(uint64_t bytes);

/// @}

} // namespace castlemist::core
