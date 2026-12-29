/// @file
/// @brief encode_png_bytes: the PNG stb_image_write makes, byte for byte, in much less time.
///
/// PNG encoding was over nine tenths of every model export. stb keeps one heap-allocated
/// pointer list per hash, compares matches byte by byte and writes its bits one byte at a
/// time. This writes the same filters, the same fixed-Huffman deflate stream and the same
/// chunks (level 8, stb's default), so nothing exported changes:
/// tests/test_exportgltf_png.cpp compares the two.

#include "castlemist/exportgltf/png_cache.h"

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cstdlib>
#include <cstring>

namespace castlemist::exportgltf {

namespace {

// ------------------------------------------------------------------- filters

/// Row @p z (@p up above it, null for the first) filtered as PNG type @p type into @p out.
void filter_row(int type, const uint8_t* z, const uint8_t* up, size_t n, size_t bpp, uint8_t* out) {
    const size_t head = std::min(bpp, n);
    switch (type) {
        case 0: std::memcpy(out, z, n); return;
        case 1:
            std::memcpy(out, z, head);
            for (size_t i = bpp; i < n; ++i) out[i] = static_cast<uint8_t>(z[i] - z[i - bpp]);
            return;
        case 2:
            for (size_t i = 0; i < n; ++i) out[i] = static_cast<uint8_t>(z[i] - up[i]);
            return;
        case 3:
            for (size_t i = 0; i < head; ++i) out[i] = static_cast<uint8_t>(z[i] - (up ? up[i] >> 1 : 0));
            if (up)
                for (size_t i = bpp; i < n; ++i) out[i] = static_cast<uint8_t>(z[i] - ((z[i - bpp] + up[i]) >> 1));
            else
                for (size_t i = bpp; i < n; ++i) out[i] = static_cast<uint8_t>(z[i] - (z[i - bpp] >> 1));
            return;
        default:   // Paeth; the first row never gets here (it equals type 1 there)
            for (size_t i = 0; i < head; ++i) out[i] = static_cast<uint8_t>(z[i] - up[i]);
            for (size_t i = bpp; i < n; ++i) {
                const int16_t a = z[i - bpp], b = up[i], c = up[i - bpp];
                const int16_t da = static_cast<int16_t>(b - c), db = static_cast<int16_t>(a - c);
                const int16_t dc = static_cast<int16_t>(da + db);
                const int16_t pa = static_cast<int16_t>(da < 0 ? -da : da), pb = static_cast<int16_t>(db < 0 ? -db : db);
                const int16_t pc = static_cast<int16_t>(dc < 0 ? -dc : dc);
                const int16_t bc = pb <= pc ? b : c;
                const int16_t p = (pa <= pb && pa <= pc) ? a : bc;
                out[i] = static_cast<uint8_t>(z[i] - p);
            }
            return;
    }
}

int row_cost(const uint8_t* row, size_t n) {
    int sum = 0;
    for (size_t i = 0; i < n; ++i) {
        const int v = static_cast<int8_t>(row[i]);
        sum += v < 0 ? -v : v;
    }
    return sum;
}

/// Every row with the filter byte before it: the filter with the smallest sum of |values|,
/// the first one on a tie.
std::vector<uint8_t> filtered(const uint8_t* px, size_t rowBytes, size_t rows, size_t bpp) {
    std::vector<uint8_t> out((rowBytes + 1) * rows);
    std::vector<uint8_t> tries[2] = {std::vector<uint8_t>(rowBytes), std::vector<uint8_t>(rowBytes)};
    for (size_t y = 0; y < rows; ++y) {
        const uint8_t* z = px + y * rowBytes;
        const uint8_t* up = y ? z - rowBytes : nullptr;
        int best = 0, cost = INT_MAX, at = 0;   // tries[at] is free, the other holds the best row
        for (int type = 0; type < 5; ++type) {
            if (!up && (type == 2 || type == 4)) continue;   // there: the same as 0 and 1, so never less
            filter_row(type, z, up, rowBytes, bpp, tries[at].data());
            if (const int c = row_cost(tries[at].data(), rowBytes); c < cost) {
                cost = c;
                best = type;
                at ^= 1;
            }
        }
        uint8_t* dst = out.data() + y * (rowBytes + 1);
        *dst = static_cast<uint8_t>(best);
        std::memcpy(dst + 1, tries[at ^ 1].data(), rowBytes);
    }
    return out;
}

// ------------------------------------------------------------------- deflate

struct Code {
    uint32_t bits = 0;
    int count = 0;
};

uint32_t reversed(uint32_t code, int count) {
    uint32_t r = 0;
    for (; count > 0; --count, code >>= 1) r = (r << 1) | (code & 1);
    return r;
}

constexpr size_t kMaxMatch = 258, kWindow = 32768;

/// The fixed Huffman codes, a match's length and distance each with its extra bits.
struct Codes {
    std::array<Code, 257> literal;              // 256 = end of block
    std::array<Code, kMaxMatch + 1> length;
    std::array<Code, 30> distance;              // without the extra bits
    std::array<uint16_t, 30> distBase{};
    std::array<uint8_t, 30> distExtra{};
    std::array<uint8_t, 512> distIndex{};       // of (d-1) below 256, else of 256 + ((d-1) >> 7)

