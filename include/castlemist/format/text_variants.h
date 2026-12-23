#ifndef CASTLEMIST_FORMAT_TEXT_VARIANTS_H
#define CASTLEMIST_FORMAT_TEXT_VARIANTS_H

// The txtV variant map (TextPackVariants, chunk "vari": {textId, variantVoiceIds[]}[]),
// read with every bound checked, as text_voices.h reads txtv.
//
// Callers: the shell's TextPack listing (extract/textpack_listing.cpp) and the classic
// summary (pf_summary.cpp), which used to follow the declared counts and pointers
// without comparing them with the chunk.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace castlemist::txtvari {

/// One record, checked: its textId, and where its variant voiceIds lie in the blob.
/// The ids themselves are read on demand (variant_id), so records that share one
/// variant array cost nothing more than records that do not.
struct VariantRecord {
    uint32_t text_id = 0;
    uint32_t count = 0;    ///< variant voiceIds; all of them inside the chunk
    size_t first = 0;      ///< blob offset of the first one (dwords)
};

/// @brief Append the records of the first vari chunk of a txtV packfile @p blob to
///        @p out, in file order.
///
/// The chunk must lie inside @p blob, its root (one array_ptr) inside the chunk, the
/// record array ({dword; array_ptr}, so 12 or 16 bytes a record: an array_ptr is a dword
/// count and a 4- or 8-byte pointer) inside the chunk, and
/// each record's variant array (dwords) inside the chunk. Every pointer is compared
/// with the room on its side before it is applied, and every count with the room its
/// elements need. Only the records are stored (bounded by the chunk: one per 12 or 16
/// bytes of it), never the variant arrays.
/// @return false (and @p out untouched) when @p blob is not a txtV packfile with a vari
///         chunk that reads.
bool read(const std::vector<uint8_t>& blob, std::vector<VariantRecord>& out);

/// Variant @p k (< r.count) of a record read() returned from the same @p blob.
uint32_t variant_id(const std::vector<uint8_t>& blob, const VariantRecord& r, uint32_t k);

} // namespace castlemist::txtvari

#endif // CASTLEMIST_FORMAT_TEXT_VARIANTS_H
