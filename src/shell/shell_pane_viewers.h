/// @file
/// @brief The preview pane's own Slint viewers: the image viewer (view kind 20) and
///        the text viewer (view kind 21), fed from the entry the classic pane applied.
///        A text pack (txtm, txtv, txtV) shows in the text pack view instead.
///
/// Each takes slot 0 of its hub (image_view.h ImageHub, text_view.h TextHub); other
/// surfaces of the main window add slots of their own to the same hubs (images() and
/// texts()), so one worker per hub serves the whole window.
///
/// UI thread throughout.

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

namespace castlemist::shell {

class App;
class ImageHub;
class TextHub;
class TextPackPane;

class PaneViewers {
public:
    explicit PaneViewers(App& app);
    ~PaneViewers();

    /// Another entry started loading.
    void entry_opened();
    /// The classic pane applied entry @p base (0 for a loose file) and the shell
    /// picked view kind @p kind. Every apply feeds the views again, so two loose
    /// files of one kind in a row each show.
    void entry_applied(uint32_t base, int kind);
    /// Names came: what a world map picture is.
    void names_changed();
    /// The theme changed.
    void apply_palette(bool dark);
    /// The loop is ending: stop the workers.
    void shutdown();

    ImageHub& images() { return *images_; }
    TextHub& texts() { return *texts_; }
    /// The text pack view (shell_textpack.h): it takes the place of the text viewer
    /// for a txtm, txtv or txtV entry.
    TextPackPane& packs() { return *packs_; }
    /// The hubs and the text pack view have nothing in hand (for tours).
    bool settled() const;

    /// The pane's slots.
    static constexpr int kImageSlot = 0;
    static constexpr int kTextSlot = 0;

private:
    App& app_;
    std::shared_ptr<ImageHub> images_;
    std::shared_ptr<TextHub> texts_;
    std::shared_ptr<TextPackPane> packs_;
    bool image_on_ = false;   ///< slot 0 of images holds an entry's pixels
    std::string image_mips_;  ///< "10 mip levels", for the corner
    uint32_t image_base_ = 0; ///< the entry slot 0 shows, for a saved picture's name

    /// "Save picture..." on a large map: a size from a menu, a file, then the PNG
    /// written on a thread of its own (one at a time). Pressed again while it runs,
    /// the button stops the save. What it says is kept by the hub (set_save_state), so
    /// it shows on any map, also after the user left this one and came back.
    void save_map(int slot, float x, float y);
    std::string save_name_;   ///< "map 763745": the map being saved, for the status
    std::thread save_thread_;
    std::shared_ptr<std::atomic<bool>> save_writing_ = std::make_shared<std::atomic<bool>>(false);  ///< a file is being written
    std::shared_ptr<std::atomic<bool>> saving_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> save_stop_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> save_gone_ = std::make_shared<std::atomic<bool>>(false);   ///< the app is closing
    bool text_on_ = false;
};

/// CASTLEMIST_SHELL_TOUR_VIEWS=<dir>: photographs the image and text viewers on a
/// few entries (shell_pane_viewers_tour.cpp says which) and closes the application.
std::shared_ptr<void> make_views_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
