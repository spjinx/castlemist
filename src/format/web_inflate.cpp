/// @file
/// @brief Bounded gzip, zlib and brotli unpacking (castlemist/format/web_inflate.h).

#include "castlemist/format/web_inflate.h"

#include <windows.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>

#include "web_deflate.h"

namespace castlemist::format::web {

namespace {

uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

std::string mib(uint64_t n) {
    char b[48];
    std::snprintf(b, sizeof b, "%.1f MiB", double(n) / (1024.0 * 1024.0));
    return b;
}

// ---- the brotli decoder library, loaded once ----------------------------------

using DecompressFn = int (*)(size_t, const uint8_t*, size_t*, uint8_t*);
using VersionFn = uint32_t (*)();

struct Brotli {
    DecompressFn decompress = nullptr;
    std::string status;
};

std::wstring exe_dir() {
    wchar_t path[MAX_PATH * 2] = {0};
    const DWORD n = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    std::wstring s(path, n);
    const size_t slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : s.substr(0, slash + 1);
}

std::string narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

const Brotli& brotli() {
    static Brotli b;
    static std::once_flag once;
    std::call_once(once, [] {
        const wchar_t* names[] = {L"libbrotlidec.dll", L"brotlidec.dll"};
        const std::wstring dir = exe_dir();
        if (!dir.empty()) {
            for (const wchar_t* name : names) {
                const std::wstring full = dir + name;
                HMODULE m = LoadLibraryExW(full.c_str(), nullptr,
                                          LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                          LOAD_LIBRARY_SEARCH_SYSTEM32);
                if (!m) continue;
                auto fn = reinterpret_cast<DecompressFn>(reinterpret_cast<void*>(
                    GetProcAddress(m, "BrotliDecoderDecompress")));
                if (!fn) {
                    FreeLibrary(m);
                    continue;
                }
                auto ver = reinterpret_cast<VersionFn>(reinterpret_cast<void*>(
                    GetProcAddress(m, "BrotliDecoderVersion")));
                b.decompress = fn;
                std::string v = "libbrotlidec";
                if (ver) {
                    const uint32_t x = ver();
                    v += " " + std::to_string(x >> 24) + "." +
                         std::to_string((x >> 12) & 0xFFF) + "." + std::to_string(x & 0xFFF);
                }
                b.status = v + " (" + narrow(full) + ")";
                return;
            }
        }
        b.status = "brotli decoder not available (no suitable DLL beside the program)";
    });
    return b;
}

} // namespace

const char* packing_label(Packing p) {
    switch (p) {
        case Packing::Gzip: return "gzip";
        case Packing::Brotli: return "brotli";
        default: return "";
    }
}

Packing packing_of(const uint8_t* d, size_t n) {
    if (n >= 18 && d[0] == 0x1F && d[1] == 0x8B && d[2] == 8) return Packing::Gzip;
    if (n >= 8 && d[0] == 0x1E && d[1] == 0x9B) return Packing::Brotli;
    return Packing::None;
}

uint64_t declared_size(const uint8_t* d, size_t n) {
    switch (packing_of(d, n)) {
        case Packing::Gzip: return le32(d + n - 4);
        case Packing::Brotli: {
            uint64_t s = 0;
            for (int i = 5; i >= 0; --i) s = (s << 8) | d[2 + i];
            return s;
        }
        default: return 0;
    }
}

uint32_t crc32(const uint8_t* d, size_t n) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ d[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

uint32_t adler32(const uint8_t* d, size_t n, uint32_t start) {
    uint32_t a = start & 0xFFFF, b = start >> 16;
    while (n) {
        const size_t run = n < 5552 ? n : 5552;   // the most bytes before b can overflow
        for (size_t i = 0; i < run; ++i) {
            a += d[i];
            b += a;
        }
        a %= 65521;
        b %= 65521;
        d += run;
        n -= run;
    }
    return (b << 16) | a;
}

bool gunzip(const uint8_t* d, size_t n, size_t limit, std::vector<uint8_t>& out, std::string& why) {
    out.clear();
    if (packing_of(d, n) != Packing::Gzip) {
        why = "not gzip data";
        return false;
    }
    // RFC 1952: ID1 ID2 CM FLG MTIME(4) XFL OS, then the optional fields FLG names.
    const uint8_t flg = d[3];
    size_t at = 10;
    const size_t end = n - 8;   // the CRC-32 and ISIZE trailer
    if (flg & 0xE0) {
        why = "gzip header has reserved flags set";
        return false;
    }
    if (flg & 4) {   // FEXTRA
        if (at + 2 > end) { why = "gzip header is cut short"; return false; }
        at += 2 + (size_t(d[at]) | size_t(d[at + 1]) << 8);
    }
    for (uint8_t bit : {uint8_t(8), uint8_t(16)}) {   // FNAME, FCOMMENT: NUL-terminated
        if (!(flg & bit)) continue;
        while (at < end && d[at] != 0) ++at;
        ++at;
    }
    if (flg & 2) {   // FHCRC
        if (at + 2 > end || (crc32(d, at) & 0xFFFF) != (uint32_t(d[at]) | uint32_t(d[at + 1]) << 8)) {
            why = "gzip header fails its CRC-16";
            return false;
        }
        at += 2;
    }
    if (at >= end) {
        why = "gzip header is cut short";
        return false;
    }
    const uint32_t size = le32(d + n - 4);
    const uint32_t want_crc = le32(d + n - 8);
    if (size > limit || size > std::numeric_limits<int>::max()) {
        why = "gzip data would unpack to " + mib(size) + ", over the decoder limit";
        return false;
    }
    if (n - at > std::numeric_limits<int>::max()) {
        why = "the compressed gzip stream is too large";
        return false;
    }
    out.resize(size);
    if (!deflate_exact(d + at, static_cast<int>(n - at), 8,
                       out.data(), static_cast<int>(size))) {
        out.clear();
        why = "gzip data is damaged or does not match its declared size";
        return false;
    }
    if (crc32(out.data(), out.size()) != want_crc) {
        out.clear();
        why = "gzip data fails its CRC-32";
        return false;
    }
    return true;
}

bool zlib_inflate(const uint8_t* d, size_t n, size_t size, size_t limit, std::vector<uint8_t>& out, std::string& why) {
    out.clear();
    if (n < 8 || n - 2 > std::numeric_limits<int>::max() ||
        (d[0] & 0x0F) != 8 || (d[0] >> 4) > 7 || (d[1] & 0x20) ||
        ((uint32_t(d[0]) << 8 | d[1]) % 31) != 0) {
        why = "not a zlib stream";
        return false;
    }
    if (size > limit || size > std::numeric_limits<int>::max()) {
        why = "zlib data would unpack to " + mib(size) + ", over the " + mib(limit) + " limit";
        return false;
    }
    out.resize(size);
    // Some Flash tools leave bytes after the Adler-32 (seen in the game's own CWS
    // movie): the checksum follows the stream, wherever the stream ends.
    int consumed = 0;
    if (!deflate_exact(d + 2, static_cast<int>(n - 2), 4,
                       out.data(), static_cast<int>(size), &consumed)) {
        out.clear();
        why = "zlib data is damaged or does not match its declared size";
        return false;
    }
    const uint8_t* a = d + 2 + consumed;
    const uint32_t checksum = uint32_t(a[0]) << 24 | uint32_t(a[1]) << 16 |
                              uint32_t(a[2]) << 8 | a[3];
    if (adler32(out.data(), out.size()) != checksum) {
        out.clear();
        why = "zlib data fails its Adler-32";
        return false;
    }
    return true;
}

bool brotli_decode(const uint8_t* d, size_t n, size_t size, size_t limit, std::vector<uint8_t>& out, std::string& why) {
    out.clear();
    const Brotli& b = brotli();
    if (!b.decompress) {
        why = b.status;
        return false;
    }
    if (size > limit) {
        why = "brotli data would unpack to " + mib(size) + ", over the " + mib(limit) + " limit";
        return false;
    }
    out.resize(size);
    size_t got = size;
    // The one-shot decoder fails (rather than growing) when the stream needs more room.
    const int r = b.decompress(n, d, &got, out.data());
    if (r != 1 || got != size) {
        out.clear();
        why = r != 1 ? "brotli data is damaged or longer than its header says" : "brotli data is shorter than its header says";
        return false;
    }
    return true;
}

bool brotli_available() { return brotli().decompress != nullptr; }
std::string brotli_status() { return brotli().status; }

Unpacked unpack(const uint8_t* d, size_t n, size_t limit) {
    Unpacked u;
    u.packing = packing_of(d, n);
    u.declared = declared_size(d, n);
    switch (u.packing) {
        case Packing::None:
            if (n > limit) {
                u.why = "over the " + mib(limit) + " limit";
                return u;
            }
            u.bytes.assign(d, d + n);
            u.ok = true;
            return u;
        case Packing::Gzip:
            u.ok = gunzip(d, n, limit, u.bytes, u.why);
            return u;
        case Packing::Brotli:
            if (u.declared > limit) {
                u.why = "brotli data would unpack to " + mib(u.declared) + ", over the " + mib(limit) + " limit";
                return u;
            }
            u.ok = brotli_decode(d + 8, n - 8, static_cast<size_t>(u.declared), limit, u.bytes, u.why);
            return u;
    }
    return u;
}

} // namespace castlemist::format::web
