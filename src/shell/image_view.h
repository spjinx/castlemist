/// @file
/// @brief The C++ half of the shell's image viewer (ui/image_view.slint): slots of
///        images, decoded and drawn on a worker, handed to Slint.
///
/// Reuse, in three steps (any window whose .slint exports ImageViews):
///
///   // 1. once per window
///   auto hub = ImageHub::create(window);        // wires the ImageViews global
///   const int slot = hub->add();                // one slot per ImageViewer on show
///   // 2. in the window's .slint
///   ImageViewer { slot: 1; }                    // the slot number add() returned
///   // 3. whenever the image changes (UI thread)
///   hub->set_image(slot, raw);                  // a preview payload, decoded on the worker
///   hub->set_pixels(slot, pixels);              // or RGBA8 already in hand
///   hub->clear(slot, "Not an image");           // or nothing, with a reason
///
///   hub->set_paged(slot, map, dat);             // or a map too large for one picture
///
/// The rest is the viewer's: channels, the quarter turn, zoom, pan and the background.
///
/// A paged map (castlemist/ui/shell_paged.h) is never decoded whole. Its slot holds a
/// loader with worker threads of its own, a small picture of the whole map that
/// sharpens while pages arrive, and the tiles for what the view shows, at the level
/// its zoom needs: at most 128 MB of tiles (cm::kPagedCacheBytes) and 48 MB of
/// overview, each of them twice at most (the loader's pixels and the images drawn;
/// castlemist/ui/shell_paged.h has the full account). Showing anything else in the slot, or clearing it, stops the loader
/// before the call returns, so a late page cannot land on another image.
/// Decoding and drawing run on one worker thread; for each slot only the newest
/// request counts, so a fast run through a list never queues stale work. The UI thread
/// never waits on it.
///
/// The window must come from ui/shell.slint (the main window and every window it
/// exports), whose generated types ImageFrame and ImageViews this class uses. A
/// window compiled from another .slint root has its own copies of those types.
///
/// UI thread only, except where a function says otherwise.

#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (ImageViews, ImageFrame)

#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_map_pictures.h"
#include "castlemist/ui/shell_paged.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

class ImageHub : public std::enable_shared_from_this<ImageHub> {
public:
    /// Binds @p window's ImageViews global (its frames, checker, saved background and
    /// callbacks).
    template <class Window>
    static std::shared_ptr<ImageHub> create(const slint::ComponentHandle<Window>& window);
    ~ImageHub();
    ImageHub(const ImageHub&) = delete;
    ImageHub& operator=(const ImageHub&) = delete;

    /// A new, empty slot; its number is what ImageViewer's `slot` takes. Slot 0 exists
    /// from the start.
    int add();
    /// Shows @p raw (a preview payload): decoded on the worker. A format image_decode()
    /// does not read shows its reason instead.
    void set_image(int slot, cm::ImageRaw raw);
    /// Shows pixels already decoded.
    void set_pixels(int slot, cm::ImagePixels pixels);
    /// Shows a map too large for one picture: @p map's pages are read from the archive
    /// @p dat_path as the view needs them. Nothing of the map is decoded on this
    /// thread. A map there is no memory for, or whose grid is past the limits of
    /// cm::ex::PagedImage, is not shown: the slot says so.
    void set_paged(int slot, std::shared_ptr<const cm::ex::PagedImage> map, std::string dat_path);
    /// Shows no image; @p status says why ("" for a blank view).
    void clear(int slot, const std::string& status = {});
    /// More for the corner after the size and format ("10 mip levels"); "" for none.
    void set_note(int slot, const std::string& note);
    /// World map pictures with the game's water, or as stored (cm::map_game_water()): the
    /// toolbar's switch. Every such picture on show is drawn again.
    void set_game_water(bool on);
    /// The theme changed: the checker's greys follow it.
    void set_dark(bool dark);
    /// Channels (cm::ImageChannel bits) and quarter turns for @p slot, as the toolbar
    /// sets them; the image is drawn again on the worker.
    void render(int slot, unsigned channels, int turns);
    /// The worker is stopped; nothing reaches Slint after this.
    void shutdown();

