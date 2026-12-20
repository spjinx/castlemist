/// @file
/// @brief V8 startup snapshots (snapshot_blob.bin, v8_context_snapshot.bin): the
///        header, its checksum and the sections it splits into.
/// @ingroup format
///
/// The header (V8's snapshot.cc, public; read here from V8 10.x blobs):
///   u32 contexts, u32 rehashability (0/1), u32 checksum, char version[64] (NUL padded),
///   u32 read-only offset, u32 shared-heap offset, u32 context offsets[contexts]
/// then the startup data. The checksum is Adler-32 started at 0 over every byte after
/// it (offset 12 to the end); read_v8_snapshot() checks it. Each section starts with
/// V8's serialized-data magic, 0xC0DE0000 xor the external reference count, and the
/// reader checks that every section offset lands on one: a header that passes both
/// checks is proven, whatever V8 version wrote it. A blob whose offsets do not check
/// keeps its header facts and reports no sections.
///
/// The Chromium version is derived, not stored: Chromium M ships V8 (M / 10).(M % 10)
/// since Chromium 60 (V8 6.0), so V8 10.3 is Chromium 103.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format::web {

struct V8Section {
    std::string name;           ///< "Startup", "Read-only heap", "Shared heap", "Context 0", ...
    uint32_t offset = 0;
    uint32_t size = 0;
};

struct V8Snapshot {
    bool ok = false;
    std::string error;
    uint32_t contexts = 0;
    bool rehashable = false;
    uint32_t checksum = 0;      ///< as stored
    bool checksum_ok = false;   ///< Adler-32 (start 0) of bytes 12.. matches
    std::string version;        ///< "10.3.174.18"
    int chromium = 0;           ///< the Chromium milestone the V8 version belongs to; 0 when not derivable
    uint32_t magic = 0;         ///< the sections' serialized-data magic (0 when the layout did not check)
    uint32_t external_refs = 0; ///< magic xor 0xC0DE0000
    std::vector<V8Section> sections;   ///< empty when the offsets did not check
};

V8Snapshot read_v8_snapshot(const uint8_t* d, size_t n);
/// The header check alone (contexts 1..64, rehashability 0/1, an "a.b.c.d" version).
bool is_v8_snapshot(const uint8_t* d, size_t n);
/// The Chromium milestone of V8 @p version ("10.3.174.18" -> 103); 0 before V8 6.0 or
/// for an unreadable version.
int chromium_of_v8(const std::string& version);

} // namespace castlemist::format::web
