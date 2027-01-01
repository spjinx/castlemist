/// @file
/// @brief The echo of a place on a map, found the way the game does: rays all around the listener, how
///        far they get, and how much the things they hit swallow (docs/research/gw2-sound-echo.md).
///
/// The rays, the statistics and the formulas are the client's (read from its code). Three things are
/// ours: the terrain counts as dirt, a changed place glides instead of the client's 0.75 s ramps, and
/// the rays go against the map's collision as Castlemist reads it.
/// @ingroup world
#pragma once

#include "castlemist/native/gw2_reverb.hpp"
#include "castlemist/world/walk.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace castlemist::world {

inline constexpr int kEchoColumns = 16, kEchoRows = 11, kEchoRays = kEchoColumns * kEchoRows;
inline constexpr float kEchoRayMetres = 200.0f;
/// A hit nearer than this is a near one.
inline constexpr float kEchoNearMetres = 15.0f;
/// Fewer rays that count than this say nothing.
inline constexpr size_t kEchoLeastRays = 15;

/// Ray @p i (0 .. kEchoRays - 1): unit, map space (up = -Z). 16 directions around, 11 heights from 20 degrees
/// below the horizon to 80 above.
void echo_ray(int i, float dir[3]);

/// What a surface swallows of a sound; `known` false = a surface with no material.
struct EchoSurface {
    bool known = false;
    float low = 0, middle = 0, high = 0;
};

/// What one ray found.
struct EchoRay {
    bool counts = false;    ///< false: not cast yet, or it hit a surface with no material
    bool hit = false;
    float metres = 0;
    EchoSurface surface;
};

struct EchoStats {
    size_t rays = 0, hits = 0, nearHits = 0, farHits = 0;
    float low = 0, middle = 0, high = 0, all = 0;   ///< what the hits swallow, on average; `all` over the three
    float nearAll = 0, farAll = 0;                  ///< ... of the near and the far ones
    float distance = 0, farDistance = 0, most = 0;  ///< metres: average, average of the far ones, the longest
};
EchoStats echo_stats(const std::vector<EchoRay>& rays);

/// @brief The echo the client makes of @p s; none with too few rays.
std::optional<castlemist::audio::ReverbNumbers> echo_of(const EchoStats& s);

/// @brief Casts the rays, a few at a time, and keeps the last answer of each.
class EchoScan {
public:
    /// @param surfaces by the surface number of a hit (RayHit::surface). @param ground the terrain.
    EchoScan(std::vector<EchoSurface> surfaces, EchoSurface ground) : surfaces_(std::move(surfaces)), ground_(ground) {}
    /// Casts the next @p count rays from @p ear (map space).
    void step(const CollisionIndex& index, const float ear[3], int count);
    /// Once around: every ray was cast at least once.
    bool whole() const { return cast_ >= static_cast<size_t>(kEchoRays); }
    /// The echo of the place now; none before the first time around.
    std::optional<castlemist::audio::ReverbNumbers> numbers() const;
    EchoStats stats() const { return echo_stats(rays_); }

private:
    std::vector<EchoSurface> surfaces_;
    EchoSurface ground_;
    std::vector<EchoRay> rays_ = std::vector<EchoRay>(kEchoRays);
    int next_ = 0;
    size_t cast_ = 0;
};

} // namespace castlemist::world
