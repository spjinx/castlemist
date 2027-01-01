/// @file
/// @brief The "Move" panel beside a model (ui/move_panel.slint): its buttons, keys and
///        sliders tell a ripper::MoveRunner what to do, each step's pose goes to the 3D
///        views, and what plays goes back into the panel.
///
/// Its other face is the round pad (ui/move_pad.slint): a ripper::MovePad plays the movement tree
/// of the Unity export on the same clips.
///
/// Part of the animation viewer (shell_anim.h), which owns the clock and says which model
/// is on show. UI thread throughout.

#pragma once

#include "shell.h"  // generated from ui/shell.slint (MoveView and its structs)

#include "castlemist/ui/shell_move.h"
#include "move_pad_feed.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class MovePanel {
public:
    /// @p clock turns the viewer's clock on and off; it calls tick().
    MovePanel(App& app, std::function<void(bool)> clock);
    ~MovePanel();

    /// The panel shows for the model with these file ids.
    void open(std::vector<uint32_t> files, uint32_t graph_base, const std::string& dat_path);
    /// The panel or the model goes away: the 3D view gets its clips back.
    void close();
    void shutdown();
    /// A model moves in the view now.
    bool active() const { return runner_ != nullptr; }
    void tick(float dt);

    // ---- what the MoveView callbacks do (also driven by the tour) ----
    void run(bool on);
    void go(int direction);             ///< 0..7 as MoveDir, -1 = stand still
    void key(int bit, bool down);       ///< W 1, S 2, A 4, D 8, Q 16, E 32; -1 = let go of all
    void turn(int side);                ///< switches 0 left, 1 right
    void set_walk(bool on);
    void set_combat(bool on);
    void jump();
    void set_speed(float value);        ///< on foot inches a second, on a mount a share 0..1
    void set_turning(float share);
    void set_slope(float degrees);
    void set_fall(float inches);

    // ---- the round pad ----
    void set_pad(bool on);              ///< the pad moves the model, not the game's rules
    void ask(float right, float ahead); ///< the ring goes there, metres a second
    void set_stance(char stance);       ///< one of the model's: its clips are read anew
    /// The tree on show; null when the model has none.
    const castlemist::ripper::MovePad* pad() const { return pad_.get(); }

    const castlemist::ripper::MoveRunner* runner() const { return runner_.get(); }
    /// The model is still being read.
    bool busy() const { return session_ && session_->state().busy; }
    std::string message() const { return message_; }

private:
    void wire();
    void sync();                 ///< the session has something new
    void input();                ///< buttons and keys into the runner
    float player_run() const;    ///< a player's speed, slower in combat
    void show(bool now);         ///< what plays, a few times a second
    void show_sliders();
    void say(const std::string& text, bool error);
    bool pad_on() const { return pad_on_ && pad_; }
    bool pose();                 ///< what plays now, on the model; false = the model is gone
    void open_pad();             ///< the model's tree into the panel
    void show_pad();
    void open_stance_menu(float x, float y);

    App& app_;
    std::function<void(bool)> clock_;
    std::string dat_path_;
    std::unique_ptr<cm::MoveSession> session_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::shared_ptr<const castlemist::ripper::MoveModel> model_;
    std::unique_ptr<castlemist::ripper::MoveRunner> runner_;
    std::shared_ptr<slint::VectorModel<MoveClipItem>> clips_ = std::make_shared<slint::VectorModel<MoveClipItem>>();
    std::shared_ptr<slint::VectorModel<slint::SharedString>> notes_ = std::make_shared<slint::VectorModel<slint::SharedString>>();

    std::unique_ptr<castlemist::ripper::MovePad> pad_;
    MovePadFeed<MovePadView, MovePadDot, MovePadRing> pad_feed_;
    bool pad_on_ = false;        ///< the user's choice; it stays for the next model
    bool same_model_ = false;    ///< another stance of the model on show is being read
    std::vector<uint32_t> files_;
    uint32_t graph_ = 0;

    bool going_ = false;
    int direction_ = 0;
    int keys_ = 0;
    bool turn_[2] = {false, false};
    bool walk_ = false, combat_ = false;
    float speed_ = 0, turning_ = 1, slope_ = 0, fall_ = 200;
    float top_ = 400;            ///< the end of the speed slider on foot
    float ahead_ = 0, aside_ = 0;   ///< how far the ground has passed
    float shown_ = 0;            ///< seconds since the panel was last filled
    std::string message_, seen_state_;
};

}  // namespace castlemist::shell
