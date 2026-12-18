/// @file
/// @brief The txtv voice map, read with every bound checked (see text_voices.h).

#include "castlemist/format/text_voices.h"

#include "castlemist/core/packfile.h"

#include <cstring>

namespace castlemist::txtv {

bool read(const std::vector<uint8_t>& d, std::vector<TextVoice>& out) {
    castlemist::core::PackfileHeader h;
    if (!castlemist::core::read_header(d, h)) return false;
    for (const castlemist::core::PackfileChunk& c : castlemist::core::chunks(d)) {
        if (std::memcmp(c.name, "txtv", 4) != 0) continue;
        // The chunk, then its root (one array_ptr), must lie inside the blob.
        if (c.offset > d.size() || d.size() - c.offset < 8 || c.size > d.size() - c.offset - 8) return false;
        const size_t end = c.offset + 8 + c.size;
        const size_t root = c.offset + 16;
        const size_t aps = 4 + size_t(h.pointer_size);
        if (root > end || end - root < aps) return false;
        castlemist::core::PackfileReader r(d, h.pointer_size);
        const uint32_t cnt = r.u32(root);
        if (cnt == 0) return true;
        // The target, checked against the chunk before it is computed: [root, end].
        const size_t field = root + 4;
        const int64_t rel = r.sptr(field);
        size_t first = 0;
        if (rel > 0 && uint64_t(rel) <= uint64_t(end - field)) first = field + size_t(rel);
        else if (rel < 0 && rel != INT64_MIN && uint64_t(-rel) <= uint64_t(field - root)) first = field - size_t(-rel);
        else return false;
        if (cnt > (end - first) / 8) return false;          // {dword textId; dword voiceId}
        std::vector<TextVoice> rows;
        rows.reserve(cnt);                                    // bounded by the chunk: cnt * 8 <= end - first
        for (uint32_t i = 0; i < cnt; ++i)
            rows.push_back({r.u32(first + size_t(i) * 8), r.u32(first + size_t(i) * 8 + 4)});
        out.insert(out.end(), rows.begin(), rows.end());
        return true;
    }
    return false;
}

} // namespace castlemist::txtv