    // ---- a paged map ----
    /// The map in @p slot and the archive it is read from; null when the slot shows
    /// something else.
    std::shared_ptr<const cm::ex::PagedImage> paged_map(int slot) const;
    std::string paged_dat_path(int slot) const;
    /// A line for the corner of every map on show while a map is being saved, and
    /// after ("map 763745: saving picture 3 of 12"); "" takes it away. It belongs to
    /// the hub, not to a map, so it is still there when the user comes back to one.
    /// @p saving: the Save button reads "Cancel save".
    void set_save_state(const std::string& text, bool saving);
    /// Called when the user presses Save picture (or Cancel save) on a paged slot:
    /// slot, and where a menu goes (window coordinates, logical pixels).
    void on_save(std::function<void(int, float, float)> f) { save_ = std::move(f); }
    /// What the view of a paged slot shows, as the viewer last reported it.
    cm::PagedView paged_view(int slot) const;
    /// Tiles on show in a paged slot, and how its loader stands.
    size_t paged_tiles_shown(int slot) const;
    cm::PagedLoader::Progress paged_progress(int slot) const;

    // ---- state, for tours and tests ----
    /// No slot has work in hand.
    bool settled() const;
    /// The decoded image in @p slot (before channels and turn); invalid when none.
    cm::ImagePixels pixels(int slot) const;
    unsigned channels(int slot) const;
    int turns(int slot) const;
    std::string status(int slot) const;

    /// What create() binds: the window's half, as plain functions.
    struct Binding {
        std::function<void(std::shared_ptr<slint::Model<ImageFrame>>)> set_frames;
        std::function<void(const slint::Image&)> set_checker;
        std::function<void(int, slint::Color)> set_background;
        std::function<void(std::function<void(int, int, int)>)> on_render;
        std::function<void(std::function<float(float, int)>)> on_zoom_step;
        std::function<void(std::function<float(int, int, float, float)>)> on_fit_zoom;
        std::function<void(std::function<void(int, float, float, float, float, float)>)> on_view_changed;
        std::function<void(std::function<void(int, float, float)>)> on_save_requested;
        std::function<void(std::function<void(bool)>)> on_map_water;
        std::function<float()> scale_factor;   ///< device pixels per logical pixel
        std::function<void(std::function<void(int, slint::Color)>)> on_remember_background;
    };

private:
    /// A large map on show in a slot.
    struct Paged {
        std::shared_ptr<const cm::ex::PagedImage> map;
        std::string dat_path;
        cm::PagedTileCache cache;
        cm::PagedView view;
        /// The overview as a worker last drew it, waiting to be put on show.
        struct Shot {
            std::mutex m;
            std::optional<slint::SharedPixelBuffer<slint::Rgba8Pixel>> pixels;
            unsigned drawn_channels = cm::kImageAll;   ///< what `pixels` was drawn with
            std::atomic<unsigned> channels{cm::kImageAll};   ///< what the next one is drawn with
        };
        std::shared_ptr<Shot> shot = std::make_shared<Shot>();
        std::vector<cm::ex::PagedTileId> shown;              ///< the tiles in `tiles`, in order
        std::map<cm::ex::PagedTileId, slint::Image> images;  ///< theirs, drawn with `drawn_channels`
        unsigned drawn_channels = cm::kImageAll;
        std::shared_ptr<slint::VectorModel<ImageTile>> tiles = std::make_shared<slint::VectorModel<ImageTile>>();
        std::shared_ptr<std::atomic<bool>> waking = std::make_shared<std::atomic<bool>>(false);
        uint64_t token = 0;          ///< names this map: a wake for an older one is dropped
        /// Last, so it is destroyed first: its threads stop before the rest goes.
        std::unique_ptr<cm::PagedLoader> loader;
    };
    struct Slot {
        ImageFrame frame{};
        cm::ImagePixels pixels;     ///< decoded, before channels and turn
        unsigned channels = cm::kImageAll;
        int turns = 0;
        bool opaque = true;
        std::string note;
        uint64_t gen = 0;           ///< grows with every request; a result for an older one is dropped
        bool busy = false;
        std::unique_ptr<Paged> paged;   ///< set while the slot shows a paged map
        bool water() const { return paged ? paged->map->water : pixels.water; }
        /// The buttons, and what the image's alpha is (cm::image_water_bits).
        unsigned drawing() const { return channels | cm::image_water_bits(water()); }
    };
    struct Job {
        int slot = 0;
        uint64_t gen = 0;
        bool decode = false;        ///< raw -> pixels first
        cm::ImageRaw raw;
        cm::ImagePixels pixels;
        unsigned channels = cm::kImageAll;
        int turns = 0;
        bool new_image = false;     ///< the view goes back to Fit when it lands
    };
    struct Result {
        int slot = 0;
        uint64_t gen = 0;
        bool ok = false;
        std::string why;
        cm::ImagePixels pixels;     ///< decoded (when the job decoded)
        bool decoded = false;
        bool opaque = true;
        slint::SharedPixelBuffer<slint::Rgba8Pixel> drawn;
        unsigned channels = cm::kImageAll;   ///< what `drawn` was drawn with
        unsigned water_bits = 0;             ///< and cm::image_water_bits then
        int turns = 0;
        bool new_image = false;
    };
    static Result failed(const Job& job, std::string why);

