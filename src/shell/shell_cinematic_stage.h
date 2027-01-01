/// @file
/// @brief The cinematic viewer's "3D" tab: the clock, the camera and the picture, over
///        castlemist/ui/cinematic_player.h, which loads and draws off the window's thread.
///
/// UI thread throughout. Nothing is loaded until the tab is first shown; another file, another
/// sequence or Cancel stops the loading. A timer runs only while something moves.

#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (CineView)
#include "shell_ticker.h"

#include "castlemist/ui/cinematic_music.h"
#include "castlemist/ui/cinematic_player.h"

namespace castlemist::shell {

class App;

class CinematicStage {
public:
    struct Voice {
        std::function<void(uint32_t)> play;
        std::function<void()> stop;
        /// What is said, for the line under the picture; "" when unknown.
        std::function<std::string(int text)> words;
    };
    CinematicStage(App& app, Voice voice);
    ~CinematicStage();

    /// The scene on show, null for none. Loads it when the tab is open.
    void set_scene(std::shared_ptr<const castlemist::extract::CinematicView> view, int sequence, const std::string& dat_path);
    /// The tab came up or went away (which pauses).
    void show(bool on);
    void shutdown();

    void toggle_play();
    void pause();
    void seek(double seconds);
    void set_free(bool free);
    /// The time and the camera stay; the next runs open with it.
    void set_look(castlemist::render::WorldShading look);

    // ---- for the tour ----
    double time() const { return time_; }
    const castlemist::ui::shell::CinePlayerState* state() const { return player_ ? &player_->state() : nullptr; }

private:
    using Clock = std::chrono::steady_clock;
    struct Cue {
        double from = 0.0, to = 0.0;
        int text = -1;
        uint32_t voice = 0;
    };
    void wire();
    void load();
    void sync();
    void wake();
    void tick();
    void push_time();
    void stop_voice();
    void stop_music(bool ended);
    void take_free_camera();
    castlemist::render::WorldCamera camera() const;

    App& app_;
    Voice voice_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<castlemist::ui::shell::CinematicPlayer> player_;
    std::string player_dat_, dat_path_;
    std::shared_ptr<const castlemist::extract::CinematicView> view_;
    int sequence_ = -1;
    std::vector<Cue> cues_;
    castlemist::ui::shell::CinematicMusic music_;
    bool shown_ = false, loaded_ = false;

    double time_ = 0.0;
    bool playing_ = false;
    bool voiced_ = false;                 ///< a line was started here, and may still be heard
    bool free_ = false, placed_ = false;  ///< placed_: the free camera has a place
    float pos_[3]{}, yaw_ = 0.0f, pitch_ = 0.0f, fov_ = 1.15f;
    int keys_ = 0;                        ///< held: 1 w, 2 s, 4 a, 8 d, 16 e, 32 q, 64 shift
    bool dirty_ = true, drawing_ = false;
    uint64_t content_ = 0;
    int width_ = 0, height_ = 0;
    ShellTicker timer_{[this] { tick(); }};
    Clock::time_point last_{};
};

} // namespace castlemist::shell
