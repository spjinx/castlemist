/// @file
/// @brief V8 startup snapshots (castlemist/format/web_v8.h).

#include "castlemist/format/web_v8.h"

#include "castlemist/format/web_inflate.h"

namespace castlemist::format::web {

namespace {

uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

constexpr size_t kVersionAt = 12;
constexpr size_t kVersionLen = 64;
constexpr size_t kOffsetsAt = kVersionAt + kVersionLen;   // read-only, shared heap, contexts...
constexpr uint32_t kMaxContexts = 64;

/// The version string when it is "a.b.c.d" (digits and three dots, NUL padded).
bool version_at(const uint8_t* d, size_t n, std::string& out) {
    if (n < kOffsetsAt) return false;
    size_t i = kVersionAt, dots = 0, digits = 0;
    out.clear();
    for (; i < kOffsetsAt && d[i] != 0; ++i) {
        if (d[i] == '.') {
            if (digits == 0) return false;
            ++dots;
            digits = 0;
        } else if (d[i] >= '0' && d[i] <= '9') {
            ++digits;
        } else {
            return false;
        }
        out.push_back(static_cast<char>(d[i]));
    }
    if (dots != 3 || digits == 0) return false;
    for (; i < kOffsetsAt; ++i)
        if (d[i] != 0) return false;
    return true;
}

} // namespace

int chromium_of_v8(const std::string& version) {
    int major = 0, minor = 0;
    size_t i = 0;
    while (i < version.size() && version[i] >= '0' && version[i] <= '9' && major < 1000) major = major * 10 + (version[i++] - '0');
    if (i >= version.size() || version[i] != '.') return 0;
    ++i;
    const size_t from = i;
    while (i < version.size() && version[i] >= '0' && version[i] <= '9' && minor < 1000) minor = minor * 10 + (version[i++] - '0');
    if (i == from || minor > 9 || major < 6) return 0;
    return major * 10 + minor;
}

bool is_v8_snapshot(const uint8_t* d, size_t n) {
    std::string v;
    return n >= kOffsetsAt && le32(d) >= 1 && le32(d) <= kMaxContexts && le32(d + 4) <= 1 && version_at(d, n, v);
}

V8Snapshot read_v8_snapshot(const uint8_t* d, size_t n) {
    V8Snapshot s;
    if (!is_v8_snapshot(d, n)) {
        s.error = "not a V8 startup snapshot";
        return s;
    }
    s.contexts = le32(d);
    s.rehashable = le32(d + 4) == 1;
    s.checksum = le32(d + 8);
    version_at(d, n, s.version);
    s.chromium = chromium_of_v8(s.version);
    s.checksum_ok = adler32(d + 12, n - 12, 0) == s.checksum;
    s.ok = true;

    // The section table: read-only, shared heap, one offset per context; the startup
    // data starts right after it.
    const uint64_t header = kOffsetsAt + 4 * (2 + uint64_t(s.contexts));
    if (header + 8 > n) return s;
    std::vector<uint32_t> starts;
    starts.push_back(static_cast<uint32_t>(header));
    for (uint32_t i = 0; i < 2 + s.contexts; ++i) starts.push_back(le32(d + kOffsetsAt + 4 * i));
    const uint32_t magic = le32(d + header);
    if ((magic & 0xFFFF0000u) != 0xC0DE0000u) return s;
    for (size_t i = 0; i < starts.size(); ++i) {
        const uint32_t at = starts[i];
        if ((i > 0 && at <= starts[i - 1]) || uint64_t(at) + 8 > n || le32(d + at) != magic) return s;
    }
    s.magic = magic;
    s.external_refs = magic ^ 0xC0DE0000u;
    for (size_t i = 0; i < starts.size(); ++i) {
        V8Section sec;
        sec.name = i == 0 ? "Startup" : i == 1 ? "Read-only heap" : i == 2 ? "Shared heap" : "Context " + std::to_string(i - 3);
        sec.offset = starts[i];
        sec.size = static_cast<uint32_t>((i + 1 < starts.size() ? starts[i + 1] : n) - starts[i]);
        s.sections.push_back(sec);
    }
    return s;
}

} // namespace castlemist::format::web
