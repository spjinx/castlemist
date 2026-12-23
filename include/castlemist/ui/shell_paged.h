/// @file
/// @brief A large map behind the shell's image viewer: which tiles a view needs, the
///        cache of loaded tiles and its cap, the loader that reads pages on worker
///        threads, and the export of a map as PNG pictures.
/// @ingroup ui
///
/// The map itself is extract::PagedImage (castlemist/extract/pimg_paged.h). No Slint
/// and no window here, so all of it runs headless (tests/test_ui_shell_paged.cpp, and
/// on real maps tests/test_pimg_paged_dat.cpp). The viewer's own half is
/// src/shell/image_view.h (ImageHub::set_paged).
///
/// What is in memory for one map on show (the Tyria map in brackets):
///   - the *overview*, one small picture of the whole map: at most kPagedOverviewPixels
///     pixels, 48 MB as RGBA8 [37 MB], held twice: the loader's own and the copy the
///     viewer draws, with a third for a moment while a fresh copy replaces the old;
///   - the loaded tiles, in PagedTileCache: at most kPagedCacheBytes (128 MB). The tiles
///     on show are also held as the viewer's images: as much again for those, so at
///     most another 128 MB (a 1600 x 1000 view at 100 % shows 12 tiles: 12 MB);
///   - what each worker thread has in hand: one page's stored bytes and its pixels
///     (1 MB for a 512 px page, 4 MB for 1024 px), twice that where two pages share a
///     cell, and for a tile the tile itself (1 to 4 MB). At most 12 workers.
/// The full picture (9.4 GB for the Tyria map) is never held. A view that would need
/// more tiles than the cap holds is drawn one level coarser (paged_plan).

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "castlemist/extract/pimg_paged.h"

namespace castlemist::ui::shell {

namespace ex = castlemist::extract;

/// The cap on loaded tiles kept for one map: 128 MB of pixels.
inline constexpr size_t kPagedCacheBytes = size_t{128} << 20;
/// The overview is the finest level of the map that has at most this many pixels and
/// is at most kPagedOverviewSide on a side.
inline constexpr int64_t kPagedOverviewPixels = ex::kPagedMaxCoarsestPixels;
inline constexpr int kPagedOverviewSide = 4096;

/// The level of the overview for @p image (see kPagedOverviewPixels).
int paged_overview_level(const ex::PagedImage& image);

// -------------------------------------------------------------------- view --

/// What the viewer shows: @p zoom screen pixels per map pixel, and the rectangle of
/// the map on screen, in map pixels.
struct PagedView {
    double zoom = 0;
    double x = 0, y = 0, w = 0, h = 0;
    /// Device pixels per screen pixel of `zoom` (1.5 at 150 % Windows scaling): the
    /// level is picked for zoom * scale, so the picture is sharp on such a screen too.
    double scale = 1;
};

/// What a view needs.
struct PagedPlan {
    int level = 0;                     ///< the level drawn
    int sharp_level = 0;               ///< the level that is sharp enough for the zoom
    bool overview_only = true;         ///< the overview is already as sharp as `level`: no tiles
    std::vector<ex::PagedTileId> tiles;  ///< the tiles of `level` in view, the middle first
};
/// The pixels of one whole tile of @p level, in bytes.
size_t paged_tile_bytes(const ex::PagedImage& image, int level);
/// @p cap_bytes: what the tiles in view may take together. When those of the sharp
/// level take more, the next coarser level that fits is drawn instead (a 3800 x 2000
/// view at 50.1 % needs 144 tiles of 1 MB: level 1, 40 tiles, is drawn), so a view
/// never needs more than the cache holds.
PagedPlan paged_plan(const ex::PagedImage& image, int overview_level, const PagedView& view,
                     size_t cap_bytes = kPagedCacheBytes);

// ------------------------------------------------------------------- cache --

/// @brief Loaded tiles, the least recently used dropped first once their pixels pass
///        the cap. One thread only.
class PagedTileCache {
public:
    explicit PagedTileCache(size_t cap_bytes = kPagedCacheBytes) : cap_(cap_bytes) {}
    /// Keeps @p pixels for @p id (replacing an older copy) and drops the least recently
    /// used tiles until the cap holds again. The tile just put is never dropped, so one
    /// tile larger than the cap is still kept, alone; nor is a pinned one.
    void put(ex::PagedTileId id, std::shared_ptr<const ex::PagedPixels> pixels);
    /// The tiles the view on show needs: never dropped while they are named here, so
    /// the tiles of one view cannot push each other out. Replaces the list.
    void pin(const std::vector<ex::PagedTileId>& tiles);
    /// The tile, marked as just used; null when it is not here.
    std::shared_ptr<const ex::PagedPixels> get(ex::PagedTileId id);
    bool has(ex::PagedTileId id) const { return index_.count(id) != 0; }
    size_t bytes() const { return bytes_; }
    size_t size() const { return index_.size(); }
    size_t cap() const { return cap_; }
    void clear();

private:
    struct Item {
        ex::PagedTileId id;
        std::shared_ptr<const ex::PagedPixels> pixels;
    };
    void trim(ex::PagedTileId keep);
    size_t cap_;
    size_t bytes_ = 0;
    std::set<ex::PagedTileId> pinned_;
    std::list<Item> order_;  ///< most recently used first
    std::map<ex::PagedTileId, std::list<Item>::iterator> index_;
};

// ------------------------------------------------------------------ loader --

/// @brief Reads one map's pages on worker threads.
///
/// From the start it fills the overview: every page once, scaled down, in an order
/// that covers the whole map coarsely first (every 16th page each way, then every
/// 8th, ...). Until a page's own pixels arrive its place shows the mean colour of the
/// nearest page that has, so the first picture is whole, only soft. Tiles asked for
/// with want() go first.
///
/// Destroying the loader stops it: no thread outlives it, and nothing it made can
/// reach another map's view, since results are only ever read from the loader itself.
class PagedLoader {
public:
    /// The overview's pixels (RGBA8, w x h), handed over on a worker thread with the
    /// other workers held: copy and return.
    using Snapshot = std::function<void(const uint8_t* rgba, int w, int h)>;
    /// @p wake is called on a worker thread, at most about ten times a second, when
    /// there is something new to read (overview or tiles). @p threads 0: half the
    /// processor's threads, 2 to 12. @p snapshot (may be empty) is given the overview
    /// just before a wake whenever it changed, and once at the start, so its owner
    /// never has to copy it on a thread of its own.
    /// A map outside PagedImage::within_limits() is not loaded: usable() is false and
    /// no thread starts. May throw std::bad_alloc.
    PagedLoader(std::shared_ptr<const ex::PagedImage> image, std::string dat_path, std::function<void()> wake = {},
                int threads = 0, Snapshot snapshot = {});
    ~PagedLoader();
    PagedLoader(const PagedLoader&) = delete;
    PagedLoader& operator=(const PagedLoader&) = delete;