    static Code symbol(uint32_t n) {
        if (n <= 143) return {reversed(0x30 + n, 8), 8};
        if (n <= 255) return {reversed(0x190 + n - 144, 9), 9};
        if (n <= 279) return {reversed(n - 256, 7), 7};
        return {reversed(0xc0 + n - 280, 8), 8};
    }
    Codes() {
        for (uint32_t n = 0; n < literal.size(); ++n) literal[n] = symbol(n);
        static constexpr uint16_t kLen[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                            31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr uint8_t kLenExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        for (size_t len = 3, j = 0; len <= kMaxMatch; ++len) {
            while (j + 1 < std::size(kLen) && len >= kLen[j + 1]) ++j;
            Code c = symbol(static_cast<uint32_t>(257 + j));
            c.bits |= static_cast<uint32_t>(len - kLen[j]) << c.count;
            c.count += kLenExtra[j];
            length[len] = c;
        }
        uint32_t base = 1;
        for (uint32_t j = 0; j < 30; ++j) {
            distance[j] = {reversed(j, 5), 5};
            distExtra[j] = static_cast<uint8_t>(j < 4 ? 0 : j / 2 - 1);
            distBase[j] = static_cast<uint16_t>(base);
            for (uint32_t d = base - 1; d < base - 1 + (1u << distExtra[j]); ++d)
                distIndex[d < 256 ? d : 256 + (d >> 7)] = static_cast<uint8_t>(j);
            base += 1u << distExtra[j];
        }
    }
    Code dist(size_t d) const {
        const size_t k = d - 1, j = distIndex[k < 256 ? k : 256 + (k >> 7)];
        return {distance[j].bits | static_cast<uint32_t>(d - distBase[j]) << 5, 5 + distExtra[j]};
    }
};

class BitWriter {
public:
    explicit BitWriter(size_t reserve) : out_(reserve + 16) {}
    void byte(uint8_t b) { room(); out_[at_++] = b; }   // only while no bits wait
    void put(Code c) {
        bits_ |= static_cast<uint64_t>(c.bits) << count_;
        count_ += c.count;
        if (count_ < 32) return;
        room();
        const uint32_t w = static_cast<uint32_t>(bits_);   // little-endian, as the stream is
        std::memcpy(out_.data() + at_, &w, 4);
        at_ += 4;
        bits_ >>= 32;
        count_ -= 32;
    }
    std::vector<uint8_t> finish() {
        room();
        for (; count_ > 0; count_ -= 8, bits_ >>= 8) out_[at_++] = static_cast<uint8_t>(bits_);
        out_.resize(at_);
        return std::move(out_);
    }

private:
    void room() { if (at_ + 8 > out_.size()) out_.resize(out_.size() * 2); }
    std::vector<uint8_t> out_;
    size_t at_ = 0;
    uint64_t bits_ = 0;
    int count_ = 0;
};

uint32_t load32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

/// How many bytes at @p a and @p b are the same, up to @p limit.
size_t same_bytes(const uint8_t* a, const uint8_t* b, size_t limit) {
    size_t n = 0;
    for (; n + 8 <= limit; n += 8) {
        uint64_t x, y;
        std::memcpy(&x, a + n, 8);
        std::memcpy(&y, b + n, 8);
        if (x != y) return n + static_cast<size_t>(std::countr_zero(x ^ y)) / 8;
    }
    while (n < limit && a[n] == b[n]) ++n;
    return n;
}

constexpr size_t kBuckets = 16384, kKeep = 8;   // stb's table and its level

uint32_t bucket_of(const uint8_t* p) {
    uint32_t h = p[0] + (static_cast<uint32_t>(p[1]) << 8) + (static_cast<uint32_t>(p[2]) << 16);
    h ^= h << 3;
    h += h >> 5;
    h ^= h << 4;
    h += h >> 17;
    h ^= h << 25;
    h += h >> 6;
    return h & (kBuckets - 1);
}

/// The last places each hash was seen at, oldest first; a full list loses its older half.
struct Places {
    struct List { uint32_t n = 0, at[2 * kKeep]; };
    std::vector<List> lists = std::vector<List>(kBuckets);
};

std::vector<uint8_t> deflated(const std::vector<uint8_t>& in) {
    static const Codes codes;
    const uint8_t* data = in.data();
    const size_t len = in.size();
    BitWriter w(len / 2);
    w.byte(0x78);
    w.byte(0x5e);
    w.put({1, 1});   // the last block
    w.put({1, 2});   // fixed Huffman codes

    Places places;
    size_t i = 0;
    while (i + 3 < len) {
        Places::List& list = places.lists[bucket_of(data + i)];
        const size_t limit = std::min(len - i, kMaxMatch);
        // The longest match, the nearest one of equals: newest first, and only a longer one wins.
        size_t best = 2, from = 0;
        for (uint32_t k = list.n; k-- > 0;) {
            const size_t p = list.at[k];
            if (p + kWindow <= i) break;   // the older ones are farther still
            if (data[p + best] != data[i + best]) continue;
            if (const size_t n = same_bytes(data + p, data + i, limit); n > best) {
                best = n;
                from = p;
                if (n == limit) break;
            }
        }
        if (list.n == 2 * kKeep) {
            std::memmove(list.at, list.at + kKeep, kKeep * sizeof list.at[0]);
            list.n = kKeep;
        }
        list.at[list.n++] = static_cast<uint32_t>(i);

        bool match = best >= 3;
        if (match) {   // a longer match at the next byte: this one is written as it is
            const size_t nextLimit = std::min(len - i - 1, kMaxMatch);
            if (nextLimit > best) {
                const uint8_t* next = data + i + 1;
                const Places::List& after = places.lists[bucket_of(next)];
                for (uint32_t k = after.n; k-- > 0;) {
                    const size_t p = after.at[k];
                    if (p + kWindow - 1 <= i) break;
                    if (data[p + best] != next[best] || load32(data + p + best - 3) != load32(next + best - 3)) continue;
                    if (same_bytes(data + p, next, best + 1) > best) {
                        match = false;
                        break;
                    }
                }
            }
        }
        if (match) {
            w.put(codes.length[best]);
            w.put(codes.dist(i - from));
            i += best;
        } else {
            w.put(codes.literal[data[i++]]);
        }
    }
    for (; i < len; ++i) w.put(codes.literal[data[i]]);
    w.put(codes.literal[256]);
    std::vector<uint8_t> out = w.finish();

    if (out.size() > len + 2 + (len + 32766) / 32767 * 5) {   // no gain: stored as it is
        out.resize(2);
        for (size_t at = 0; at < len;) {
            const size_t n = std::min<size_t>(len - at, 32767);
            const auto lo = static_cast<uint8_t>(n), hi = static_cast<uint8_t>(n >> 8);
            for (const uint8_t b : {static_cast<uint8_t>(len - at == n), lo, hi, static_cast<uint8_t>(~lo), static_cast<uint8_t>(~hi)})
                out.push_back(b);
            out.insert(out.end(), data + at, data + at + n);
            at += n;
        }
    }

    uint32_t s1 = 1, s2 = 0;   // Adler-32
    for (size_t at = 0; at < len;) {
        for (const size_t end = std::min(len, at + 5552); at < end; ++at) s2 += s1 += data[at];
        s1 %= 65521;
        s2 %= 65521;
    }
    for (const uint32_t b : {s2 >> 8, s2, s1 >> 8, s1}) out.push_back(static_cast<uint8_t>(b));
    return out;
}

// -------------------------------------------------------------------- chunks

struct Crc {
    std::array<std::array<uint32_t, 256>, 4> t{};
    Crc() {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[0][n] = c;
        }
        for (uint32_t n = 0; n < 256; ++n)
            for (size_t k = 1; k < 4; ++k) t[k][n] = (t[k - 1][n] >> 8) ^ t[0][t[k - 1][n] & 0xFF];
    }
    uint32_t of(const uint8_t* p, size_t n) const {
        uint32_t c = ~0u;
        for (; n >= 4; n -= 4, p += 4) {
            c ^= load32(p);
            c = t[3][c & 0xFF] ^ t[2][(c >> 8) & 0xFF] ^ t[1][(c >> 16) & 0xFF] ^ t[0][c >> 24];
        }
        for (; n; --n) c = (c >> 8) ^ t[0][(c ^ *p++) & 0xFF];
        return ~c;
    }
};

void put_be32(std::vector<uint8_t>& out, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(v >> s));
}

void put_chunk(std::vector<uint8_t>& out, const char* tag, const std::vector<uint8_t>& body) {
    static const Crc crc;
    put_be32(out, static_cast<uint32_t>(body.size()));
    const size_t from = out.size();
    out.insert(out.end(), tag, tag + 4);
    out.insert(out.end(), body.begin(), body.end());
    put_be32(out, crc.of(out.data() + from, out.size() - from));
}

} // namespace

