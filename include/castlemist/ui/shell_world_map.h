/// @file
/// @brief Tools > World map for the shell: the game's own map of the world, from the archive alone.
///
/// The model behind the window (src/shell/world_map_window.cpp): which piece of the world is on
/// screen, which tiles it needs (drawn on workers by castlemist/world/world_paint.h), which names and
/// markers the game shows at that zoom, what is under the mouse, and the search. Nothing here goes
/// online, and nothing is hidden as "not explored": the archive does not know what a player has seen.
///
/// Pixels here are the window's own (before the screen's scaling), as the game's zoom steps are meant.
#pragma once

#include "castlemist/format/world_map.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/world/world_paint.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// The piece of the world on screen.
struct WorldView {
    double x = 0, y = 0;     ///< units at the top left corner
    double scale = 20;       ///< units for one pixel
    double w = 0, h = 0;     ///< pixels
    format::WorldRect rect() const { return {x, y, x + w * scale, y + h * scale}; }
    double zoom() const { return format::world_zoom(scale); }
};
/// Closer than the game goes (1): a pixel of the finest picture is this much of a unit.
inline constexpr double kNearestScale = 0.25;
/// The scale that shows all of @p bounds, but never less far than the game goes when they are larger.
double farthest_scale(const format::WorldRect& bounds, double w, double h);
/// Moves the view so that it does not leave @p bounds; the middle when all of them fit.
WorldView inside_bounds(WorldView v, const format::WorldRect& bounds);
/// @p notches of the wheel closer (or farther when below zero); the spot at pixel (@p px, @p py) stays there.
WorldView zoomed(WorldView v, double notches, double px, double py, const format::WorldRect& bounds);
/// The whole of @p at in the middle, with some room around it.
WorldView showing(WorldView v, const format::WorldRect& at, const format::WorldRect& bounds);

/// What the switches say.
struct WorldShow {
    std::array<bool, format::kMarkerKinds> kinds = {true, true, true, true, true, true, true, true, true, true, true};
    bool names = true;
    world::WorldLayers layers;
    bool operator==(const WorldShow&) const = default;
};

struct WorldText {
    enum class Kind : uint8_t { World, Region, Map, Area, Point };
    uint64_t id = 0;         ///< the same name has the same number at every zoom
    Kind kind = Kind::Map;
    std::string text, sub;   ///< sub: a map's levels
    double x = 0, y = 0;     ///< its middle, in units
    float size = 14;         ///< the letters, in pixels
    float strength = 1;
    bool operator==(const WorldText&) const = default;
};
struct WorldIcon {
    uint32_t marker = 0;     ///< in WorldMap::markers.all
    int place = 0;           ///< in WorldFloor::places
    uint32_t file = 0;       ///< the picture
    double x = 0, y = 0;     ///< its middle, in units
    float side = 32;         ///< pixels
    float strength = 1;      ///< 0.4 on another floor, as in the game
    int spot = -1;           ///< in WorldMapTool::spots(): a dot, and not one of the game's markers
    bool operator==(const WorldIcon&) const = default;
};
/// @brief The names and markers inside @p at, for the zoom of @p scale: the game's own rule (each has
///        four strengths, one for each zoom step), and nothing gives way to another.
void world_signs(const format::WorldMap& map, size_t floor, const format::WorldRect& at, double scale, const WorldShow& show,
                 std::vector<WorldText>& texts, std::vector<WorldIcon>& icons);

/// One line of the search.
struct WorldFound {
    std::string name, line;   ///< "Shaemoor Waypoint", "Waypoint, Queensdale"
    int floor = 0, place = 0;
    int marker = -1;          ///< -1: the map itself
};
class WorldSearch {
public:
    WorldSearch() = default;
    explicit WorldSearch(const format::WorldMap& map);
    /// Every word of @p typed is in the name; names that start with it come first, maps before the rest.
    std::vector<WorldFound> find(const std::string& typed, size_t most = 60) const;
    size_t size() const { return all_.size(); }

private:
    struct One { WorldFound what; std::string key; int rank = 0; };
    std::vector<One> all_;
};

// ---------------------------------------------------------------- tool --

struct WorldSignSheet;

class WorldMapTool {
public:
    enum Changed : unsigned { View = 1, Tiles = 2, Signs = 4, Card = 8, Status = 16, Floors = 32, Found = 64, Here = 128, Archive = 256 };   // Archive: nothing on show is of the open archive
    using Picture = ripper::ImageRgba;