    const ex::PagedImage& image() const { return *image_; }
    bool usable() const { return ov_w_ > 0 && ov_h_ > 0; }
    /// Has a worker hand the overview to the snapshot function again, changed or not
    /// (the owner draws it another way now), and wake after.
    void request_snapshot();
    int overview_level() const { return overview_level_; }
    int overview_width() const { return ov_w_; }
    int overview_height() const { return ov_h_; }
    /// Calls @p read with the overview's pixels (RGBA8, overview_width() x
    /// overview_height()) when they changed since @p seen, which it then updates.
    /// False, and no call, when they did not. @p read runs with the workers held:
    /// copy and return.
    bool read_overview(uint64_t& seen, const std::function<void(const uint8_t* rgba)>& read) const;

    /// The tiles wanted now, the most wanted first. Replaces the list: a tile asked
    /// for earlier and not started is dropped unless it is named again. Tiles of the
    /// overview's level or coarser are never needed and are ignored.
    void want(const std::vector<ex::PagedTileId>& tiles);
    struct Tile {
        ex::PagedTileId id;
        std::shared_ptr<const ex::PagedPixels> pixels;
    };
    /// Those of @p tiles that could not be drawn (out of memory). Failures of other
    /// tiles are forgotten: they are tried again when they come back into view.
    std::set<ex::PagedTileId> failed_of(const std::vector<ex::PagedTileId>& tiles);
    /// The tiles finished since the last call.
    std::vector<Tile> take();

    struct Progress {
        size_t pages = 0;          ///< textured pages of the map
        size_t pages_done = 0;     ///< of those, read into the overview
        size_t pages_missing = 0;  ///< of those, could not be read
        size_t tiles_waiting = 0;  ///< tiles wanted and not finished
        bool overview_done() const { return pages_done >= pages; }
        bool idle() const { return overview_done() && tiles_waiting == 0; }
    };
    Progress progress() const;
    /// Blocks until progress().idle() or @p timeout_ms passed; true when idle. For tests
    /// and for exports that want the whole overview.
    bool wait_idle(int timeout_ms) const;

private:
    void run();
    void overview_page(size_t order_index);
    void signal();
    void snapshot_locked();

    std::shared_ptr<const ex::PagedImage> image_;
    ex::PagedSource source_;
    std::function<void()> wake_;
    int overview_level_ = 0;
    int ov_w_ = 0, ov_h_ = 0, ov_pw_ = 0, ov_ph_ = 0;

