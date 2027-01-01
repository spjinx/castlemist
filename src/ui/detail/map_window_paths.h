/// @file
/// @brief The Map window's paths: up to twenty of them, each with a creature that walks it
///        (castlemist/world/path_follower.h, castlemist/ripper/path_figure.h). They are gone with the window.
///
/// Without a path nothing here runs and the map is drawn as without this. Every member runs on the UI thread; the
/// models are read on another.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/npc/catalogue.h"
#include "castlemist/render/world_markers.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/path_follower.h"
#include "castlemist/world/world_scene.h"

struct Gw2Dat;

namespace castlemist::ui {

/// @brief Who walks.
struct PathCreature {
    uint32_t file = 24958;                     ///< its model; 0: dressed from `npc`
    std::string name = "Wolf";
    std::shared_ptr<const castlemist::npc::NpcRecord> npc;   ///< from the NPC catalogue; null: the model alone
    float walk = castlemist::world::kCreatureWalk, run = castlemist::world::kCreatureRun;   ///< inches a second
    float size = 1;                             ///< it is drawn this many times as big
    bool same(const PathCreature& o) const { return file == o.file && (npc ? npc->id : 0) == (o.npc ? o.npc->id : 0) && size == o.size; }
};

/// @brief One thing a run without a window does with the paths.
struct PathStepAsked {
    PathCreature who;
    bool run = false, round = false;
    std::vector<castlemist::world::PathPoint> points;
};
/// @brief GW2_MAPWIN_PATHS: "24958 run round 10,20,-30 40,20,-30; 24958 ...". What it can't read is left out; its
///        other parts, such as "at:3" and "lines", are the capture's.
std::vector<PathStepAsked> path_steps(const std::string& text);

/// @brief The paths as signs over the view. @p chosen has the bright line.
struct PathDrawn {
    const castlemist::world::PathFollower* follower = nullptr;
    bool chosen = false;
};
castlemist::render::WorldMarkerSet path_signs(const std::vector<PathDrawn>& paths);

/// @brief What is said of a path under its creature's name: its length, or what is wrong. @p trouble gets whether it is that.
std::string path_words(const castlemist::world::PathFollower& path, bool run, bool* trouble = nullptr);

class MapWinPaths {
public:
    static constexpr size_t kMost = 20;

    MapWinPaths(std::shared_ptr<Gw2Dat> dat, uint64_t archive, uint64_t gen);
    ~MapWinPaths();
    MapWinPaths(const MapWinPaths&) = delete;
    MapWinPaths& operator=(const MapWinPaths&) = delete;

    size_t count() const;
    size_t points(int path) const;   ///< how many it has
    /// @brief A new path without a point; -1 with twenty there.
    int add(const PathCreature& who);
    void set_points(int path, std::vector<castlemist::world::PathPoint> points);
    void remove(int path);
    void clear();
    void set_run(int path, bool on);
    void set_round(int path, bool on);

    /// @brief The one that is drawn now: a click sets its next point. -1: none.
    int drawing() const;
    /// @brief A new path to draw, or with nullopt the end of it: one without a point goes away.
    bool draw(const std::optional<PathCreature>& who);
    void take_back();   ///< the last point of the one that is drawn
    int chosen() const;
    void choose(int path);

    struct Row {
        std::string name, words;
        bool trouble = false;    ///< the words say what is wrong
        bool run = false, round = false;
    };
    Row row(int path) const;
    /// @brief The middle of its points and how far they reach, to fly there. False without one.
    bool place(int path, float at[3], float& reach) const;

    struct Frame {
        castlemist::render::WorldView* view = nullptr;
        std::shared_ptr<const castlemist::world::WorldScene> scene;
        std::shared_ptr<const castlemist::world::CollisionIndex> coll;   ///< null: still being built
        castlemist::render::WorldCamera cam;
        float aspect = 1, scale = 1;
        float seconds = 0;           ///< since the last frame; 0: they stand still
        uint64_t shown_stamp = 0;    ///< another number: other things of the map are solid now
        bool sounds = false;
        bool flight = false;         ///< a vista's flight is on: no lines then
    };
    /// @brief Every frame. True: the view has to draw again.
    bool tick(const Frame& f);
    /// @brief A click at that pixel while drawing. "" when it set a point, else why not.
    std::wstring click(const Frame& f, int x, int y);
    /// @brief The lines and points show while the list of the paths is open.
    void show_lines(bool on);
    void device_reset();
    bool loading() const;
    /// @brief Another number whenever the list has something new to show, and for every window.
    uint64_t stamp() const;

    /// @brief For a run without a window: they go @p seconds on without a picture, and with @p on false none is on show.
    void pass(float seconds);
    void show(bool on, const Frame& f);
    /// @brief What each does, one line each.
    std::string report() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

}   // namespace castlemist::ui
