/// @file
/// @brief The Map window's layer "What changed": the open map against what it was before a game update
///        (world/map_changes.h), painted over it (castlemist/ui/shell_map_changes.h is what the shell sees of it).
///
/// While it is off nothing of it runs and the view draws as without it. The comparing and the models of what is
/// gone are done on a worker; every member of MapWinChanges runs on the UI thread.
///
/// @warning Not a public header -- internal to `src/ui/` (and its tests).

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/native/gw2dat.h"
#include "castlemist/render/world_changes.h"
#include "castlemist/render/world_markers.h"
#include "castlemist/world/map_changes.h"
#include "castlemist/world/world_scene.h"

namespace castlemist::render { class WorldView; }

namespace castlemist::ui {

/// @brief What a map is compared with.
struct MapBefore {
    std::string revision;      ///< the notes of that version of the game (db/map_note_store.h)
    std::string dat_path;      ///< another Gw2.dat
    uint32_t stand_in = 0;     ///< another map of the open Gw2.dat
    bool operator==(const MapBefore&) const = default;
    bool any() const { return !revision.empty() || !dat_path.empty() || stand_in; }
};

/// @brief The colour of a change, 0xRRGGBB: the list and the picture have the same.
uint32_t change_color(const castlemist::world::MapChange& c);

/// @brief The shapes of all changes, and which belong to each.
struct MapChangeShapes {
    std::vector<castlemist::render::WorldChangeShape> shapes;
    std::vector<std::pair<uint32_t, uint32_t>> of;   ///< by change: the first one, and how many
};
/// @param before_shown @p scene is the map as it was, not as it is
/// @param model a model by its file id, ready to draw, or null: that one gets a box. Asked once for each.
MapChangeShapes change_shapes(const castlemist::world::MapChanges& changes, const castlemist::world::WorldScene& scene, bool before_shown,
                              const std::function<std::shared_ptr<const castlemist::render::PreparedModel>(uint32_t)>& model);
/// @brief Lines from where a thing was to where it is, and round what has no shape of its own (zones, water, markers).
/// @p chosen: the change that has its words beside it, or -1.
castlemist::render::WorldMarkerSet change_signs(const castlemist::world::MapChanges& changes, const castlemist::world::Terrain& ground, int chosen);

class MapWinChanges {
public:
    explicit MapWinChanges(uint32_t map_file);
    ~MapWinChanges();
    MapWinChanges(const MapWinChanges&) = delete;
    MapWinChanges& operator=(const MapWinChanges&) = delete;

    struct Choice {
        MapBefore before;
        std::string name;    ///< "The game of 2026-12-15"
    };
    /// What the worker needs of the program, read on the UI thread.
    struct Env {
        std::string index;       ///< the open index, "" for none
        std::string revision;    ///< and the version it is of
    };

    /// On while its list is open.
    void show(bool on);
    bool shown() const { return on_; }
    /// The versions the notes know, the newest first, and the file and the map picked by hand.
    const std::vector<Choice>& choices() const { return choices_; }
    int choice() const { return choice_; }
    void pick(int choice);
    void pick(const MapBefore& before);
    /// The view shows the map as it was: set before the first tick().
    void set_before_shown(bool on) { before_shown_ = on; }
    bool before_shown() const { return before_shown_; }
    /// The old map's own file is there, so the view can show it: where in the open Gw2.dat, unless before() is another one.
    bool can_show_before() const { return result_ && result_->can_show_before; }
    std::optional<MftData> old_entry() const { return result_ ? result_->old_entry : std::nullopt; }
    MapBefore before() const { return choice_ >= 0 ? choices_[static_cast<size_t>(choice_)].before : MapBefore{}; }

    struct Frame {
        castlemist::render::WorldView* view = nullptr;
        std::shared_ptr<const castlemist::world::WorldScene> scene;
        std::shared_ptr<Gw2Dat> dat;     ///< what the scene came from
        std::string today;               ///< the open Gw2.dat
        float scale = 1;
    };
    /// Every frame. True: the view has to draw again.
    bool tick(const Frame& f, const std::function<Env()>& env);
    void device_reset() { told_ = false; }

    bool working() const { return on_ && work_ && !result_; }
    /// Why there is nothing to compare, or what went wrong. "": all is well.
    const std::string& note() const { return note_; }
    const castlemist::world::MapChanges* changes() const { return result_ && result_->error.empty() ? &result_->changes : nullptr; }
    int chosen() const { return chosen_; }
    void choose(int change);
    /// Another number whenever the list has something new to show, and for every window.
    uint64_t stamp() const { return stamp_; }

private:
    struct Result {
        castlemist::world::MapChanges changes;
        MapChangeShapes shapes;
        std::string error;
        bool can_show_before = false;
        std::optional<MftData> old_entry;
    };
    struct Work {
        std::atomic<bool> stop{false};
        std::mutex lock;
        std::shared_ptr<const Result> result;
    };
    void read_choices(const Env& env);
    void start(const Frame& f, const Env& env);
    void drop();
    static void compare(const Frame& f, const Env& env, const MapBefore& before, uint32_t file, bool before_shown, const std::atomic<bool>& stop, Result& out);
    void paint(const Frame& f);

    uint32_t file_;
    bool on_ = false, told_ = true, read_ = false, before_shown_ = false;
    std::vector<Choice> choices_;
    int choice_ = -1, chosen_ = -1;
    float scale_ = 1;
    uint64_t stamp_;
    std::string note_;
    std::shared_ptr<Work> work_;
    std::shared_ptr<const Result> result_;
};

/// The open index and its version, for tick().
MapWinChanges::Env map_changes_env();

/// @brief What the next Map window of @p file compares with, and whether it shows the map as it was.
struct MapChangesStart {
    uint32_t file = 0;
    MapBefore before;
    bool before_shown = false;
    std::optional<MftData> old_entry;   ///< where the old map is, when that is the open Gw2.dat
};
/// Kept for the open the caller makes next.
void start_map_changes(MapChangesStart start);
/// Makes the new window's. For the map as it was @p dat_path or @p old_entry say where that is; else they stay.
std::unique_ptr<MapWinChanges> take_map_changes(uint32_t file, std::string& dat_path, std::optional<MftData>& old_entry);

} // namespace castlemist::ui
