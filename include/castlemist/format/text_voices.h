#ifndef CASTLEMIST_FORMAT_TEXT_VOICES_H
#define CASTLEMIST_FORMAT_TEXT_VOICES_H

// The txtv voice map (TextPackVoices: {textId, voiceId}[]), read with every bound checked.
//
// One reader for every caller: the browser's voice-to-text links (extract), the txtv
// preview, and gw2dat_cli's text-voices, text-lines and audio-bank-census (review R46b
// M7: the CLI used to reserve and iterate the declared count without checking it).

#include <cstdint>
#include <vector>

namespace castlemist::txtv {

/// One row of the map, as the file stores it.
struct TextVoice {
    uint32_t text_id = 0;
    uint32_t voice_id = 0;
};

/// @brief Append the rows of the first txtv chunk in @p blob to @p out, in file order.
///
/// The chunk must lie inside @p blob, its root (one array_ptr) inside the chunk, and the
/// row array inside the chunk; the pointer is compared with the room on its side before
/// it is applied, so no displacement can overflow. Only then is anything reserved or
/// appended, so a declared count never costs more than the chunk holds.
/// @return false (and @p out untouched) when @p blob is not a packfile with a txtv chunk
///         that reads.
bool read(const std::vector<uint8_t>& blob, std::vector<TextVoice>& out);

} // namespace castlemist::txtv

#endif // CASTLEMIST_FORMAT_TEXT_VOICES_H
