/// @file
/// @brief Following the links between the content packs' objects: what the readers of single
///        content types share (map_markers.cpp, map_pictures.cpp). Internal to src/format/.
#pragma once

#include "castlemist/format/map_markers.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::format::links {

namespace cntc = castlemist::cntc;

inline std::string utf8(const std::wstring& w) {
    const int n = w.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

using Object = MarkerPack::Object;

/// An object and the pack it is in, whose number its own links start from.
struct At {
    size_t pack = 0;
    const Object* o = nullptr;
    explicit operator bool() const { return o != nullptr; }
    bool operator<(const At& b) const { return std::less<>()(o, b.o); }
};

inline uint32_t u32(const Object& o, size_t at) {
    uint32_t v = 0;
    if (at + 4 <= o.bytes.size()) std::memcpy(&v, o.bytes.data() + at, 4);
    return v;
}
inline float f32(const Object& o, size_t at) {
    float v = std::numeric_limits<float>::quiet_NaN();
    if (at + 4 <= o.bytes.size()) std::memcpy(&v, o.bytes.data() + at, 4);
    return v;
}

struct Packs {
    std::vector<MarkerPack> list;
    size_t root = 0;   ///< the pack with the file table: links between packs count from it

    explicit Packs(std::vector<MarkerPack> packs) : list(std::move(packs)) {
        std::stable_sort(list.begin(), list.end(), [](const MarkerPack& a, const MarkerPack& b) { return a.file_id < b.file_id; });
        while (root < list.size() && list[root].file_refs.empty()) ++root;
    }
    bool usable() const { return root < list.size(); }

    const cntc::Ref* ref(const Object& o, uint32_t field) const {
        const auto it = std::lower_bound(o.refs.begin(), o.refs.end(), field, [](const cntc::Ref& r, uint32_t f) { return r.field < f; });
        return it != o.refs.end() && it->field == field ? &*it : nullptr;
    }
    /// The object the pointer at @p field names, when it is one of type @p type.
    At follow(const At& a, uint32_t field, uint32_t type) const {
        const cntc::Ref* r = a ? ref(*a.o, field) : nullptr;
        if (!r) return {};
        if (r->external && r->target_file_index >= list.size() - root) return {};
        const size_t pack = r->external ? root + r->target_file_index : a.pack;
        const std::vector<Object>& in = list[pack].objects;
        const auto it = std::lower_bound(in.begin(), in.end(), r->target_offset, [](const Object& o, uint32_t b) { return o.begin < b; });
        return it != in.end() && it->begin == r->target_offset && it->type == type ? At{pack, &*it} : At{};
    }
    /// The array at @p field ({pointer, count}): where in the object it starts, when @p each bytes
    /// per entry fit. An object's arrays lie in its own bytes.
    size_t array(const Object& o, uint32_t field, size_t each, uint32_t& count) const {
        count = 0;
        const cntc::Ref* r = ref(o, field);
        if (!r || r->external || r->target_offset < o.begin) return 0;
        const size_t at = r->target_offset - o.begin;
        const uint32_t n = u32(o, field + 8);
        if (at > o.bytes.size() || (o.bytes.size() - at) / each < n) return 0;
        count = n;
        return at;
    }
    /// The first file an object uses.
    uint32_t file(const Object& o) const {
        const std::vector<uint32_t>& refs = list[root].file_refs;
        return !o.files.empty() && o.files.front().second < refs.size() ? refs[o.files.front().second] : 0;
    }
    uint32_t file_at(const Object& o, uint32_t field) const {
        const std::vector<uint32_t>& refs = list[root].file_refs;
        for (const auto& [f, i] : o.files)
            if (f == field && i < refs.size()) return refs[i];
        return 0;
    }
};

/// The objects of @p pack whose type is @p needed.
inline MarkerPack part_of(cntc::Pack&& pack, bool (*needed)(uint32_t type)) {
    MarkerPack out;
    out.file_id = pack.file_id;
    out.file_refs = std::move(pack.file_refs);
    for (cntc::Object& o : pack.objects) {
        if (!needed(o.type)) continue;
        const size_t begin = std::min<size_t>(o.begin, pack.content.size()), end = std::clamp<size_t>(o.end, begin, pack.content.size());
        out.objects.push_back({o.type, o.begin,
                               {pack.content.begin() + static_cast<ptrdiff_t>(begin), pack.content.begin() + static_cast<ptrdiff_t>(end)},
                               std::move(o.refs), std::move(o.files)});
    }
    return out;
}

} // namespace castlemist::format::links
