/// @file
/// @brief Where a map has water (see castlemist/world/water_body.h).

#include "castlemist/world/water_body.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace castlemist::world {

namespace {
constexpr float kMax = std::numeric_limits<float>::max();
constexpr uint32_t kSeaEverywhere = 1;   // `havk` flags
constexpr uint32_t kDryRoom = 1;         // a volume's flags
} // namespace

bool WaterBody::Body::over(float x, float y) const {
    if (sea) return true;
    if (x < lo[0] || x > hi[0] || y < lo[1] || y > hi[1]) return false;
    bool in = false;
    const size_t n = outline.size() / 2;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const float ax = outline[2 * i], ay = outline[2 * i + 1], bx = outline[2 * j], by = outline[2 * j + 1];
        if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax) in = !in;
    }
    return in;
}

bool WaterBody::Body::holds(const float p[3]) const {
    return top <= p[2] && (sea || (p[2] <= bottom && over(p[0], p[1])));
}

void WaterBody::set(const Water& water) {
    bodies_.clear();
    if (water.hasHavkSurfaceZ && (water.havkFlags & kSeaEverywhere) && std::isfinite(water.havkSurfaceZ)) {
        Body b;
        b.sea = true;
        b.top = water.havkSurfaceZ;
        b.bottom = kMax;
        bodies_.push_back(b);
    }
    for (const auto& v : water.volumes) {
        const size_t n = v.vertices.size() / 2;
        if (n < 3 || !std::isfinite(v.verticalRange[0]) || !std::isfinite(v.verticalRange[1])) continue;
        Body b;
        b.dry = (v.flags & kDryRoom) != 0;
        b.top = v.verticalRange[0];
        b.bottom = v.verticalRange[1];
        b.outline.assign(v.vertices.begin(), v.vertices.begin() + static_cast<std::ptrdiff_t>(2 * n));
        for (int c = 0; c < 2; ++c) {
            b.lo[c] = kMax;
            b.hi[c] = -kMax;
            for (size_t i = 0; i < n; ++i) {
                b.lo[c] = std::min(b.lo[c], b.outline[2 * i + static_cast<size_t>(c)]);
                b.hi[c] = std::max(b.hi[c], b.outline[2 * i + static_cast<size_t>(c)]);
            }
        }
        bodies_.push_back(std::move(b));
    }
    for (size_t i = 0; i < bodies_.size(); ++i)
        for (size_t j = 0; j < bodies_.size(); ++j) {
            Body& a = bodies_[i];
            const Body& b = bodies_[j];
            if (i != j && (a.sea || b.sea || (a.lo[0] <= b.hi[0] && b.lo[0] <= a.hi[0] && a.lo[1] <= b.hi[1] && b.lo[1] <= a.hi[1])))
                a.touching.push_back(j);
        }
}

bool WaterBody::border(const Body& b, float x, float y, float z) const {
    const float p[3] = {x, y, z};
    bool wet = false;
    for (const size_t k : b.touching) {
        const Body& o = bodies_[k];
        if (!o.holds(p)) continue;
        if (o.dry) return false;
        if (b.dry) wet = true;                                             // the room's wall has water behind it
        else if (std::fabs(z - b.top) > 1e-6f || o.top != b.top) return false;   // inside a neighbour's water
    }
    return !b.dry || wet;
}

float WaterBody::surface(const float p[3]) const {
    // Walking down from the sky: the last place above `p` where water ended and where it began, and the next beginning.
    float ended = -kMax, began = -kMax, next = kMax;
    for (const Body& b : bodies_) {
        if (!b.over(p[0], p[1])) continue;
        const float start = b.dry ? b.bottom : b.top, end = b.dry ? b.top : b.bottom;
        if (end <= p[2] && end > ended && end > began && border(b, p[0], p[1], end)) ended = end;
        const bool above = start <= p[2] && start > began && start > ended;
        const bool below = start >= p[2] && start < next;
        if ((above || below) && border(b, p[0], p[1], start)) {
            if (above) began = start;
            if (below) next = start;
        }
    }
    if (began >= ended && began > -kMax) return began;
    return next < kMax ? next : kNone;
}

}  // namespace castlemist::world