std::vector<uint8_t> encode_png_bytes(int width, int height, int channels, const uint8_t* pixels) {
    std::vector<uint8_t> png;
    if (width <= 0 || height <= 0 || channels < 1 || channels > 4 || !pixels) return png;
    const size_t row = static_cast<size_t>(width) * static_cast<size_t>(channels);
    if (row > INT_MAX / 128 || (row + 1) > static_cast<size_t>(INT_MAX) / static_cast<size_t>(height)) return png;

    const std::vector<uint8_t> body =
        deflated(filtered(pixels, row, static_cast<size_t>(height), static_cast<size_t>(channels)));
    static constexpr uint8_t kSignature[] = {137, 80, 78, 71, 13, 10, 26, 10};
    static constexpr uint8_t kColourType[] = {0, 0, 4, 2, 6};
    png.reserve(8 + 12 + 13 + 12 + body.size() + 12);
    png.assign(std::begin(kSignature), std::end(kSignature));
    std::vector<uint8_t> head;
    put_be32(head, static_cast<uint32_t>(width));
    put_be32(head, static_cast<uint32_t>(height));
    for (const uint8_t b : {uint8_t{8}, kColourType[channels], uint8_t{0}, uint8_t{0}, uint8_t{0}}) head.push_back(b);
    put_chunk(png, "IHDR", head);
    put_chunk(png, "IDAT", body);
    put_chunk(png, "IEND", {});
    return png;
}

} // namespace castlemist::exportgltf
