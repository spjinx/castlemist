/// @file
/// @brief The decoder check (castlemist/native/decoder_check.h).

#include "castlemist/native/decoder_check.h"

#include "castlemist/native/cmp_reference_method0.hpp"

#include <algorithm>

namespace castlemist::cmp {

std::vector<NamedDecoder> entry_decoders(bool compressed) {
    if (!compressed)
        return {{"memory", [](std::span<const uint8_t> raw) { return strip_crc32(raw); }},
                {"in-place", [](std::span<const uint8_t> raw) {
                     return strip_in_place(std::vector<uint8_t>(raw.begin(), raw.end()));
                 }}};
    return {{"memory", [](std::span<const uint8_t> raw) { return decompress_entry(raw); }},
            {"stream", [](std::span<const uint8_t> raw) {
                 std::vector<uint8_t> out;
                 decompress_entry_stream(
                     [&](uint8_t* to, size_t cap) {
                         const size_t n = std::min(cap, raw.size());
                         std::copy_n(raw.begin(), n, to);
                         raw = raw.subspan(n);
                         return n;
                     },
                     [&](const uint8_t* p, size_t n) {
                         out.insert(out.end(), p, p + n);
                         return true;
                     });
                 return out;
             }}};
}

DecoderCheck check_decoders(std::span<const uint8_t> raw, bool compressed, std::span<const NamedDecoder> decoders) {
    DecoderCheck check;
    std::vector<uint8_t> want;
    try {
        want = reference::decode_entry(raw, compressed);
    } catch (const decode_error& e) {
        check.refused = e.what();
    }
    check.size = want.size();
    for (const NamedDecoder& d : decoders) {
        DecoderDifference diff;
        diff.decoder = d.name;
        diff.expected_size = want.size();
        std::vector<uint8_t> got;
        try {
            got = d.decode(raw);
        } catch (const std::exception& e) {
            if (check.refused.empty()) {
                diff.error = d.name + " refused it: " + e.what();
                check.differences.push_back(std::move(diff));
            }
            continue;
        }
        diff.got_size = got.size();
        if (!check.refused.empty()) {
            diff.error = check.refused;
        } else {
            const auto at = std::mismatch(want.begin(), want.end(), got.begin(), got.end());
            if (at.first == want.end() && at.second == got.end()) continue;
            diff.offset = static_cast<size_t>(at.first - want.begin());
            if (at.first != want.end()) diff.expected = *at.first;
            if (at.second != got.end()) diff.got = *at.second;
        }
        check.differences.push_back(std::move(diff));
    }
    return check;
}

} // namespace castlemist::cmp
