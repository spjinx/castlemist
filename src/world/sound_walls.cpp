/// @file
/// @brief Walls and water between the listener and a sound (world/sound_walls.h).
#include "castlemist/world/sound_walls.h"

#include "castlemist/world/frame.h"
#include "castlemist/world/ground_kinds.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace castlemist::world {

namespace {

constexpr float kUnits = 1.0f / static_cast<float>(kMetresPerMapUnit);
/// The rays go to points up to so far from the sound, never lower than it: most things stand on the ground.
constexpr float kAround = 0.3f * kUnits;
/// ... and end so far before it.
constexpr float kShort = 0.3f * kUnits;
/// The change from clear to dull takes 0.2 s: so much of it in one step.
constexpr float kGlide = 0.5f;

} // namespace

float wall_loss(float metres, bool same_place) {
    const float t = std::clamp((metres - kWallNearMetres) / (kWallFarMetres - kWallNearMetres), 0.0f, 1.0f);
    return same_place ? 0.3f + 0.5f * t : 0.75f + 0.2f * t;
}

float water_loss(float metres) { return 0.95f * std::clamp((metres - 1.0f) / 4.0f, 0.0f, 1.0f); }

PropHulls::PropHulls(const WorldScene& scene) : things_(scene.collision.instances.size()) {
    for (const PropInstance& p : scene.props) own_.push_back(p.own);
    for (size_t i = 0; i < things_; ++i) {
        const CollisionInstance& c = scene.collision.instances[i];
        if (is_unseen_wall(c)) unseen_.push_back(static_cast<uint32_t>(i));
        else if (c.token) hulls_[c.token].push_back(static_cast<uint32_t>(i));
    }
}

const std::vector<uint32_t>* PropHulls::of(uint32_t prop) const {
    if (prop >= own_.size() || !own_[prop]) return nullptr;
    const auto it = hulls_.find(own_[prop]);
    return it != hulls_.end() ? &it->second : nullptr;
}

SoundWalls::SoundWalls(PropHulls hulls, uint32_t seed) : hulls_(std::move(hulls)), through_(hulls_.things(), 0), random_(seed) {
    for (const uint32_t t : hulls_.unseen()) through_[t] = 1;
}

void SoundWalls::step(const CollisionIndex* index, const Areas& rooms, const WaterBody* water, const float ear[3], const std::vector<WallTarget>& targets,
                      double most_ms) {
    struct One { const WallTarget* target; Seen* seen; float wall, water; };
    rays_ = 0;
    std::map<uint64_t, Seen> seen;
    const bool wet = water && !water->empty();
    const bool earWet = wet && water->contains(ear);
    const int earRoom = room_at(rooms, ear);
    std::vector<One> turn;
    const auto glide = [](float& amount, float to, float most) { amount += std::clamp(to - amount, -most, most); };
    for (const WallTarget& t : targets) {
        const float metres = std::hypot(t.pos[0] - ear[0], t.pos[1] - ear[1], t.pos[2] - ear[2]) * static_cast<float>(kMetresPerMapUnit);
        float loss = 0;
        if (wet && water->contains(t.pos) != earWet) loss = water_loss(std::fabs(t.pos[2] - ear[2]) * static_cast<float>(kMetresPerMapUnit));
        const auto was = seen_.find(t.key);
        const auto [now, fresh] = seen.try_emplace(t.key, was != seen_.end() ? was->second : Seen{0, loss});   // a new one starts as the water has it
        if (!fresh) continue;
        if (index && t.walls && metres >= kWallNearMetres && metres <= kWallFarMetres)
            turn.push_back({&t, &now->second, wall_loss(metres, room_at(rooms, t.pos) == earRoom), loss});
        else {
            now->second.hits = 0;
            glide(now->second.amount, loss, kGlide);
        }
    }
    seen_ = std::move(seen);
    if (!turn.empty()) {
        std::sort(turn.begin(), turn.end(), [](const One& a, const One& b) { return a.target->key < b.target->key; });
        size_t at = static_cast<size_t>(std::lower_bound(turn.begin(), turn.end(), next_, [](const One& a, uint64_t key) { return a.target->key < key; }) - turn.begin());
        std::uniform_real_distribution<float> any(-1.0f, 1.0f);
        const size_t n = std::min(turn.size() * kWallTurns, kWallRays);
        const float most = std::min(kGlide * static_cast<float>(turn.size()) / static_cast<float>(std::min(n, pace_)), 1.0f);   // between two rays of one sound
        const auto start = std::chrono::steady_clock::now();
        pace_ = kWallRays;
        for (; rays_ < n; ++rays_, ++at) {
            if (rays_ && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() > most_ms) {
                pace_ = rays_;
                break;
            }
            const One& one = turn[at % turn.size()];
            const WallTarget& t = *one.target;
            const float to[3] = {t.pos[0] + any(random_) * kAround, t.pos[1] + any(random_) * kAround, t.pos[2] - std::fabs(any(random_)) * kAround};
            float way[3] = {to[0] - ear[0], to[1] - ear[1], to[2] - ear[2]};
            const float length = std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]) - kShort;
            const std::vector<uint32_t>* own = hulls_.of(t.prop);
            const auto open = [&](uint8_t v) { for (size_t i = 0; own && i < own->size(); ++i) through_[(*own)[i]] = v; };
            open(1);
            const bool hit = length > 0 && index->raycast(ear, way, length, kHitAll, &through_).has_value();
            open(0);
            one.seen->hits = hit ? std::min(one.seen->hits + 1, kWallHits) : 0;
            glide(one.seen->amount, std::min(one.water + (one.seen->hits >= kWallHits ? one.wall : 0.0f), 1.0f), most);
        }
        next_ = turn[at % turn.size()].target->key;
    }
    dull_.clear();
    for (const auto& [key, s] : seen_)
        if (s.amount > 0.001f) dull_[key] = s.amount;
}

} // namespace castlemist::world