    /// Where the Map Window's camera is.
    struct Camera {
        uint32_t map_file = 0;
        float pos[3] = {};
        float ahead[2] = {};     ///< the way it looks, in map space
    };
    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;                          ///< "" when none is open
        std::function<uint64_t()> archive;                              ///< another number: another archive, which tick() then reads
        std::function<Picture(Gw2Dat& dat, uint32_t file, int side)> picture;   ///< on a worker
        /// The Map Window looks there. @p guess: the height is a guess, the ground nearest to it counts.
        std::function<void(uint32_t file, const float pos[3], bool guess)> open_map;
        /// The Map Window opens there and flies the game's own way at vista @p vista.
        std::function<void(uint32_t file, const float pos[3], uint32_t vista)> fly;
        std::function<std::optional<Camera>()> camera;                  ///< none while no map is open
        /// Makes what the window draws of a tile's pixels (kWorldTileSide squared, RGBA). On a worker.
        std::function<std::shared_ptr<void>(std::vector<uint8_t>&& rgba)> tile;
    };
    static Host app_host();

    struct TileKey {
        int floor = 0;
        world::WorldTile tile;
        uint8_t layers = 0;
        auto operator<=>(const TileKey&) const = default;
    };
    struct Tile {
        TileKey key;
        std::shared_ptr<void> made;   ///< Host::tile's
    };
    struct Picked {
        bool any = false;
        std::string title, line, more;   ///< "Shaemoor Waypoint", "Waypoint, Queensdale", "Levels 1 to 15"
        std::string link;                ///< "" for one without a chat link
        bool can_open = false;
        uint32_t vista = 0;              ///< a vista's number, on a map that can be opened; else 0
        double x = 0, y = 0;             ///< on the world map
        int place = -1, marker = -1;
        bool whole = false;              ///< the whole map was picked by its name: no spot to mark
        int spot = -1;                   ///< in spots()
    };
    /// Places another window wants to see here, all on one map: where a prop stands.
    struct Spots {
        std::string name;                        ///< "Palm tree"
        std::string map;                         ///< "Queensdale"
        uint32_t map_file = 0;
        std::vector<std::array<float, 3>> at;    ///< in that map's own numbers
        int current = -1;                        ///< the one to mark
        std::function<void(size_t spot)> open;   ///< shows one in 3D
    };
    struct HereMark {
        bool any = false;                ///< a map is open and it is on this floor
        bool elsewhere = false;          ///< a map is open; it is on another floor or world
        double x = 0, y = 0, degrees = 0;   ///< 0: north, clockwise
        bool operator==(const HereMark&) const = default;
    };
    /// Most a tile store holds, in bytes, unless one screen needs more.
    static constexpr size_t kTileBytes = size_t{128} << 20;

    explicit WorldMapTool(Host host);
    ~WorldMapTool();
    WorldMapTool(const WorldMapTool&) = delete;
    WorldMapTool& operator=(const WorldMapTool&) = delete;

    std::function<void(unsigned changed)> on_change;

    void start();
    /// Takes in what the workers have done and looks at the camera. True while more is on its way: call again soon.
    bool tick();

    // The view.
    void resize(double w, double h, double pixels_per_px);
    void drag(double dx, double dy);   ///< pixels the hand moved
    void zoom(double notches, double px, double py);
    void show_all();
    void look_at(double x, double y, double scale);
    const WorldView& view() const { return view_; }
    std::array<double, 2> anchor() const { return anchor_; }   ///< the pixel that stands still in a zoom
    bool gliding() const { return glide_; }                    ///< the last change was a zoom

    // Worlds and floors.
    const std::vector<format::WorldChoice>& worlds() const { return worlds_; }
    int world() const { return world_; }
    int floor() const { return floor_; }          ///< in WorldMap::floors; -1 before they are read
    void pick_world(int world);
    void pick_floor(int floor);

    const WorldShow& show() const { return show_; }
    void set_show(const WorldShow& show);

    std::vector<Tile> tiles() const;              ///< what to draw, the coarse ones first
    const std::vector<WorldText>& texts() const { return texts_; }
    const std::vector<WorldIcon>& icons() const { return icons_; }
    const Picture* icon(uint32_t file) const;
    WorldSignSheet sign_sheet() const;     ///< icons() in one picture

    // The mouse.
    void point(double px, double py, bool in);
    const std::string& pointed() const { return pointed_; }       ///< the marker's name under the mouse
    void click(double px, double py);
    const Picked& picked() const { return picked_; }
    void unpick();
    void open_3d();
    void fly_vista();
    const HereMark& here() const { return here_; }
    /// Goes to where the Map Window's camera is.
    void show_camera();
    /// Goes there and marks them with dots, now or once the lists are read. The map may have no place here.
    void show_spots(Spots spots);
    /// Marks another of them.
    void pick_spot(size_t spot);
    void clear_spots();
    const Spots& spots() const { return spots_; }
    /// "41 places of Palm tree in Queensdale", or that the map is not here; "" without any.
    std::string spots_line() const;

    void search(const std::string& typed);
    const std::vector<WorldFound>& found() const { return found_; }
    void go(size_t found);
    void go_to(WorldFound f);

    std::string status() const;
    std::string problem() const { return problem_; }
    bool reading() const { return reading_; }
    const format::WorldMap* map() const { return map_.get(); }
    struct Times {
        double read = 0, first = 0, sharp = 0;    ///< ms from start(): the lists, the first picture, a view without stand-ins
        size_t tiles = 0, bytes = 0, most_bytes = 0;
    };
    const Times& times() const { return times_; }
    bool sharp() const { return missing_ == 0 && !reading_; }

