#include "castlemist/db/archive_identity.h"

#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace castlemist::db {
namespace {

// FIPS 180-4 SHA-256. The repository's other copy lives in the ripper layer, above db.
class Sha256 {
public:
    void update(const void* data, size_t n) {
        const auto* p = static_cast<const uint8_t*>(data);
        bits_ += static_cast<uint64_t>(n) * 8;
        while (n > 0) {
            const size_t take = std::min(n, size_t{64} - fill_);
            std::memcpy(block_ + fill_, p, take);
            fill_ += take;
            p += take;
            n -= take;
            if (fill_ == 64) {
                compress();
                fill_ = 0;
            }
        }
    }
    template <typename T> void put(T v) {  // little-endian, fixed width
        uint8_t b[sizeof(T)];
        for (size_t i = 0; i < sizeof(T); ++i) b[i] = static_cast<uint8_t>(static_cast<uint64_t>(v) >> (8 * i));
        update(b, sizeof b);
    }
    std::string hex() {
        const uint64_t bits = bits_;
        const uint8_t one = 0x80, zero = 0;
        update(&one, 1);
        while (fill_ != 56) update(&zero, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; ++i) len[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(len, 8);
        std::string out;
        char buf[9];
        for (uint32_t w : h_) {
            std::snprintf(buf, sizeof buf, "%08x", w);
            out += buf;
        }
        return out;
    }

private:
    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void compress() {
        static constexpr uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t{block_[4 * i]} << 24) | (uint32_t{block_[4 * i + 1]} << 16) |
                   (uint32_t{block_[4 * i + 2]} << 8) | uint32_t{block_[4 * i + 3]};
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
    }

    std::array<uint32_t, 8> h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                               0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block_[64]{};
    size_t fill_ = 0;
    uint64_t bits_ = 0;
};

} // namespace

std::string sha256_hex(const void* data, size_t n) {
    Sha256 s;
    s.update(data, n);
    return s.hex();
}

std::string ArchiveIdentity::to_string() const {
    return "cmrev1:" + std::to_string(entries) + ":" + std::to_string(file_ids) + ":" + sha256;
}

std::optional<ArchiveIdentity> ArchiveIdentity::parse(const std::string& s) {
    unsigned long long e = 0, f = 0;
    char hex[65] = {};
    int used = 0;
    if (std::sscanf(s.c_str(), "cmrev1:%llu:%llu:%64[0-9a-f]%n", &e, &f, hex, &used) != 3 ||
        static_cast<size_t>(used) != s.size())
        return std::nullopt;
    ArchiveIdentity id{e, f, hex};
    if (!id.valid()) return std::nullopt;
    return id;
}

ArchiveIdentity archive_identity_of(const Gw2Dat& dat) {
    Sha256 s;
    static const char kDomain[] = "castlemist archive revision v1";
    s.update(kDomain, sizeof kDomain);
    s.put<uint64_t>(dat.mft_data_list.size());
    // The per-row inputs, in baseId order: exactly what the builder's row fingerprint uses.
    for (const MftData& e : dat.mft_data_list) {
        s.put<uint64_t>(e.offset);
        s.put<uint32_t>(e.size);
        s.put<uint16_t>(e.compression_flag);
        s.put<uint32_t>(e.crc);
    }
    // The canonical file-id mapping (load_dat_file already canonicalized it: one pair
    // per fileId, see gw2dat.h). Sorted again so the hash never depends
    // on how the list happens to be ordered.
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    pairs.reserve(dat.mft_file_id_data_list.size());
    for (const MftFileIdData& p : dat.mft_file_id_data_list) pairs.emplace_back(p.file_id, p.base_id);
    std::sort(pairs.begin(), pairs.end());
    s.put<uint64_t>(pairs.size());
    for (const auto& [f, b] : pairs) {
        s.put<uint32_t>(f);
        s.put<uint32_t>(b);
    }
    return {dat.mft_data_list.size(), pairs.size(), s.hex()};
}

std::optional<ArchiveIdentity> read_archive_identity(const std::string& dat_path, std::string& err) {
    Gw2Dat dat;
    try {
        load_dat_file(dat, dat_path);
    } catch (const std::exception& ex) {
        err = std::string("cannot read archive: ") + ex.what();
        return std::nullopt;
    }
    return archive_identity_of(dat);
}

GenerationInfo classify_generation(const std::map<std::string, std::string>& meta) {
    auto get = [&](const char* k) -> std::string {
        auto it = meta.find(k);
        return it == meta.end() ? std::string() : it->second;
    };
    GenerationInfo g;
    const std::string state = get(kMetaGenerationState);
    if (state.empty() && get(kMetaSchemaVersion).empty()) return g;  // Legacy
    g.revision = ArchiveIdentity::parse(get(kMetaArchiveRevision));
    g.parser_version = get(kMetaParserVersion);
    g.template_digest = get(kMetaTemplateDigest);
    g.generation_id = get(kMetaGenerationId);
    g.state = (state == "complete" && get(kMetaSchemaVersion) == kIndexSchemaVersion && g.revision)
                  ? IndexGeneration::Complete
                  : IndexGeneration::Working;
    g.clue_tables = g.state == IndexGeneration::Complete && get(kMetaClueTables) == "1" &&
                    !get(kMetaClueProvenance).empty();
    if (g.clue_tables) g.clue_provenance = get(kMetaClueProvenance);
    return g;
}

} // namespace castlemist::db
