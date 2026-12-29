// cmp_reference_method0.hpp -- the slow, simple decoder our fast ones are checked against
//
// Never used to read the game's files for the app: only by decoder_check.h (gw2dat_cli
// check-decoders) and the tests. Written from the same notes as cmp_decompress_method0.hpp
// (docs/research/gw2-method0-degenerate-huff.md and the notes there), but one bit at a time,
// with no table lookup, no window and no word copies, and it shares only the game's fixed
// code-length table with the fast decoders. Reading one bit past the end is an error.
#ifndef GW2CMP_REFERENCE_METHOD0_HPP
#define GW2CMP_REFERENCE_METHOD0_HPP

#include <cstdint>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include "castlemist/native/cmp_decompress_method0.hpp" // META_TABLE, META_VALUES, decode_error

namespace castlemist::cmp::reference {

// The content without the CRC that ends each 0x10000 stored bytes and the entry.
inline std::vector<uint8_t> strip(std::span<const uint8_t> raw) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < raw.size(); ++i) {
        const size_t block = i / 0x10000 * 0x10000;
        const size_t block_end = raw.size() - block < 0x10000 ? raw.size() : block + 0x10000;
        if (i + 4 < block_end) out.push_back(raw[i]);
    }
    return out;
}

// 32-bit little-endian words, each read from its highest bit down.
class Bits {
public:
    explicit Bits(std::span<const uint8_t> data) : data_(data), bits_(data.size() / 4 * 32) {}
    uint32_t bit() {
        if (at_ >= bits_) throw decode_error("reference: the data ends too early");
        const size_t in_word = at_ % 32, byte = at_ / 32 * 4 + 3 - in_word / 8;
        ++at_;
        return (data_[byte] >> (7 - in_word % 8)) & 1u;
    }
    uint32_t number(uint32_t n) {
        uint32_t v = 0;
        while (n--) v = v * 2 + bit();
        return v;
    }
private:
    std::span<const uint8_t> data_;
    size_t bits_, at_ = 0;
};

// One value of the game's fixed code for code lengths: 3 bits repeat - 1, 5 bits length.
inline uint32_t code_length_run(Bits &in) {
    uint32_t code = 0, length = 0;
    for (const auto &row : detail::META_TABLE) {
        while (length < row.bitlen) { code = code * 2 + in.bit(); ++length; }
        const uint32_t lowest = row.mask >> (32 - row.bitlen);
        if (code < lowest) continue;
        const uint32_t down = code - lowest;
        if (down > row.offset) break;
        return detail::META_VALUES[row.offset - down];
    }
    throw decode_error("reference: bad code length");
}

class Alphabet {
public:
    explicit Alphabet(Bits &in) : symbols_(in.number(16)) {
        std::vector<uint32_t> length(symbols_, 0);
        for (int64_t s = int64_t(symbols_) - 1; s >= 0;) {   // from the last symbol down
            const uint32_t run = code_length_run(in);
            for (uint32_t k = 0; k <= run >> 5; ++k, --s) {
                if (s >= 0) length[size_t(s)] = run & 31;
                else if ((run & 31) != 0 || symbols_ < 2) throw decode_error("reference: too many code lengths");
            }
        }
        // Codes of one length go down as the symbols go up. `code` wraps below zero when a
        // length uses all it can: then 2 * code + 1 is again the highest code one bit longer.
        uint32_t code = 0;
        for (uint32_t bits = 0; bits < 32; ++bits) {
            for (uint32_t s = 0; bits && s < symbols_; ++s) {
                if (length[s] != bits) continue;
                if (code >= uint64_t{1} << bits) break;
                codes_[{bits, code--}] = s;
            }
            code = 2 * code + 1;
        }
    }
    uint32_t symbol(Bits &in) const {
        if (codes_.empty()) {   // no symbol has a code: always the last one, in no bits
            if (symbols_ == 0) throw decode_error("reference: empty alphabet");
            return symbols_ - 1;
        }
        uint32_t code = 0;
        for (uint32_t bits = 1; bits < 32; ++bits) {
            code = 2 * code + in.bit();
            if (const auto it = codes_.find({bits, code}); it != codes_.end()) return it->second;
        }
        throw decode_error("reference: no such code");
    }
private:
    uint32_t symbols_;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> codes_;   // (bits, code) -> symbol
};

// A match length without the entry's own minimum, from its code (0..31).
inline uint32_t length_of(uint32_t code, Bits &in) {
    if (code < 8) return code;
    if (code < 28) return ((4 + code % 4) << (code / 4 - 1)) + in.number(code / 4 - 1);
    if (code < 32) return code == 28 ? 255 : 0;
    throw decode_error("reference: bad length code");
}

// How far back a match starts, from its code (0..31).
inline uint32_t distance_of(uint32_t code, Bits &in) {
    if (code < 4) return code + 1;
    if (code < 30) return ((2 + code % 2) << (code / 2 - 1)) + in.number(code / 2 - 1) + 1;
    if (code < 32) return in.number(14) + 1;
    throw decode_error("reference: bad distance code");
}

// Any raw MFT entry -> plaintext, as decode_entry().
inline std::vector<uint8_t> decode_entry(std::span<const uint8_t> raw, bool compressed) {
    const std::vector<uint8_t> content = strip(raw);
    if (!compressed) return content;
    if (content.size() < 8) throw decode_error("reference: no header");
    const size_t size = content[4] + content[5] * 0x100u + content[6] * 0x10000u + content[7] * 0x1000000u;
    if (size > max_entry_output) throw entry_too_large();

    Bits in{std::span<const uint8_t>(content).subspan(8)};
    if (in.number(4) != 0) throw decode_error("reference: not Method 0");
    const uint32_t least = in.number(4) + 1;
    std::vector<uint8_t> out;
    while (out.size() < size) {
        const Alphabet symbols(in), distances(in);
        const uint32_t count = (in.number(4) + 1) * 4096;
        for (uint32_t i = 0; i < count && out.size() < size; ++i) {
            const uint32_t s = symbols.symbol(in);
            if (s < 256) {
                out.push_back(uint8_t(s));
                continue;
            }
            const uint32_t length = length_of(s - 256, in) + least;
            const uint32_t back = distance_of(distances.symbol(in), in);
            if (back > out.size()) throw decode_error("reference: a match starts before the file");
            for (uint32_t k = 0; k < length && out.size() < size; ++k) {
                const uint8_t b = out[out.size() - back];
                out.push_back(b);
            }
        }
    }
    return out;
}

} // namespace castlemist::cmp::reference

#endif // GW2CMP_REFERENCE_METHOD0_HPP
