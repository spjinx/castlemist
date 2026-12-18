/// @file
/// @brief The cmaC model-to-collision manifest.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace castlemist::format {

struct CollisionManifestEntry {
    std::string asset_path;       ///< The developer's path, in UTF-8.
    uint32_t model_file_id = 0;
    uint32_t collision_file_id = 0;
    std::vector<float> scales;
};

enum class CollisionManifestRead { Ok, NotManifest, Unsupported, Malformed };

inline constexpr size_t kMaxCollisionManifestEntries = 32768;
inline constexpr size_t kMaxCollisionManifestPathBytes = 4u << 20;

/// Reads the main v1 chunk of a decompressed cmaC packfile. The template must describe
/// the expected field layout. On failure, @p out is empty. Null references are fileId 0.
/// A path that is not valid UTF-16 or is longer than 1,024 units is dropped from its row
/// alone: the row is kept with an empty path and its references, and @p dropped_paths,
/// when given, counts it.
CollisionManifestRead read_collision_manifest(const std::vector<uint8_t>& bytes,
                                              const nlohmann::json& tpl,
                                              std::vector<CollisionManifestEntry>& out,
                                              size_t* dropped_paths = nullptr);

} // namespace castlemist::format
