/// @file
/// @brief One content pack, every field by the place it lies at: for lists that start behind an
///        object's own fields, or that run over a row of objects.
///
/// Private to the format layer.
#pragma once

#include "content_pack_view.h"

namespace castlemist::cschema {

class PlacedPack {
public:
    PlacedPack(const Pack& pack, uint32_t number) : view(pack), number_(number) {
        for (uint32_t i = 0; i < view.rows().size(); ++i) starts_.emplace_back(view.rows()[i].offset, i);
        std::ranges::sort(starts_);
    }
    uint32_t u32(Ref r, uint32_t at) const {
        const auto p = place(r, at);
        return p ? view.u32(p->first, p->second) : 0;
    }
    Ref link(Ref r, uint32_t at) const {
        const auto p = place(r, at);
        return p ? view.link(p->first, p->second) : kNoRef;
    }
    uint32_t file(Ref r, uint32_t at) const {
        const auto p = place(r, at);
        return p ? view.file(p->first, p->second) : 0;
    }
    /// @p n as the length of @p list: 0 when the list lies elsewhere or none can be that long.
    uint32_t count(Ref list, uint32_t n) const { return list != kNoRef && list >> 32 == number_ && n <= kMaxList ? n : 0; }
    /// The pointers of a list, one every @p stride bytes; kNoRef for an empty place.
    std::vector<Ref> links(Ref list, uint32_t n, uint32_t stride) const {
        std::vector<Ref> out;
        n = count(list, n);
        for (uint32_t i = 0; i < n; ++i) out.push_back(link(list, i * stride));
        return out;
    }

    const Pack& view;

private:
    std::optional<std::pair<uint32_t, uint32_t>> place(Ref r, uint32_t at) const {
        if (r == kNoRef || r >> 32 != number_) return std::nullopt;
        const uint32_t to = static_cast<uint32_t>(r) + at;
        const auto owner = std::upper_bound(starts_.begin(), starts_.end(), std::pair{to, UINT32_MAX});
        if (owner == starts_.begin()) return std::nullopt;
        const auto& [first, row] = *(owner - 1);
        return std::pair{row, to - first};
    }
    uint32_t number_ = 0;
    std::vector<std::pair<uint32_t, uint32_t>> starts_;   ///< first byte, row
};

} // namespace castlemist::cschema
