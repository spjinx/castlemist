/// @file
/// @brief Tools > All about it without its window: the page of one thing (castlemist/ui/one_page.h),
///        back and forward, the search, and what stands at the left: a picture or the 3D model.
/// @ingroup ui
///
/// The page is there at once with what is known, and is made again after each part that is read. Two
/// workers read parts side by side; a third makes the page, looks names up and is the only one that
/// asks the archive for the page. What was read stays while the window is open.
#pragma once

#include "castlemist/ui/one_page.h"
#include "castlemist/ui/shell_collectibles.h"

#include <windows.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::ui {
class ModelSurface;
}

namespace castlemist::ui::shell {

class OnePageTool {
public:
    enum Changed : unsigned { Page = 1, Found = 2, Status = 4, View = 8 };
    using Picture = ripper::ImageRgba;
    using Answer = CollectibleTool::Answer;
    using Place = std::optional<std::array<float, 3>>;

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<void(HWND notify)> prepare;          ///< starts the content map and the maps' names
        std::function<bool()> map_ready;
        std::function<std::shared_ptr<void>()> hold_map;   ///< keeps the content map while it lives
        std::function<uint64_t()> names_epoch;             ///< moves when names come in, those of the maps too
        std::function<std::string(uint32_t type, uint32_t id)> known_name;   ///< on a worker; "" for none
        std::function<std::shared_ptr<const format::MapNames>()> maps;
        std::function<format::MapMarkers(Gw2Dat& dat, const std::function<bool()>& stop)> markers;   ///< on a worker
        std::function<Picture(Gw2Dat* dat, uint32_t file, int side)> picture;                        ///< on a worker
        std::function<Picture(Gw2Dat* dat, uint32_t map_file, int side)> map_picture;                ///< on a worker
        std::function<Answer(Gw2Dat* dat, const CollectibleTool::Ask& ask)> model;                   ///< on a worker
        /// Makes the page, on a worker. Left empty it is made out of the archive.
        std::function<OnePage(const PageThing& thing, const OneFacts& facts)> make;
        std::function<void(uint32_t file)> open_file;
        std::function<void(uint32_t map_file, const Place& at)> open_map;
        // The shell's window has these.
        std::function<void(const PageThing& thing)> open_window;
        std::function<void(const cschema::ContentObjectId& object)> open_object;
    };
    /// Everything but open_window and open_object.
    static Host app_host();

    /// A line of the page.
    struct Line {
        enum class Kind : uint8_t { Title, Row, More };
        Kind kind = Kind::Row;
        size_t section = 0, row = 0;   ///< in page().sections, and there
        std::string text;              ///< Title: the section's; More: "Show all 40"
        bool waits = false;            ///< Title: more may come
    };
    static constexpr size_t kFolded = 8;   ///< rows a section shows before one asks for more
    static constexpr int kLargeSide = 960;

    explicit OnePageTool(Host host);
    ~OnePageTool();
    OnePageTool(const OnePageTool&) = delete;
    OnePageTool& operator=(const OnePageTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(uint32_t file)> on_icon;   ///< that picture is there now

    void start();
    void attach(HWND top);   ///< makes the 3D view, a child of @p top
    ModelSurface* surface() { return surface_.get(); }

    // ------------------------------------------------------- the way --
    void go(const PageThing& thing);
    bool can_back() const { return at_ > 0; }
    bool can_forward() const { return at_ + 1 < static_cast<int>(way_.size()); }
    void back();
    void forward();
    std::string back_name() const;   ///< the title of the page before; ""
    std::string forward_name() const;

    // ---------------------------------------------------- the search --
    void search(const std::string& typed);
    const std::vector<OneFound>& found() const { return found_; }
    bool searching() const { return searching_; }
    const std::string& typed() const { return typed_; }
    void pick_found(size_t at);
    void enter();   ///< the first thing found, also when the search still runs

    // ------------------------------------------------------ the page --
    bool has_page() const { return page_.has_value(); }
    const OnePage& page() const;
    const std::vector<Line>& lines() const { return lines_; }
    const OneRow* row(size_t line) const;   ///< null for a line that is none
    void unfold(size_t line);
    void click(size_t line);        ///< to its page; without one, what it opens
    void open_row(size_t line);     ///< the window, the file, the map or the object
    void open_home();               ///< the window of the thing itself
    void open_view();               ///< the file at the left
    /// Null while it is on its way or there is none.
    /// All are read at most @p side pixels wide and high (picture_side.h); another side than before reads them again.
    const Picture* icon(uint32_t file, int side);

    // ---------------------------------------------------- at the left --
    bool has_view() const;                 ///< the 3D view shows something
    const std::shared_ptr<const Picture>& large() const { return large_; }
    bool can_switch() const;               ///< there is a picture and a model
    bool shows_picture() const { return want_picture_; }
    void switch_view();
    std::string view_text() const;

    std::string status() const;
    bool busy() const { return reading_a_ || reading_b_ || making_ || loading_; }
    bool complete() const { return page_ && facts_.all() && !making_; }
    /// "page 12 ms; the chat links 1200 ms": since the page was asked for.
    std::string times() const;

private:
    struct Impl;
    void emit(unsigned changed);
    void fresh();
    void show(int at);
    void read_more();
    void read(bool packs, OnePart part);
    void take(const OneFacts& from, OnePart part);
    void remake();
    void set_page(OnePage page);
    void lay_out();
    void load_view();
    void run_search();
    void next_icon();
    void timer(UINT_PTR id);

    Host host_;
    std::vector<PageThing> way_;
    std::vector<std::string> titles_;   ///< of way_
    int at_ = -1;
    std::optional<OnePage> page_;
    std::vector<Line> lines_;
    std::set<OneSection::Kind> open_;   ///< the sections shown in full

    OneFacts facts_;
    uint64_t archive_ = 0, epoch_ = 0;
    unsigned life_ = 0;      ///< moves with the archive: older results are dropped
    unsigned make_gen_ = 0;
    PageThing making_for_;
    bool reading_a_ = false, reading_b_ = false, making_ = false, again_ = false, had_map_ = false;
    OnePart part_a_ = OnePart::Packs, part_b_ = OnePart::Links;

    std::string typed_;
    std::vector<OneFound> found_;
    unsigned search_gen_ = 0;
    bool searching_ = false, enter_waits_ = false;

    std::map<uint32_t, Picture> icons_;
    int icon_side_ = 0;
    std::vector<uint32_t> icons_wanted_;
    bool drawing_ = false;

    /// What stands at the left, to know when it has to change.
    struct Shown {
        uint32_t model = 0, picture = 0, map = 0, made = 0;
        int made_kind = -1;
        bool operator==(const Shown&) const = default;
    };
    Shown shown_;
    bool want_picture_ = false, loading_ = false;
    unsigned view_gen_ = 0;
    std::shared_ptr<const Picture> large_;
    std::shared_ptr<ModelPreview> model_;
    std::string view_note_;
    std::unique_ptr<ModelSurface> surface_;

    double asked_at_ = 0;
    std::vector<std::pair<std::string, double>> times_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

} // namespace castlemist::ui::shell
