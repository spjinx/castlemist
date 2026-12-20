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
/// The rest is the viewer's: channels, the quarter turn, zoom, pan and the background.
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
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (ImageViews, ImageFrame)

#include "castlemist/ui/shell_image.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

class ImageHub : public std::enable_shared_from_this<ImageHub> {
public:
    /// Binds @p window's ImageViews global (its frames, checker and callbacks).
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
    /// Shows no image; @p status says why ("" for a blank view).
    void clear(int slot, const std::string& status = {});
    /// More for the corner after the size and format ("10 mip levels"); "" for none.
    void set_note(int slot, const std::string& note);
    /// The theme changed: the checker's greys follow it.
    void set_dark(bool dark);
    /// Channels (cm::ImageChannel bits) and quarter turns for @p slot, as the toolbar
    /// sets them; the image is drawn again on the worker.
    void render(int slot, unsigned channels, int turns);
    /// The worker is stopped; nothing reaches Slint after this.
    void shutdown();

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
        std::function<void(std::function<void(int, int, int)>)> on_render;
        std::function<void(std::function<float(float, int)>)> on_zoom_step;
        std::function<void(std::function<float(int, int, float, float)>)> on_fit_zoom;
    };

private:
    struct Slot {
        ImageFrame frame{};
        cm::ImagePixels pixels;     ///< decoded, before channels and turn
        unsigned channels = cm::kImageAll;
        int turns = 0;
        bool opaque = true;
        std::string note;
        uint64_t gen = 0;           ///< grows with every request; a result for an older one is dropped
        bool busy = false;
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

    Binding binding_;
    std::shared_ptr<slint::VectorModel<ImageFrame>> frames_ = std::make_shared<slint::VectorModel<ImageFrame>>();
    std::vector<Slot> slots_;
    int serial_ = 0;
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
    b.on_render = [weak](std::function<void(int, int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_render(std::move(f));
    };
    b.on_zoom_step = [weak](std::function<float(float, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_zoom_step(std::move(f));
    };
    b.on_fit_zoom = [weak](std::function<float(int, int, float, float)> f) {
        if (auto w = weak.lock()) (*w)->template global<ImageViews>().on_fit_zoom(std::move(f));
    };
    hub->bind(std::move(b));
    return hub;
}

} // namespace castlemist::shell
