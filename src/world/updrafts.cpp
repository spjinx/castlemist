/// @file
/// @brief The updrafts of castlemist/world/updrafts.h.

#include "castlemist/world/updrafts.h"

#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace castlemist::world {

namespace {

constexpr float kUpright = 0.9f;   // ours: the cosine of how far a column may lean
constexpr float kDies = 0.84f;     // ours: what is left of the drift after a step, as the glider's fall

/// A column as its model is made: how wide, and how far it goes up and down from where it is placed.
/// Most have a second file, the same but for its number.
struct Column {
    uint32_t file, twin;
    float radius, up, down;
};
constexpr Column kColumns[] = {
    {958674, 2859871, 217, 1335, 422},    // weak
    {958676, 2859851, 217, 1453, 526},    // strong
    {958678, 2859825, 100, 1054, 250},    // no name in the list, made as the next but one
    {958681, 2859835, 217, 1453, 526},    // medium
    {1195783, 2859867, 100, 1054, 250},   // one tall streak
    {1493094, 2859802, 217, 2000, 190},   // sulfur
    {1109791, 2859859, 152, 484, 175},    // thin: short, medium, tall
    {1195773, 2859855, 152, 969, 351},
    {1195779, 2859863, 152, 1453, 526},
    {1195765, 2859843, 303, 484, 175},    // normal
    {1195761, 2859839, 303, 969, 351},
    {1109785, 2859847, 303, 1453, 526},
    {1195743, 2859819, 607, 484, 175},    // fat
    {1195739, 2859815, 607, 969, 351},
    {1195747, 2859823, 607, 1453, 526},
    {1195730, 2859807, 607, 2907, 1053},  // fat, twice and four times as tall
    {1195735, 2859811, 607, 5813, 2106},
    {3098366, 0, 152, 484, 175},          // thin and short, fat and short, with less in them
    {1999354, 2900098, 607, 484, 175},
};

const Column* column_of(uint32_t file) {
    if (!file) return nullptr;
    const auto at = std::find_if(std::begin(kColumns), std::end(kColumns), [file](const Column& c) { return c.file == file || c.twin == file; });
    return at == std::end(kColumns) ? nullptr : at;
}

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

}  // namespace

bool is_updraft_model(uint32_t fileId) { return column_of(fileId) != nullptr; }

std::vector<Updraft> updrafts_of(const WorldScene& scene) {
    std::vector<const Column*> kinds;
    for (const PropModel& m : scene.models) kinds.push_back(column_of(m.fileId));
    std::vector<Updraft> out;
    for (size_t i = 0; i < scene.props.size(); ++i) {
        const PropInstance& p = scene.props[i];
        const Column* c = p.model < kinds.size() ? kinds[p.model] : nullptr;
        if (!c) continue;
        const float* side = p.world;
        const float* down = p.world + 8;   // the model's +Z; up is -Z
        const float wide = std::sqrt(dot(side, side)), tall = std::sqrt(dot(down, down));
        if (!(wide > 0) || !(tall > 0) || down[2] < kUpright * tall) continue;
        Updraft u;
        for (int k = 0; k < 3; ++k) {
            u.from[k] = p.world[12 + k] + down[k] * c->down;
            u.to[k] = p.world[12 + k] - down[k] * c->up;
        }
        u.radius = c->radius * wide;
        u.prop = static_cast<uint32_t>(i);
        out.push_back(u);
    }
    return out;
}

WindAt wind_at(const std::vector<Updraft>& all, const float at[3]) {
    WindAt w;
    for (const Updraft& u : all) {
        float way[3], off[3];
        for (int k = 0; k < 3; ++k) way[k] = u.to[k] - u.from[k], off[k] = at[k] - u.from[k];
        const float length = std::sqrt(dot(way, way));
        if (!(length > 0) || !(u.radius > 0)) continue;
        for (float& v : way) v /= length;
        const float along = std::clamp(dot(off, way), 0.0f, length);
        for (int k = 0; k < 3; ++k) off[k] -= way[k] * along;   // from its nearest point to here
        const float far = std::sqrt(dot(off, off));
        if (far > u.radius) continue;
        w.inside = true;
        // The outer part pulls in, the more the nearer to the rim; never along its way.
        const float pull = std::max(0.0f, far / u.radius - updraft::kInner) / (1 - updraft::kInner) * updraft::kPull;
        const float lengthwise = dot(off, way);
        for (int k = 0; k < 3; ++k) {
            w.push[k] += way[k] * updraft::kPush;
            if (far > 0) w.push[k] -= (off[k] - way[k] * lengthwise) / far * pull;
        }
    }
    return w;
}

bool GliderWind::blow(const float middle[3], float speed[3]) {
    const float own[2] = {speed[0], speed[1]};
    for (int k = 0; k < 2; ++k) speed[k] += drift_[k];
    const WindAt w = all_.empty() ? WindAt{} : wind_at(all_, middle);
    const float push[3] = {w.push[0], w.push[1], -w.push[2]};   // up is positive in a speed
    const float strong = std::sqrt(dot(push, push));
    if (w.inside && strong > 0) {
        // Along the wind nobody gets faster than its top speed; who was faster stays as fast.
        const float before = dot(speed, push) / strong, most = std::max(updraft::kTop, std::sqrt(dot(speed, speed)));
        for (int k = 0; k < 3; ++k) speed[k] += push[k];
        const float over = dot(speed, push) / strong - std::max(before, updraft::kTop);
        if (over > 0)
            for (int k = 0; k < 3; ++k) speed[k] -= push[k] / strong * over;
        // And all in all not faster than that, or than it was.
        if (const float now = std::sqrt(dot(speed, speed)); now > most)
            for (int k = 0; k < 3; ++k) speed[k] *= most / now;
    }
    for (int k = 0; k < 2; ++k) {
        drift_[k] = (speed[k] - own[k]) * kDies;
        if (std::fabs(drift_[k]) < 0.01f) drift_[k] = 0;
    }
    return w.inside;
}

}  // namespace castlemist::world
