/// @file
/// @brief Tools > Museum for the shell: the pieces of castlemist/format/museum.h as cards in rooms,
///        and the one picked large: a model in 3D, a picture or a map as a picture.
///
/// Every picture is drawn from the user's archive on workers. A piece the archive does not have
/// (an update took it away) is left out, and the status says how many.
#pragma once

#include "castlemist/format/museum.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_collectibles.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct Gw2Dat;
struct ModelPreview;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// Where a card is among rooms of @p counts cards, @p cols in a row.
struct MuseumPlace {
    int heads = 0;   ///< headings above it, its own room's too
    int rows = 0;    ///< full rows of cards above it
};
MuseumPlace museum_place(const std::vector<int>& counts, int cols, int at);
/// The card one step from @p at: @p dx along, @p dy rows down, into the next room when this one ends.
int museum_step(const std::vector<int>& counts, int cols, int at, int dx, int dy);

/// Pictures side by side on one of @p w x @p h, each as large as fits. See-through where none is;
/// small ones grow in whole steps, so that their pixels stay sharp.
ripper::ImageRgba museum_sheet(const std::vector<ripper::ImageRgba>& pictures, int w, int h);

// ---------------------------------------------------------------- tool --

class MuseumTool {
public:
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, View = 8 };
    using Picture = ripper::ImageRgba;
    using Answer = CollectibleTool::Answer;

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::vector<uint32_t>(Gw2Dat* dat, const museum::Piece& piece)> there;       ///< on a worker
        /// At most @p side wide and high; "" with an empty one: it did not open. On a worker.
        std::function<Picture(Gw2Dat* dat, museum::Kind kind, uint32_t file, int side, std::string& note)> picture;
        std::function<Answer(Gw2Dat* dat, uint32_t file)> model;                                   ///< on a worker
        std::function<void(uint32_t file)> open_file;
        std::function<void(uint32_t file)> open_map;
    };
    static Host app_host();

    /// A line at the left: a room, or all of them.
    struct SideRow {
        int room = -1;
        std::string label;
        size_t count = 0;
        bool current = false;
    };
    /// A room with something to show.
    struct RoomRow {
        std::string name, about;
        std::vector<size_t> cards;   ///< in shown()
    };
    struct Card {
        std::string title, sure;
    };
    struct Picked {
        bool any = false;
        std::string title, about;
        std::string sure, sure_text;   ///< "Likely"; what it means
        std::string line;              ///< "Model 58652 · Odd things"
        std::string step;              ///< "2 of 8", "All 8"; "" for one file
        std::string open;              ///< what the button says
        size_t files = 0, at = 0;      ///< which of its files is on show; with several, `files` is all of them side by side
        museum::Kind kind = museum::Kind::Model;
    };
    static constexpr int kCardW = 176, kCardH = 124, kLargeSide = 960;
    static constexpr size_t kLargeKept = 24;

    explicit MuseumTool(Host host);
    ~MuseumTool();
    MuseumTool(const MuseumTool&) = delete;
    MuseumTool& operator=(const MuseumTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t at)> on_card;   ///< that card has its picture now

    void start();
    /// Makes the 3D view, a child of @p top.
    void attach(HWND top);
    ModelSurface* surface() { return surface_.get(); }

    std::vector<SideRow> side() const;
    void pick_room(int room);   ///< -1: all
    int room() const { return room_; }
    void search(const std::string& typed);

    size_t shown() const { return shown_.size(); }
    std::vector<RoomRow> rooms() const;
    std::vector<int> counts() const;   ///< cards of each of rooms()
    Card card(size_t at) const;
    /// Null while it is drawn, without pixels when the piece did not open.
    const Picture* card_picture(size_t at) const;

    int picked_card() const { return picked_card_; }
    void pick(int at);
    const Picked& picked() const { return picked_; }
    /// Another of its files.
    void step_file(int by);
    void open();

    bool has_view() const { return surface_ && surface_->has_model(); }
    /// The picture of a picked map or picture; null for a model and while it is drawn.
    const std::shared_ptr<const Picture>& large() const { return large_now_; }
    /// What stands there while nothing is to be seen.
    std::string view_text() const;

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return checking_ || drawing_ || loading_; }
    bool loading() const { return loading_; }
    size_t cards_waiting() const { return waiting_.size() + (drawing_ ? 1 : 0); }

private:
    struct Impl;
    void emit(unsigned changed);
    void check();
    void list();
    void next_card();
    void show_picked();
    void load();
    void timer(UINT_PTR id);
    const museum::Piece* piece() const;
    uint32_t file_on_show() const;   ///< 0: all of them

    Host host_;
    std::vector<std::vector<uint32_t>> files_;   ///< by piece: those the archive has
    std::vector<size_t> shown_;                  ///< in museum::pieces()
    std::map<size_t, Picture> cards_;            ///< by piece
    std::vector<size_t> waiting_;                ///< pieces without a card yet; the next one last
    char_editor::RecentCache<std::shared_ptr<const Picture>> large_{kLargeKept};   ///< by file
    std::shared_ptr<const Picture> large_now_;
    std::string typed_, note_;
    int room_ = -1;
    int picked_card_ = -1;      ///< in shown_
    int picked_piece_ = -1;     ///< in museum::pieces()
    Picked picked_;
    uint64_t archive_ = 0;
    unsigned check_gen_ = 0, load_gen_ = 0;
    bool checking_ = false, checked_ = false, drawing_ = false, loading_ = false;
    std::shared_ptr<ModelPreview> model_;
    std::unique_ptr<ModelSurface> surface_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
