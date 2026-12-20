/// @file
/// @brief Bounded unpacking for the web browser's files: gzip and zlib (stb's inflate)
///        and Chromium's brotli resources (the brotli decoder library, loaded at run
///        time when it is there).
/// @ingroup format
///
/// Every function here reads untrusted bytes from the archive. Each one learns the
/// unpacked size first (gzip's ISIZE trailer, the 6-byte size of Chromium's brotli
/// header, a SWF header's file length), refuses it above the caller's limit, then
/// inflates into a buffer of exactly that size: a stream that would produce more fails
/// instead of growing the buffer, so a compression bomb costs at most @p limit bytes.
///
/// Brotli is optional, as the Bink runtime is: nothing is linked. The decoder is the
/// brotli project's own libbrotlidec (MIT licence), looked for as libbrotlidec.dll
/// (MSYS2's name, copied next to the executable by the build when it finds one) or
/// brotlidec.dll in the executable's folder only (never the DLL search path); a
/// candidate without BrotliDecoderDecompress is skipped. Without it a brotli resource
/// reports why it is not shown and everything else still works.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::format::web {

/// The default ceiling for one unpacked resource.
constexpr size_t kMaxUnpacked = size_t(64) << 20;

/// How a Chromium resource is stored.
enum class Packing {
    None,
    Gzip,     ///< 1F 8B: a gzip member (RFC 1952)
    Brotli,   ///< 1E 9B, then the unpacked size as 6 little-endian bytes, then a brotli stream
};
/// "gzip", "brotli"; "" for None.
const char* packing_label(Packing p);
/// How @p d is stored, by its first bytes.
Packing packing_of(const uint8_t* d, size_t n);
/// The unpacked size the stored form declares (gzip's ISIZE, Chromium's brotli size);
/// 0 when it does not say (None, or too short to hold one).
uint64_t declared_size(const uint8_t* d, size_t n);

struct Unpacked {
    bool ok = false;
    Packing packing = Packing::None;
    uint64_t declared = 0;          ///< what the header said
    std::vector<uint8_t> bytes;     ///< the unpacked bytes (a copy for Packing::None)
    std::string why;                ///< when !ok: "brotli decoder not available", "gzip data is damaged", ...
};
/// @p d unpacked: gzip and brotli as packing_of() says, else copied as it is. Fails
/// (with Unpacked::why) when the declared size is over @p limit, when the stream does
/// not produce exactly that many bytes, or when brotli is needed and missing.
Unpacked unpack(const uint8_t* d, size_t n, size_t limit = kMaxUnpacked);

/// A gzip member into @p out (the size from ISIZE, at most @p limit); the CRC-32 is
/// checked. False with @p why otherwise.
bool gunzip(const uint8_t* d, size_t n, size_t limit, std::vector<uint8_t>& out, std::string& why);
/// A zlib stream (RFC 1950) that must unpack to exactly @p size bytes (at most
/// @p limit); its Adler-32 is checked, and bytes after it are ignored (some Flash
/// tools leave padding). False with @p why otherwise.
bool zlib_inflate(const uint8_t* d, size_t n, size_t size, size_t limit, std::vector<uint8_t>& out, std::string& why);
/// A raw brotli stream that must unpack to exactly @p size bytes (at most @p limit).
bool brotli_decode(const uint8_t* d, size_t n, size_t size, size_t limit, std::vector<uint8_t>& out, std::string& why);

/// Whether the brotli decoder library loaded (tried once, on the first call).
bool brotli_available();
/// "libbrotlidec 1.1.0 (C:\...\libbrotlidec.dll)", or why it is missing.
std::string brotli_status();

/// CRC-32 (the gzip/PNG polynomial).
uint32_t crc32(const uint8_t* d, size_t n);
/// Adler-32 from @p start (zlib's is 1; V8's snapshot checksum starts at 0).
uint32_t adler32(const uint8_t* d, size_t n, uint32_t start = 1);

} // namespace castlemist::format::web
