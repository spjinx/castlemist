/// @file
/// @brief The exports' PNG work: a fast encoder, one PNG per picture per export, and
///        the use of all cores for it (nine tenths of an export's time is PNG encoding).
/// @ingroup exportgltf

#pragma once

#include "castlemist/extract/model_types.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace castlemist::exportgltf {

/// @brief @p pixels (width x height, @p channels 1..4 bytes per texel, rows packed, row 0
///        first) as a PNG: the bytes stbi_write_png_to_mem writes at its defaults, several
///        times faster. Empty for a bad size. Safe on any thread.
std::vector<uint8_t> encode_png_bytes(int width, int height, int channels, const uint8_t* pixels);

/// The most bytes the export's parallel work holds at once (beside the model itself).
inline constexpr size_t kParallelBytes = size_t{1} << 30;

/// @brief Runs fn(0) .. fn(n - 1) on all cores but one, the caller's thread included, and
///        returns when all are done. @p bytes (optional) is the memory item i needs: items
///        wait while more than kParallelBytes are in use, except that one always runs.
///        The first exception stops the rest and is thrown again here. Once @p cancel (optional)
///        is set no further item starts: the caller asks it again after this.
void parallel_for(size_t n, const std::function<void(size_t)>& fn, const std::function<size_t(size_t)>& bytes = {},
                  const std::atomic<bool>* cancel = nullptr);

using PngBytes = std::shared_ptr<const std::vector<uint8_t>>;

/// @brief The PNGs of one export by their pixels: the same picture is encoded once.
///        Thread-safe; a second caller for a picture waits for the first.
class PngCache {
public:
    /// The PNG of @p rgba (RGBA8, row 0 first). Empty bytes when the size is wrong; never null.
    PngBytes get(int width, int height, const std::vector<uint8_t>& rgba);
    size_t encoded() const;   ///< pictures encoded so far

private:
    mutable std::mutex mu_;
    std::map<std::string, std::shared_future<PngBytes>> byPixels_;
};

/// @brief What the writers of one export share, all made from the same ModelPreview
///        (GltfExportOptions::pngs).
struct ExportPngs {
    PngCache cache;
    /// Per ModelPreview::textures entry its PNG (null: no decoded pixels), or empty.
    std::vector<PngBytes> textures;
    /// Per material its glTF metal-rough map, where `ready` (a null png: it has none).
    struct MetalRough { bool ready = false; uint8_t uv = 0; PngBytes png; };
    std::vector<MetalRough> metalRough;

    /// Fills @ref textures on all cores. Once @p cancel is set the rest stay null.
    void encode_textures(const std::vector<ModelTextureCPU>& from, const std::atomic<bool>* cancel = nullptr);
};

}  // namespace castlemist::exportgltf
