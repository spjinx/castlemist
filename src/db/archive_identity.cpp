#include "castlemist/db/archive_identity.h"

#include "castlemist/core/sha256.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>

namespace castlemist::db {
namespace {

template <typename T> void put(core::Sha256& sha, T value) {
    uint8_t bytes[sizeof(T)];
    for (size_t i = 0; i < sizeof(T); ++i)
        bytes[i] = static_cast<uint8_t>(static_cast<uint64_t>(value) >> (8 * i));
    sha.update(bytes, sizeof bytes);
}

std::string hex_digest(core::Sha256& sha) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (uint8_t byte : sha.finish()) {
        result += kHex[byte >> 4];
        result += kHex[byte & 15];
    }
    return result;
}

} // namespace

std::string sha256_hex(const void* data, size_t n) {
    core::Sha256 s;
    s.update(data, n);
    return hex_digest(s);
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
    core::Sha256 s;
    static const char kDomain[] = "castlemist archive revision v1";
    s.update(kDomain, sizeof kDomain);
    put<uint64_t>(s, dat.mft_data_list.size());
    // The per-row inputs, in baseId order: exactly what the builder's row fingerprint uses.
    for (const MftData& e : dat.mft_data_list) {
        put<uint64_t>(s, e.offset);
        put<uint32_t>(s, e.size);
        put<uint16_t>(s, e.compression_flag);
        put<uint32_t>(s, e.crc);
    }
    // The canonical file-id mapping (load_dat_file already canonicalized it: one pair
    // per fileId, see gw2dat.h). Sorted again so the hash never depends
    // on how the list happens to be ordered.
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    pairs.reserve(dat.mft_file_id_data_list.size());
    for (const MftFileIdData& p : dat.mft_file_id_data_list) pairs.emplace_back(p.file_id, p.base_id);
    std::sort(pairs.begin(), pairs.end());
    put<uint64_t>(s, pairs.size());
    for (const auto& [f, b] : pairs) {
        put<uint32_t>(s, f);
        put<uint32_t>(s, b);
    }
    return {dat.mft_data_list.size(), pairs.size(), hex_digest(s)};
}

std::optional<ArchiveIdentity> read_archive_identity(const std::string& dat_path, std::string& err) {
    Gw2Dat dat;
    try {
        load_dat_file_anew(dat, dat_path);   // asks what the file holds now, not what an open window read
    } catch (const std::exception& ex) {
        err = std::string("cannot read archive: ") + ex.what();
        return std::nullopt;
    }
    return archive_identity_of(dat);
}

int clue_revision_of(const std::string& provenance) {
    if (provenance.size() < 3 || provenance[0] != 'r') return 0;
    int n = 0;
    size_t i = 1;
    for (; i < provenance.size() && provenance[i] >= '0' && provenance[i] <= '9' && n < 100000; ++i)
        n = n * 10 + (provenance[i] - '0');
    return i > 1 && i < provenance.size() && provenance[i] == ':' ? n : 0;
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
    g.fact_tables = g.clue_tables && clue_revision_of(g.clue_provenance) >= kFactsClueRevision;
    if (g.state == IndexGeneration::Complete) g.texture_tables = get(kMetaTextureTables);
    return g;
}

RowReuse row_reuse(const std::string& from, const std::string& to) {
    if (from.empty()) return RowReuse::Validated;
    if (from == to) return RowReuse::Kept;
    if ((from == kSniffOnlyParserVersion && to == kSniffOnlyTargetVersion) ||
        (from == kVerticalTabParserFrom && (to == kVerticalTabParserTo || to == kTaggedAsndTo)) ||
        (from == kTaggedAsndFrom && to == kTaggedAsndTo))
        return RowReuse::SniffOnly;
    return RowReuse::None;
}

} // namespace castlemist::db