    ImageHub() = default;
    void bind(Binding b);
    void queue(Job job);
    void run();
    static Result work(Job& job);
    void land(Result r);
    void push(int slot);
    void drop_paged(Slot& s);
    void paged_view_changed(int slot, float zoom, float x, float y, float w, float h);
    void paged_pump(int slot, uint64_t token);
    void paged_refresh(int slot, bool channels_changed);

    Binding binding_;
    std::shared_ptr<slint::VectorModel<ImageFrame>> frames_ = std::make_shared<slint::VectorModel<ImageFrame>>();
    std::vector<Slot> slots_;
    int serial_ = 0;
    uint64_t paged_token_ = 0;
    std::function<void(int, float, float)> save_;
    std::string save_status_;   ///< set_save_state
    bool saving_ = false;
    std::shared_ptr<slint::VectorModel<ImageTile>> no_tiles_ = std::make_shared<slint::VectorModel<ImageTile>>();
    bool dark_ = true;
    bool down_ = false;

    std::thread worker_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;          ///< at most one per slot
    bool quit_ = false;
    int in_hand_ = 0;               ///< jobs taken and not yet landed
};

template <class Window>
std::shared_ptr<ImageHub> ImageHub::create(const slint::ComponentHandle<Window>& window) {
    std::shared_ptr<ImageHub> hub(new ImageHub());
    // The window outlives its hub (the hub is released before the window closes); a
    // weak handle keeps a late call harmless anyway.
    slint::ComponentWeakHandle<Window> weak(window);
    Binding b;
    b.set_frames = [weak](std::shared_ptr<slint::Model<ImageFrame>> m) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().set_frames(std::move(m));
    };
    b.set_checker = [weak](const slint::Image& im) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().set_checker(im);
    };
    b.set_background = [weak](int kind, slint::Color colour) {
        if (auto w = weak.lock()) {
            const auto& views = (*w)->template global<ImageViews>();
            views.set_background(kind);
            views.set_colour(colour);
        }
    };
    b.on_render = [weak](std::function<void(int, int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_render(std::move(f));
    };
    b.on_zoom_step = [weak](std::function<float(float, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_zoom_step(std::move(f));
    };
    b.on_fit_zoom = [weak](std::function<float(int, int, float, float)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_fit_zoom(std::move(f));
    };
    b.on_view_changed = [weak](std::function<void(int, float, float, float, float, float)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_view_changed(std::move(f));
    };
    b.on_save_requested = [weak](std::function<void(int, float, float)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_save_requested(std::move(f));
    };
    b.on_map_water = [weak](std::function<void(bool)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_map_water(std::move(f));
    };
    b.scale_factor = [weak]() -> float {
        if (auto w = weak.lock()) return (*w)->window().scale_factor();
        return 1.0f;
    };
    b.on_remember_background = [weak](std::function<void(int, slint::Color)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_remember_background(std::move(f));
    };
    hub->bind(std::move(b));
    return hub;
}

} // namespace castlemist::shell
