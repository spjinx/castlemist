/// @file
/// @brief Numbers, pointers, files and texts anywhere in the content packs, for the readers of this layer.
/// @warning Not a public header -- internal to `src/skillfx/`.
#pragma once

#include "castlemist/skillfx/skill_book.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <optional>
#include <string_view>

namespace castlemist::skillfx::detail {

/// More of anything in one list than this is a wrong pointer, not data.
inline constexpr uint32_t kMost = 512;

/// A place in a pack's content.
struct At {
    size_t pack = 0;
    uint32_t off = 0;
};

/// Reads numbers and pointers anywhere in the packs. The pointers are kept with the object
/// they lie in, so a list outside its owner is read through the object it lies in.
class Reader {
public:
    explicit Reader(const cntc::PackSet& s) : s_(s) {}

    uint32_t u32(At a, uint32_t field) const {
        const std::vector<uint8_t>& c = s_.packs[a.pack].content;
        const uint64_t at = uint64_t(a.off) + field;
        uint32_t v = 0;
        if (at + 4 <= c.size()) std::memcpy(&v, c.data() + at, 4);
        return v;
    }
    uint64_t u64(At a, uint32_t field) const { return u32(a, field) | uint64_t(u32(a, field + 4)) << 32; }
    /// A number, 0 when it is not a sane one.
    float f32(At a, uint32_t field) const {
        const float v = std::bit_cast<float>(u32(a, field));
        return std::isfinite(v) && std::fabs(v) < 1e7f ? v : 0.f;
    }
    std::optional<At> ptr(At a, uint32_t field) const {
        const uint32_t at = a.off + field;
        const cntc::Object* o = around(a.pack, at);
        if (!o) return std::nullopt;
        for (const cntc::Ref& r : o->refs) {
            if (o->begin + r.field != at) continue;
            const auto [pack, object] = s_.resolve(a.pack, r);
            if (!pack || r.target_offset >= pack->content.size()) return std::nullopt;
            return At{size_t(pack - s_.packs.data()), r.target_offset};
        }
        return std::nullopt;
    }
    uint32_t file(At a, uint32_t field) const {
        const uint32_t at = a.off + field;
        const cntc::Object* o = around(a.pack, at);
        if (!o) return 0;
        for (const auto& [f, index] : o->files)
            if (o->begin + f == at) return index < s_.shared_file_refs().size() ? s_.shared_file_refs()[index] : 0;
        return 0;
    }
    /// The object that starts right there.
    const cntc::Object* object(At a) const { return s_.packs[a.pack].object_at(a.off); }
    const cntc::Object* object(std::optional<At> a, uint32_t type) const {
        const cntc::Object* o = a ? object(*a) : nullptr;
        return o && o->type == type ? o : nullptr;
    }
    /// The text of a string slot, "" when there is none.
    std::string_view text(At a, uint32_t field) const {
        const uint32_t at = a.off + field;
        const cntc::Object* o = around(a.pack, at);
        if (o)
            for (const auto& [f, s] : o->strings)
                if (o->begin + f == at) return s;
        return {};
    }
    uint32_t pack_file(At a) const { return s_.packs[a.pack].file_id; }

private:
    const cntc::Object* around(size_t pack, uint32_t at) const {
        const auto& v = s_.packs[pack].objects;
        auto it = std::upper_bound(v.begin(), v.end(), at, [](uint32_t x, const cntc::Object& o) { return x < o.begin; });
        if (it == v.begin()) return nullptr;
        --it;
        return at < it->end ? &*it : nullptr;
    }
    const cntc::PackSet& s_;
};

/// What one effect that is no group says of itself.
SkillPart read_leaf(const Reader& r, At effect);
/// The leaves of an effect, each with the moment and place of @p use.
std::vector<SkillPart> read_effect(const Reader& r, At effect, const SkillPart& use);
/// A skill object (type 64).
BookSkill read_one_skill(const Reader& r, At skill);

}  // namespace castlemist::skillfx::detail
