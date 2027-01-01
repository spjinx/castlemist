/// @file
/// @brief castlemist/world/map_wind.h: the client's numbers (0x140c968a0, 0x140c72f00, 0x140c72fd0).

#include "castlemist/world/map_wind.h"

#include <algorithm>
#include <cmath>

namespace castlemist::world {
namespace {

constexpr float kDegrees = 360.0f / 256;             ///< of a byte
constexpr float kSpeed = 2000.0f / 256;              ///< units a second of a byte
constexpr float kRadians = 3.14159265f / 180;

/// A soft wave from 0 to 1 and back, one for each whole @p x.
float wave(double x) {
    const auto t = static_cast<float>(std::fabs((x - std::floor(x)) * 2 - 1));
    return t * t * (3 - 2 * t);
}

/// How rough the gusts are, 0 to 1.
float rough(const WindNumbers& w) { return std::pow(std::clamp(w.gustFreq / 10, 0.0f, 1.0f), 0.6f); }

/// Where a wind blows to before it strays.
void way_of(const WindNumbers& w, float dir[3]) {
    const float az = w.azimuth * kRadians, el = w.elevation * kRadians;
    dir[0] = std::cos(az) * std::cos(el), dir[1] = std::sin(az) * std::cos(el), dir[2] = std::sin(el);
}

} // namespace

void WindNumbers::add(const WindNumbers& o, float w) {
    for (const auto n : {&WindNumbers::azimuth, &WindNumbers::elevation, &WindNumbers::noise, &WindNumbers::speed,
                         &WindNumbers::gust, &WindNumbers::gustFreq, &WindNumbers::gustSpeed})
        this->*n += o.*n * w;
}

WindNumbers wind_numbers(const castlemist::model::Extractor::MapWind& w) {
    WindNumbers n;
    n.azimuth = w.azimuth * kDegrees;
    n.elevation = w.elevation * kDegrees;
    n.noise = w.noise / 256.0f;
    n.speed = w.speed * kSpeed;
    n.gust = w.gust * kSpeed;
    n.gustFreq = w.gustFreq * (10.0f / 256);
    n.gustSpeed = w.hasGustSpeed ? w.gustSpeed * (2.0f / 256) : 1.0f;
    return n;
}

WindNumbers wind_by_day(const std::vector<castlemist::model::Extractor::MapWind>& slots, float day) {
    WindNumbers n;
    if (slots.empty()) return n;
    day = std::clamp(day, 0.0f, 1.0f);
    if (day > 0) n.add(wind_numbers(slots[0]), day);
    if (day < 1) n.add(wind_numbers(slots[slots.size() > 1 ? 1 : 0]), 1 - day);
    return n;
}

WindRange wind_range(const castlemist::model::Extractor::MapSky& sky) {
    WindRange out;
    float& most = out.most;
    const auto take = [&](const std::vector<castlemist::model::Extractor::MapWind>& slots) {
        for (size_t i = 0; i < std::min<size_t>(slots.size(), 2); ++i) most = std::max(most, wind_numbers(slots[i]).speed + wind_numbers(slots[i]).gust);
    };
    take(sky.wind);
    for (const auto* zone : sky.shownZones()) take(zone->wind);
    const WindNumbers day = wind_by_day(sky.wind, 1);
    out.usual = day.speed + 0.4f * day.gust;   // the gusts' mean is a third to a half of their strength
    way_of(day, out.way);
    return out;
}

double gusts_gone(const WindNumbers& w, double seconds) {
    return seconds * w.gustSpeed * 0.2 * (0.19 + 0.81 * rough(w));
}

WindNow wind_at(const WindNumbers& w, double seconds, double gone) {
    WindNow out;
    float dir[3];
    way_of(w, dir);
    float side[3] = {static_cast<float>(std::sin(seconds)), static_cast<float>(std::sin(0.7 * seconds + 1.6)),
                     static_cast<float>(std::cos(0.85 * seconds))};
    const float n = std::max(std::hypot(side[0], side[1], side[2]), 1e-6f);
    const float along = (side[0] * dir[0] + side[1] * dir[1] + side[2] * dir[2]) / n;
    for (int k = 0; k < 3; ++k) out.dir[k] = dir[k] + (side[k] / n - dir[k] * along - dir[k]) * w.noise;
    const float len = std::hypot(out.dir[0], out.dir[1], out.dir[2]);
    for (int k = 0; k < 3; ++k) out.dir[k] = len > 1e-4f ? out.dir[k] / len : dir[k];
    out.speed = w.speed;
    if (w.gust > 0) {
        // Waves of a random length, blended from one to the next; the rougher, the longer they stay high.
        const double x = gone / 0.7, k = std::floor(x);
        const auto length = [](double i) { return i * 0.618034 - std::floor(i * 0.618034) + 0.32; };
        const auto b = static_cast<float>(x - k);
        const float a0 = wave(gone * length(k)), a1 = wave(gone * length(k + 1));
        const float v = std::pow(std::max(a0 + (a1 - a0) * (b * b * (3 - 2 * b)), 1e-4f), 1 / (0.26f + 0.74f * rough(w)));
        out.gust = (v + 0.01f) * w.gust;
    }
    return out;
}

WindNow wind_at(const WindNumbers& w, double seconds) { return wind_at(w, seconds, gusts_gone(w, seconds)); }

WindNow WindGusts::at(const WindNumbers& w, double seconds) {
    const double pace = gusts_gone(w, 1);
    // Back in time or far ahead is another moment, not the next picture; a wind that comes up has always blown.
    if (!(pace_ > 0) || seconds < seconds_ || seconds > seconds_ + 2) {
        start_ = 0, from_ = 0, pace_ = pace;
    } else if (pace != pace_) {
        from_ = gone_, start_ = seconds_, pace_ = pace;
    }
    seconds_ = seconds;
    gone_ = from_ + (seconds - start_) * pace_;
    return wind_at(w, seconds, gone_);
}

} // namespace castlemist::world
