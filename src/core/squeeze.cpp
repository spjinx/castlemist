/// @file
/// @brief Compression with the Windows Compression API (castlemist/core/squeeze.h).

#include "castlemist/core/squeeze.h"

#include <windows.h>

#include <compressapi.h>

namespace castlemist::core {
namespace {
// The header of MinGW wants the bytes it only reads as writable.
void* only_read(std::span<const uint8_t> bytes) { return const_cast<uint8_t*>(bytes.data()); }
} // namespace

std::vector<uint8_t> squeeze(std::span<const uint8_t> bytes) {
    COMPRESSOR_HANDLE h = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &h)) return {};
    std::vector<uint8_t> out;
    SIZE_T size = 0;
    // The first call only says how much room it can need.
    if (!Compress(h, only_read(bytes), bytes.size(), nullptr, 0, &size) && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        out.resize(size);
        if (Compress(h, only_read(bytes), bytes.size(), out.data(), out.size(), &size)) out.resize(size);
        else out.clear();
    }
    CloseCompressor(h);
    return out;
}

std::optional<std::vector<uint8_t>> unsqueeze(std::span<const uint8_t> bytes, size_t most) {
    DECOMPRESSOR_HANDLE h = nullptr;
    if (bytes.empty() || !CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &h)) return std::nullopt;
    std::optional<std::vector<uint8_t>> out;
    SIZE_T size = 0;
    if (!Decompress(h, only_read(bytes), bytes.size(), nullptr, 0, &size) && GetLastError() == ERROR_INSUFFICIENT_BUFFER && size <= most) {
        std::vector<uint8_t> got(size);
        if (Decompress(h, only_read(bytes), bytes.size(), got.data(), got.size(), &size) && size == got.size()) out = std::move(got);
    }
    CloseDecompressor(h);
    return out;
}

} // namespace castlemist::core