private:
    struct Impl;
    void emit(unsigned changed);
    void read_again();
    void come_back();
    void moved(unsigned also = 0);
    void plan();
    bool signs();
    void pick_place(int place, int marker, double x, double y);
    format::WorldRect bounds() const;
    std::optional<std::pair<format::WorldSpot, std::array<double, 2>>> camera_spot(const Camera& c) const;
    std::string where(double x, double y) const;
    int icon_at(double px, double py) const;   ///< in icons_; -1
    format::WorldSpot spots_place(int floor) const;   ///< the place of their map; floor -1: there is none
    void add_spots(const format::WorldRect& at);
    void go_to_spots();

    Host host_;
    std::shared_ptr<const format::WorldMap> map_;
    std::vector<format::WorldChoice> worlds_;
    WorldSearch search_;
    std::vector<WorldFound> found_;
    std::string typed_, problem_, pointed_;
    WorldView view_;
    double dpi_ = 1;
    std::array<double, 2> anchor_{};
    bool glide_ = false;
    int world_ = 0, floor_ = -1;
    WorldShow show_;
    uint64_t archive_ = 0;           ///< the one the lists are read from
    struct Back {                    ///< what was on show of the archive before; by its floor, which has no other name
        int32_t number = 0;
        double width = 0;
        std::string name;
        WorldView view;
    };
    std::optional<Back> back_;
    std::vector<WorldText> texts_;
    std::vector<WorldIcon> icons_;
    struct SignsOf {                 ///< what texts_ and icons_ were made for
        std::shared_ptr<const format::WorldMap> map;
        int floor = -1;
        double scale = 0, dpi = 1;
        WorldShow show;
        format::WorldRect at;
    } signs_of_;
    std::map<uint32_t, Picture> pictures_;
    Picked picked_;
    Spots spots_;
    bool spots_due_ = false;         ///< to go there once the lists are read and the window has its size
    HereMark here_;
    std::array<double, 2> mouse_{};
    bool mouse_in_ = false, reading_ = false, dirty_ = false, go_to_camera_ = false;
    size_t missing_ = 0;
    std::chrono::steady_clock::time_point started_, looked_;
    Times times_;
    std::unique_ptr<Impl> impl_;   // last: its workers use the rest
};

/// Signs in one picture (RGBA), each on whole pixels.
struct WorldSignSheet {
    format::WorldRect at;        ///< where it lies, in units
    int w = 0, h = 0;            ///< 0: there is no sign
    std::vector<uint8_t> px;
};
/// @brief Paints @p icons in their order, the last on top. @p pixels_per_px: their sides are in the
///        window's pixels, the picture has the screen's.
WorldSignSheet paint_signs(const std::vector<WorldIcon>& icons, const std::map<uint32_t, WorldMapTool::Picture>& pictures, double units_per_pixel, double pixels_per_px);

} // namespace castlemist::ui::shell
