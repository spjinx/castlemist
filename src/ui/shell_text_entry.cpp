/// @file
/// @brief The text viewer's bridge to the classic pane and its byte decoding
///        (castlemist/ui/shell_text.h: text_entry, text_document_from_bytes).

#include "castlemist/ui/shell_text.h"

#include <algorithm>
#include <climits>
#include <string_view>

#include <windows.h>

#include "detail/app_state.h"

#include "castlemist/core/packfile.h"
#include "castlemist/core/text.h"
#include "castlemist/extract/textpack_listing.h"

namespace castlemist::ui::shell {

std::shared_ptr<const TextDocument> text_document_from_bytes(const std::vector<uint8_t>& bytes,
                                                             const TextOptions& options) {
    std::string_view v(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    // A UTF-8 byte order mark says what the text is: read as UTF-8 whatever follows,
    // a malformed sequence becoming U+FFFD (TextDocument::build), never as ANSI (where
    // the mark itself would come back as three stray characters).
    const bool marked = v.size() >= 3 && v.substr(0, 3) == "\xEF\xBB\xBF";
    if (marked) v.remove_prefix(3);
    if (v.empty()) return TextDocument::build(std::string_view(), options);
    // Strict UTF-8, as bytes_to_wide tries it first (a count only: nothing allocated).
    const bool utf8 = marked || (v.size() <= static_cast<size_t>(INT_MAX) &&
                                 MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, v.data(),
                                                     static_cast<int>(v.size()), nullptr, 0) > 0);
    if (utf8) return TextDocument::build(v, options);
    // The ANSI code page, as the classic preview reads it: a megabyte at a time, so
    // only the characters shown are ever held, however long the file.
    constexpr size_t kPiece = size_t{1} << 20;
    size_t pos = 0;
    const UINT page = castlemist::core::text_code_page();
    const bool utf8_acp = page == CP_UTF8;
    return TextDocument::build_pieces(
        [&](std::wstring& out) {
            if (pos >= v.size()) return false;
            size_t n = std::min(kPiece, v.size() - pos);
            if (pos + n < v.size()) {
                if (utf8_acp) {
                    // UTF-8 as the code page (malformed text lands here): a character
                    // cut at the piece's end goes whole into the next one.
                    n = utf8_piece_end(v.substr(pos), n);
                } else {
                    // Never split a double-byte character between two pieces.
                    size_t k = 0;
                    while (k < n) k += IsDBCSLeadByteEx(page, static_cast<BYTE>(v[pos + k])) ? 2 : 1;
                    if (k > n) --n;
                }
            }
            const int need = MultiByteToWideChar(page, 0, v.data() + pos, static_cast<int>(n), nullptr, 0);
            out.assign(static_cast<size_t>(need > 0 ? need : 0), L'\0');
            if (need > 0) MultiByteToWideChar(page, 0, v.data() + pos, static_cast<int>(n), out.data(), need);
            pos += n;
            return true;
        },
        options);
}

TextEntry text_entry() {
    TextEntry out;
    if (!g_app || !g_app->has_loaded_entry) return out;
    const ExtractedEntry& e = g_app->current_entry();
    out.is_text = e.kind == PreviewKind::Text;
    out.base = g_app->current_mft_index + 1;
    if (!out.is_text) return out;
    // The extractor's own last resort (entry_extractor.cpp): printable bytes are shown
    // as they are. Anything else of kind Text is a summary it wrote.
    out.raw = castlemist::core::looks_like_text(e.decompressed);
    out.textpack = !out.raw && (castlemist::core::is_packfile(e.decompressed, "txtv") ||
                                castlemist::core::is_packfile(e.decompressed, "txtV") ||
                                castlemist::core::is_packfile(e.decompressed, "txtm"));
    if (out.raw || out.textpack)
        out.bytes = e.decompressed;
    if (!out.raw)
        out.summary = e.text_preview;
    if (out.textpack)
        out.dat_path = g_app->data_gw2.file_info.file_path;
    return out;
}

std::wstring text_entry_listing(const TextEntry& e) {
    if (!e.textpack) return {};
    return castlemist::extract::textpack_listing(e.bytes, e.dat_path);
}

} // namespace castlemist::ui::shell
