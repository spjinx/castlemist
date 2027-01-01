/// @file
/// @brief Makes small files of our own smaller, with the compressor that comes with Windows (LZMS).
/// @ingroup core
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace castlemist::core {

/// @brief @p bytes, smaller. Empty when Windows cannot do it.
std::vector<uint8_t> squeeze(std::span<const uint8_t> bytes);
/// @brief What squeeze() was given. None: damaged, or it would be more than @p most bytes.
std::optional<std::vector<uint8_t>> unsqueeze(std::span<const uint8_t> bytes, size_t most);

} // namespace castlemist::core
