/// @file
/// @brief The Map window's tools: the collision by kind of ground, the walls you can not see, the measuring
///        tape and the place flown to by name (castlemist/ui/shell_map_tools.h is what the shell sees of it).
///
/// While nothing of it is on, tick() does nothing and the view draws as without it.
/// Every member runs on the UI thread.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/render/world_markers.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/ground_kinds.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/world_scene.h"

namespace castlemist::ui {

using MapPoint = std::array<float, 3>;   ///< map space, inches, up = -Z

/// @brief The numbers of a measured way: its points in order.
struct MapMeasure {
    double way = 0, flat = 0;          ///< along every leg; as seen from above
    double direct = 0;                 ///< from the first point to the last
    double up = 0;                     ///< how much higher the last one is
    double slope = 0, steepest = 0;    ///< degrees, up is plus: from the first to the last; the steepest leg
};
MapMeasure measure_way(const std::vector<MapPoint>& points);
/// @brief "1,234 (31.3 m)".
std::string measure_length(double units);
/// @brief What the panel shows, a name and its number a row. Empty under two points.
std::vector<std::pair<std::string, std::string>> measure_rows(const std::vector<MapPoint>& points);
/// @brief The same as lines to copy, and the points.
std::string measure_text(const std::vector<MapPoint>& points);
/// @brief The way as signs over the view: a dot for each point, a line and the length of each leg.
/// @p goal: a place with a name, drawn beside it.
castlemist::render::WorldMarkerSet measure_signs(const std::vector<MapPoint>& points, const MapPoint* goal, const std::wstring& name);

/// @brief The kind of ground a ray hit, in words: "Stone, 12° steep".
std::string ground_words(const castlemist::world::GroundTable& kinds, const castlemist::world::WorldScene& scene,
                         const castlemist::world::RayHit& hit);

class MapWinTools {
public:
    // What the user set. After a change: changed().
    bool by_kind = false;    ///< the Collision layer's look
    int only = -1;           ///< the one kind it shows, a place in kinds().kinds; -1: all
    bool coloured = false;     ///< its colours show now
    bool props_back = false;   ///< the props went off for the colours, and come back after them
    bool walls = false;      ///< the layer of the walls you can not see
    bool measuring = false;
    bool watch = false;      ///< somebody reads what the pointer is on

    void changed() { told_ = false; ++stamp_; }
    /// Goes up whenever a panel has something new to show.
    uint64_t stamp() const { return stamp_; }
    /// A new device: the view has to be told again.
    void device_reset() { told_ = signs_told_ = false; }

    struct Frame {
        castlemist::render::WorldView* view = nullptr;
        const castlemist::world::WorldScene* scene = nullptr;
        const castlemist::world::CollisionIndex* coll = nullptr;   ///< null: still being built
        castlemist::render::WorldCamera cam;
        const castlemist::world::MapShown* shown = nullptr;        ///< null: all of the map
        uint64_t shown_stamp = 0;
        float scale = 1;
    };
    /// Every frame. True: the view has to draw again.
    bool tick(const Frame& f);
    /// A click at that pixel while measuring. "" when it set a point, else why not.
    std::wstring click(const Frame& f, int x, int y);
    const std::vector<MapPoint>& points() const { return points_; }
    void set_points(std::vector<MapPoint> points);
    void clear_points() { set_points({}); }
    /// The place flown to, drawn until another one or none.
    void set_goal(std::optional<MapPoint> at, std::wstring name = {});
    bool has_goal() const { return goal_.has_value(); }
    void pointer(int x, int y) { px_ = x, py_ = y, on_view_ = true; }
    void pointer_left() { on_view_ = false; }

    /// The kinds of this map and how many triangles of each are on it now. Read when first asked for.
    void read(const castlemist::world::WorldScene& scene);
    bool have_kinds() const { return have_; }
    const castlemist::world::GroundTable& kinds() const { return kinds_; }
    const std::vector<uint64_t>& counts() const { return counts_; }
    const castlemist::world::UnseenWalls& unseen() const { return unseen_; }
    const std::string& under() const { return under_; }   ///< the ground under the pointer; "": none

private:
    std::optional<castlemist::world::RayHit> look(const Frame& f, int x, int y) const;
    void point_at_ground(const Frame& f);

    castlemist::world::GroundTable kinds_;
    std::vector<uint64_t> counts_;
    castlemist::world::UnseenWalls unseen_;
    std::vector<uint8_t> through_;   ///< per collision instance: a wall you can not see
    bool have_ = false, told_ = true, signs_told_ = true;
    uint64_t stamp_ = 1, counted_ = UINT64_MAX;
    std::vector<MapPoint> points_;
    std::optional<MapPoint> goal_;
    std::wstring goal_name_;
    float scale_ = 1;
    int px_ = 0, py_ = 0;
    bool on_view_ = false;
    std::array<float, 14> looked_{};   ///< the pointer and the camera under_ is of
    std::string under_;
};

} // namespace castlemist::ui
