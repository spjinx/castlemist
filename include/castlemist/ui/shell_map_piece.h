/// @file
/// @brief Map Window > Export a piece: the map from above, a rectangle drawn on it, and what it holds.
///
/// PieceChooser is the mouse's side of it: the view on the map and the rectangle, without a window. MapPieceTool
/// reads the map on a worker as an export would (what is on the map, the homestead layout), draws it, counts what the
/// rectangle holds and starts the export (world/map_piece.h cuts it out). src/shell/piece_window.cpp shows it.
///
/// Positions are the map's own (x east, y north); pixels are the picture's, from its top left corner.
#pragma once

#include "castlemist/world/map_piece.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct Gw2Dat;

namespace castlemist::world { struct HomesteadPlan; }

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// The view on a map from above and the rectangle drawn on it.
class PieceChooser {
public:
    using Rect = world::PieceRect;
    /// What the mouse is over, or holds.
    enum class Grip : uint8_t { None, Outside, Inside, W, E, S, N, SW, SE, NW, NE };

    void set_map(const float bounds[4]);   ///< shows all of it
    void resize(double w, double h);
    bool ready() const { return map_[2] > map_[0] && w_ > 0 && h_ > 0; }

    double map_x(double px) const { return left_ + px * scale_; }
    double map_y(double py) const { return top_ - py * scale_; }
    double px_x(double x) const { return (x - left_) / scale_; }
    double px_y(double y) const { return (top_ - y) / scale_; }
    double scale() const { return scale_; }   ///< map units for one pixel
    /// What the picture shows: x0, y0, x1, y1.
    Rect view() const;

    void show_all();
    void show_rect();                                    ///< the rectangle in the middle, with room around it
    void zoom(double notches, double px, double py);     ///< that spot stays under the mouse
    void pan(double dx, double dy);                      ///< in pixels, as the hand moves

    Grip grip(double px, double py) const;
    void press(double px, double py);
    void move(double px, double py);
    void release();
    bool held() const { return held_ != Grip::None; }

    const std::optional<Rect>& rect() const { return rect_; }
    /// Whole map units, inside the map. One that lies fully outside it is not taken (false).
    bool set_rect(const Rect& r);
    /// A square around (@p x, @p y), pushed into the map where it would reach out of it.
    void around(double x, double y, double size);

private:
    void keep_view();
    double map_[4] = {0, 0, 0, 0};
    double w_ = 0, h_ = 0, left_ = 0, top_ = 0, scale_ = 1;
    std::optional<Rect> rect_, before_;
    Grip held_ = Grip::None;
    double from_[2] = {0, 0};
    bool moved_ = false;
};

/// The map drawn from its heights: hills by their shade, water, holes, a dot for each prop and each plant.
/// @p view is x0, y0, x1, y1. RGBA, solid.
std::vector<uint8_t> draw_map_from_above(const world::WorldScene& scene, const world::PieceRect& view, int w, int h);

/// About how many bytes an export of this takes, with the .fbx files or without. From measured whole-map exports.
uint64_t piece_disk_bytes(const world::PieceCounts& n, bool fbx);
/// "150 x 120 m"; below 10 m with one decimal.
std::string piece_size_text(const world::PieceRect& r);

// ---------------------------------------------------------------- tool --

class MapPieceTool {
public:
    enum Changed : unsigned { State = 1, Picture = 2, Counts = 4 };
    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;                       ///< "" when none is open
        std::function<std::string(uint32_t file)> words;             ///< what is on the map (world::keep_state)
        std::function<std::shared_ptr<const world::HomesteadPlan>(uint32_t file)> homestead;
        std::function<std::string(uint32_t file)> map_name;          ///< "" while not known
        std::function<bool(uint32_t file, float pos[3])> camera;     ///< false without a camera on this map
        std::function<bool()> exporting;                             ///< a map export runs
        std::function<void(uint32_t file, const world::PieceRect& r, bool to_middle, bool unity)> start_export;
    };
    static Host app_host();
    /// The next exports go to @p folder and ask for no place (the window's tour); empty: they ask again.
    static void answer_folder(const std::filesystem::path& folder);

    /// One picture of the map, and the part of the map it shows.
    struct View {
        world::PieceRect at{};
        int w = 0, h = 0;
        std::vector<uint8_t> rgba;
    };

    MapPieceTool(uint32_t map_file, Host host = app_host());
    ~MapPieceTool();
    MapPieceTool(const MapPieceTool&) = delete;
    MapPieceTool& operator=(const MapPieceTool&) = delete;
    std::function<void(unsigned changed)> on_change;

    void start();
    void tick();                                 ///< takes in what the worker has done; call it often
    PieceChooser chooser;                        ///< in the window's own pixels
    double pixel_ratio = 1;                      ///< the screen's pixels for one of these
    void view_changed();                         ///< the view moved: draws it again
    void rect_changed();                         ///< counts again
    /// The square of @p metres around the Map Window's camera. False without one.
    bool around_camera(double metres);

    bool reading() const { return reading_; }
    bool ready() const { return ready_; }
    const std::string& problem() const { return problem_; }
    uint32_t file() const { return file_; }
    std::string title() const;
    bool has_picture() const { return has_picture_; }   ///< the game's own picture of this map
    bool drawing() const { return drawing_ || !has_picture_; }
    void set_drawing(bool on);
    const std::shared_ptr<const View>& picture() const { return view_; }

    bool counting() const { return counting_; }
    const std::optional<world::PieceCounts>& counts() const { return counts_; }
    std::string holds_text() const;              ///< "342 props of 96 models, 1,204 plants"
    std::string disk_text() const;
    std::string cut_text() const;                ///< how the edge is cut
    std::string status() const;
    bool can_export() const;
    void export_piece(bool to_middle, bool unity);
    bool exporting() const { return host_.exporting && host_.exporting(); }

private:
    struct Impl;
    void emit(unsigned changed) { if (on_change) on_change(changed); }
    Host host_;
    uint32_t file_;
    std::shared_ptr<Impl> impl_;   ///< the worker has a share of it
    bool reading_ = false, ready_ = false, has_picture_ = false, drawing_ = false, counting_ = false, started_ = false;
    float square_ = 0;   ///< the side of a ground square, map units
    std::string problem_, words_;
    std::shared_ptr<const world::HomesteadPlan> homestead_;
    std::shared_ptr<const View> view_;
    std::optional<world::PieceCounts> counts_;
};

} // namespace castlemist::ui::shell
