/// @file
/// @brief One screenshot of the game with the place it was taken from, and our picture of that place:
///        what is kept of it, the small moves that line the two up, and the files it is saved in.
///
/// A saved pair is two files of one name: a PNG with the game's picture left and ours right, and a small
/// JSON file with the rest. Neither holds the character's name nor a folder of this PC.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/format/picture_compare.h"
#include "castlemist/format/sdk_image.h"

namespace castlemist::ui {

/// A camera in map space (up = -Z) that stands upright.
struct CompareCamera {
    float pos[3] = {};
    float dir[3] = {1, 0, 0};
    float fov = 0;   ///< up and down, radians
};

/// A small move of it: to its right, up and level ahead (map units); turned right, tilted up, a wider view (degrees).
struct CompareNudge {
    enum Part { Right, Up, Ahead, Turn, Tilt, Angle, Count };
    std::array<float, Count> by{};
    bool none() const;   ///< too small to see
};
CompareCamera nudged(const CompareCamera& start, const CompareNudge& n);
/// The nudge that takes @p start to @p now. A roll of @p now is not in it.
CompareNudge nudge_between(const CompareCamera& start, const CompareCamera& now);

struct ComparePair {
    std::string app;            ///< the version that drew ours
    uint32_t map_file = 0, map_id = 0;
    std::string map_name;
    CompareCamera camera;
    bool from_game = false;     ///< the camera is the game's own; else it was set by hand
    bool still = false;         ///< it stood still when the picture was taken
    bool just_started = false;  ///< there were no readings from before it
    float moved = 0, turned = 0, zoomed = 0;   ///< world::PickedMoment
    bool game_angle = false;    ///< the view angle is the game's too
    CompareNudge nudge;
    std::string picture;        ///< the game's file, its name only
    double taken = 0;           ///< seconds since 1970 (UTC)
    int width = 0, height = 0;
    std::string part;           ///< "day", "dusk", "night" or "dawn"; "" when it is not known
    double hour = -1;           ///< the game's, by the clock
    bool part_by_you = false;   ///< picked by hand
    std::string sky;            ///< what our view showed: "Day"
    std::string look;           ///< "In-game"
    std::vector<std::string> on;   ///< the switches that were on: "Fog", "Terrain"
    bool complete = false;      ///< everything of the map had loaded in ours
    castlemist::img::LineUp first;   ///< how the two lay before any nudge
};

std::string compare_pair_text(const ComparePair& p);
/// Null, with why, for a file that is none of ours.
std::optional<ComparePair> parse_compare_pair(const std::string& text, std::string& error);

struct SavedPair {
    std::filesystem::path file;   ///< the JSON; the PNG lies beside it
    ComparePair pair;
};
/// The pairs in @p folder, newest first. Files that are none are left out.
std::vector<SavedPair> list_compare_pairs(const std::filesystem::path& folder);
/// "2026-12-29 17.43.10 Queensdale", in this PC's time.
std::wstring compare_pair_name(const ComparePair& p);
/// Writes both files, under @p replace when that is one, else a new name in @p folder, which is made. "" or why not.
std::string save_compare_pair(const std::filesystem::path& folder, const std::filesystem::path& replace, const ComparePair& p,
                              const castlemist::img::Image& game, const castlemist::img::Image& ours, std::filesystem::path& saved);
/// The two pictures of a saved pair. "" or why not.
std::string load_compare_pictures(const SavedPair& s, castlemist::img::Image& game, castlemist::img::Image& ours);

/// @brief What several measurements of one thing agree on: the mean, when there are three or more, one part of
///        it is over its @p limit, and none is far from that mean. Null when they differ or are all small.
template <size_t N>
std::optional<std::array<double, N>> steady_offset(const std::vector<std::array<double, N>>& all, const std::array<double, N>& limit) {
    if (all.size() < 3) return std::nullopt;
    std::array<double, N> mean{};
    for (const auto& a : all)
        for (size_t k = 0; k < N; ++k) mean[k] += a[k] / static_cast<double>(all.size());
    bool any = false;
    for (size_t k = 0; k < N; ++k) {
        const double m = mean[k] < 0 ? -mean[k] : mean[k];
        if (m <= limit[k]) continue;
        for (const auto& a : all)
            if (const double d = a[k] - mean[k]; (d < 0 ? -d : d) > limit[k] + m / 4) return std::nullopt;
        any = true;
    }
    return any ? std::optional(mean) : std::nullopt;
}

} // namespace castlemist::ui
