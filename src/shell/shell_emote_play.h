/// @file
/// @brief The emote card's 3D view: a click on a variant's bar plays it there, on its
///        model (the lower part of ui/anim_docs.slint's EmotesView).
///
/// One EmotePlayer per AnimDocsViewer. It owns the worker that finds the body and the
/// clips (castlemist/ui/shell_emote_play.h), a ModelSurface laid over the card's
/// placeholder, and the clock that poses the body and moves the marker on the bar.
///
/// The surface is a window of its own that Slint cannot draw over, so App::sync_host
/// calls place_view() with the main model view's own placing: it hides while a panel
/// covers the page, and leaving the page stops the playing and frees everything.
///
/// UI thread throughout.

#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "shell.h"  // generated from ui/shell.slint (AnimDocsView)
#include "shell_ticker.h"

#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_emote_play.h"

namespace castlemist::shell {

class App;

class EmotePlayer {
public:
    /// Where the open emote file comes from.
    struct Archive {
        std::string dat_path;
        std::shared_ptr<const nlohmann::json> tpl;
        std::vector<uint32_t> models;  ///< the model files the emote file names
    };

    explicit EmotePlayer(App& app);
    ~EmotePlayer();
    EmotePlayer(const EmotePlayer&) = delete;
    EmotePlayer& operator=(const EmotePlayer&) = delete;

    /// Another emote file is on show: its variants come from @p archive.
    void open(Archive archive);
    /// Plays @p ask, the variant of table row @p row, whose bar is @p bar (0..1) of the
    /// timeline column. The row already on show starts over.
    void play(int row, const castlemist::ui::shell::EmoteAsk& ask, float bar);
    void toggle_play();
    void toggle_loop();
    void reset_view();
    /// Another emote is on show: nothing plays, the bodies read so far stay at hand.
    void stop();
    /// The page is gone: stops, and frees the view, the bodies and the archive.
    void leave();
    void shutdown();
    /// Keeps the 3D view on its placeholder, or hidden (App::sync_host, every frame).
    void place_view();

    // ---- state, for the tour ----
    const castlemist::ui::shell::EmotePlayState& state() const { return session_->state(); }
    bool settled() const { return !session_->state().busy; }
    float elapsed() const;
    bool playing() const { return clock_.playing; }
    castlemist::ui::ModelSurface* surface() { return surface_.get(); }

private:
    using Clock = std::chrono::steady_clock;
    /// What the worker opens; replaced whole, under its lock.
    struct Shared {
        std::mutex m;
        Archive archive;
    };
    void changed();
    void start_clock();
    void tick();
    void push_clock();
    void clear_view();
    const castlemist::ui::shell::EmotePlay* on_show() const;

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    std::unique_ptr<castlemist::ui::shell::EmotePlaySession> session_;
    std::unique_ptr<castlemist::ui::ModelSurface> surface_;  ///< made by the first body
    castlemist::ui::shell::EmoteClock clock_;
    ShellTicker clock_timer_{[this] { tick(); }};
    Clock::time_point last_tick_{};
    int row_ = -1;             ///< the row that plays or loads
    float bar_ = 1;
    uint32_t body_file_ = 0;   ///< the body last put on the surface
    bool loop_ = true;
    bool shown_ = false;       ///< the 3D view is on the screen
    bool leaving_ = false;     ///< leave() is on its way
    bool used_ = false;        ///< played since the last leave(): the session holds the archive
    bool had_focus_ = false;   ///< the 3D view had the keys when place_view() hid it for good
};

} // namespace castlemist::shell
