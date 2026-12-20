/// @file
/// @brief The preview pane's own Slint viewers: the image viewer (view kind 20) and
///        the text viewer (view kind 21), fed from the entry the classic pane applied.
///
/// Each takes slot 0 of its hub (image_view.h ImageHub, text_view.h TextHub); other
/// surfaces of the main window add slots of their own to the same hubs (images() and
/// texts()), so one worker per hub serves the whole window.
///
/// UI thread throughout.

#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace castlemist::shell {

class App;
class ImageHub;
class TextHub;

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
    /// The theme changed.
    void apply_palette(bool dark);
    /// The loop is ending: stop the workers.
    void shutdown();

    ImageHub& images() { return *images_; }
    TextHub& texts() { return *texts_; }
    /// Both hubs have nothing in hand (for tours).
    bool settled() const;

    /// The pane's slots.
    static constexpr int kImageSlot = 0;
    static constexpr int kTextSlot = 0;

private:
    App& app_;
    std::shared_ptr<ImageHub> images_;
    std::shared_ptr<TextHub> texts_;
    bool image_on_ = false;   ///< slot 0 of images holds an entry's pixels
    bool text_on_ = false;
};

/// CASTLEMIST_SHELL_TOUR_VIEWS=<dir>: photographs the image and text viewers on a
/// few entries (shell_pane_viewers_tour.cpp says which) and closes the application.
std::shared_ptr<void> make_views_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
