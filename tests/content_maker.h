/// @file
/// @brief Content packs made up for tests.
#pragma once

#include "castlemist/format/cntc_pack.h"

#include <bit>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace castlemist::test {

/// A content pack put together by hand: numbers, pointers and files at any place.
struct Maker {
    cntc::Pack pack;

    Maker() { pack.file_id = 240791; }
    uint32_t object(uint32_t type, uint32_t size, uint32_t id) {
        const uint32_t at = uint32_t(pack.content.size());
        pack.content.resize(at + size, 0);
        cntc::Object o;
        o.type = type;
        o.begin = at;
        o.end = at + size;
        o.data_id = id;
        pack.objects.push_back(std::move(o));
        num(at + 40, id);
        return at;
    }
    cntc::Object& owner(uint32_t at) {
        for (cntc::Object& o : pack.objects)
            if (at >= o.begin && at < o.end) return o;
        throw std::runtime_error("no object there");
    }
    void num(uint32_t at, uint32_t v) { std::memcpy(pack.content.data() + at, &v, 4); }
    void num64(uint32_t at, uint64_t v) { std::memcpy(pack.content.data() + at, &v, 8); }
    void real(uint32_t at, float v) { num(at, std::bit_cast<uint32_t>(v)); }
    void ptr(uint32_t at, uint32_t to) {
        num(at, to);
        cntc::Object& o = owner(at);
        o.refs.push_back({at - o.begin, 0, to, false});
    }
    void file(uint32_t at, uint32_t id) {
        cntc::Object& o = owner(at);
        o.files.emplace_back(at - o.begin, uint32_t(pack.file_refs.size()));
        pack.file_refs.push_back(id);
    }
    void text(uint32_t at, std::string s) {
        cntc::Object& o = owner(at);
        o.strings.emplace_back(at - o.begin, std::move(s));
    }
    cntc::PackSet set() {
        cntc::PackSet s;
        s.packs.push_back(pack);
        s.finish();
        return s;
    }
};

}  // namespace castlemist::test