    mutable std::mutex m_;
    mutable std::condition_variable cv_;       ///< work for the threads
    mutable std::condition_variable idle_cv_;  ///< for wait_idle
    std::atomic<bool> stop_{false};
    std::vector<std::thread> threads_;
    // Overview (guarded by m_).
    std::vector<uint8_t> overview_;
    std::vector<uint8_t> cell_state_;   ///< per cell: 0 its own pixels, else the stride of the stand-in (255: none)
    std::vector<uint32_t> order_;       ///< cells with a textured page, coarse to fine
    std::vector<uint8_t> order_stride_; ///< the stride each was listed at
    size_t next_ = 0;                   ///< next of order_ to hand out
    size_t pages_ = 0;                  ///< textured pages of the map (a cell can hold two)
    size_t done_ = 0, missing_ = 0;
    uint64_t version_ = 1;
    Snapshot snapshot_;
    uint64_t snapshot_version_ = 0;     ///< the version last handed to snapshot_
    bool snapshot_due_ = false;         ///< asked for with request_snapshot()
    // Tiles (guarded by m_).
    std::deque<ex::PagedTileId> queue_;
    std::set<ex::PagedTileId> in_hand_;
    std::vector<Tile> finished_;
    std::set<ex::PagedTileId> failed_;
    int64_t last_wake_ms_ = 0;
};

// ----------------------------------------------------------------- refresh --

/// What a viewer draws now.
struct PagedShow {
    PagedPlan plan;
    /// Loaded tiles to draw over the overview, in drawing order: coarser levels first,
    /// the plan's own last.
    std::vector<ex::PagedTileId> tiles;
    /// Draw @ref tiles without the overview under them: they are all there and partly
    /// see-through, so what lies under them would show.
    bool tiles_alone = false;
    size_t waiting = 0;  ///< tiles of the plan not loaded yet (asked of the loader)
};
/// One step of the viewer's loop, run whenever the view changed or the loader woke it:
/// the loader's finished tiles go into @p cache (the view's own pinned), and what the
/// view still lacks is asked of the loader. Repeated after each wake it settles:
/// waiting reaches 0 and stays there, whatever the view (tests: the_refresh_settles).
PagedShow paged_refresh(PagedLoader& loader, PagedTileCache& cache, const PagedView& view);

// ---------------------------------------------------------------- channels --

/// The viewer's channel buttons applied to @p pixels RGBA8 pixels, as image_compose()
/// (castlemist/ui/shell_image.h) does for a whole image, without a turn.
void paged_compose(const uint8_t* src, size_t pixels, unsigned channels, uint8_t* out);

// ------------------------------------------------------------------ export --

/// One size a map can be saved at.
struct PagedExportSize {
    int level = 0;
    int64_t width = 0, height = 0;  ///< of the whole picture, in pixels
    int parts_x = 1, parts_y = 1;   ///< PNG files across and down (1 x 1: one picture)
    int parts() const { return parts_x * parts_y; }
    /// "5,120 x 7,168 px" or "20,480 x 28,672 px in 12 pictures".
    std::string label() const;
};
/// A picture of more than this many pixels is saved as several PNG files, each at
/// most kPagedPartSide on a side, cut between pages.
inline constexpr int64_t kPagedOnePicturePixels = int64_t{40} << 20;
inline constexpr int kPagedPartSide = 4096;
/// Every level of @p image, the full size first.
std::vector<PagedExportSize> paged_export_sizes(const ex::PagedImage& image);
/// The file of part (@p px, @p py) of an export to @p path ("map.png"): @p path itself
/// for one picture, else "map_r02_c05.png" (row, column, from 1).
std::wstring paged_export_part_path(const std::wstring& path, const PagedExportSize& size, int px, int py);

/// How many of the part files of an export to @p path are there already (0 for one
/// picture: the file dialog asks about that one itself).
int paged_export_existing(const std::wstring& path, const PagedExportSize& size);

struct PagedExportResult {
    bool ok = false;
    std::string error;       ///< why not, when !ok and not cancelled
    int files = 0;           ///< PNG files written, also when it failed or was cancelled
    size_t pages_missing = 0;  ///< pages that could not be read (drawn as marked blocks)
    bool cancelled = false;
};
/// Writes @p image at @p size to @p path: every page, never a cut-down picture. The
/// pixels of one part are in memory at a time. Each file is written whole or not at
/// all (core::write_atomic), and a write that fails (a full disk) is an error. Names
/// may hold any character. @p progress (may be empty) gets the number of files written
/// so far; @p cancel (may be null) is looked at between pages while a part is drawn,
/// and before a part is encoded and before it is written: only the PNG encoding of the
/// part in hand runs to its end. @p writing (may be null) is true while a file is
/// being written: a process that ends then leaves a temporary file behind.
PagedExportResult paged_export(const ex::PagedImage& image, const std::string& dat_path, const PagedExportSize& size,
                               const std::wstring& path, const std::function<void(int done, int total)>& progress = {},
                               const std::atomic<bool>* cancel = nullptr, int threads = 0,
                               std::atomic<bool>* writing = nullptr);

} // namespace castlemist::ui::shell
