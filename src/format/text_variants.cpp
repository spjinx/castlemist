/// @file
/// @brief The txtV variant map, read with every bound checked (see text_variants.h).

#include "castlemist/format/text_variants.h"

#include "castlemist/core/packfile.h"

#include <cstring>

namespace castlemist::txtvari {
namespace {

// The target of the self-relative pointer at @p field, when it lands in [lo, end]:
// the displacement is compared with the room on its side before it is added.
bool target(const castlemist::core::PackfileReader& r, size_t field, size_t lo, size_t end, size_t& out) {
    const int64_t rel = r.sptr(field);
    if (rel > 0 && uint64_t(rel) <= uint64_t(end - field)) out = field + size_t(rel);
    else if (rel < 0 && rel != INT64_MIN && uint64_t(-rel) <= uint64_t(field - lo)) out = field - size_t(-rel);
    else return false;
    return true;
}

} // namespace

bool read(const std::vector<uint8_t>& d, std::vector<VariantRecord>& out) {
    castlemist::core::PackfileHeader h;
    if (!castlemist::core::is_packfile(d, "txtV") || !castlemist::core::read_header(d, h)) return false;
    for (const castlemist::core::PackfileChunk& c : castlemist::core::chunks(d)) {
        if (std::memcmp(c.name, "vari", 4) != 0) continue;
        if (c.offset > d.size() || d.size() - c.offset < 8 || c.size > d.size() - c.offset - 8) return false;
        const size_t end = c.offset + 8 + c.size;
        const size_t root = c.offset + 16;
        castlemist::core::PackfileReader r(d, h.pointer_size);
        const size_t aps = r.array_ptr_size();
        if (root > end || end - root < aps) return false;
        const uint32_t cnt = r.u32(root);
        if (cnt == 0) return true;
        size_t first = 0;
        if (!target(r, root + 4, root, end, first)) return false;
        const size_t stride = 4 + aps;   // {dword textId; array_ptr variantVoiceIds}
        if (first > end || cnt > (end - first) / stride) return false;
        std::vector<VariantRecord> rows;
        rows.reserve(cnt);   // bounded by the chunk: cnt * stride <= end - first
        for (uint32_t i = 0; i < cnt; ++i) {
            const size_t e = first + size_t(i) * stride;
            VariantRecord row;
            row.text_id = r.u32(e);
            row.count = r.u32(e + 4);
            // Checked here, read later: records may share one array, so copying each
            // would multiply what one array costs.
            if (row.count) {
                if (!target(r, e + 8, root, end, row.first) || row.first > end || row.count > (end - row.first) / 4)
                    return false;
            }
            rows.push_back(row);
        }
        out.insert(out.end(), rows.begin(), rows.end());
        return true;
    }
    return false;
}

uint32_t variant_id(const std::vector<uint8_t>& blob, const VariantRecord& r, uint32_t k) {
    if (k >= r.count || r.first > blob.size() || (blob.size() - r.first) / 4 <= k) return 0;
    const size_t at = r.first + size_t(k) * 4;
    return uint32_t(blob[at]) | uint32_t(blob[at + 1]) << 8 | uint32_t(blob[at + 2]) << 16 | uint32_t(blob[at + 3]) << 24;
}

} // namespace castlemist::txtvari
