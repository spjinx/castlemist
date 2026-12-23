/// @file
/// @brief TextPack voices and variants (txtv, txtV) as a text for the shell's text
///        viewer: every record, each under a heading line.
/// @ingroup extract

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::extract {

/// The heading mark of the shell's text viewer (castlemist/ui/shell_text.h
/// kTextHeadingMark): a line starting with it is drawn as a ruled title.
inline constexpr wchar_t kListingHeading = L'\x1E';

/// @brief @p blob's records, one block each: a heading line ("textId 123456"), then
///        what the record holds (the voice id, or each variant voice id), with the line
///        each textId stands for when the string tables are loaded.
///
/// The same checked readers as the classic summary (pf_summary.cpp
/// parse_textpack_summary: text_voices.h, text_variants.h), which shows the first 40
/// records; this shows up to @p max_records and never more than @p max_chars
/// characters, the closing note included. A record is listed whole or not at all:
/// each is built apart, its textIds resolved only while it still fits, and the first
/// one that does not fit ends the listing. The note says how many records were left
/// out. Empty when @p blob is neither a txtv nor a txtV packfile.
/// @param dat_path Gw2.dat, to resolve textIds; "" leaves them unresolved.
/// @param max_chars Below the text viewer's show limit (shell_text.h kTextShowLimit),
///        so the note about the records left out is never cut off itself.
std::wstring textpack_listing(const std::vector<uint8_t>& blob, const std::string& dat_path,
                              size_t max_records = 20000, size_t max_chars = 4000000);

/// The line a textId stands for, or "" (tests hand their own).
using TextIdResolver = std::function<std::wstring(uint32_t)>;
/// As above, resolving textIds with @p resolve.
std::wstring textpack_listing(const std::vector<uint8_t>& blob, const TextIdResolver& resolve,
                              size_t max_records = 20000, size_t max_chars = 4000000);

} // namespace castlemist::extract
