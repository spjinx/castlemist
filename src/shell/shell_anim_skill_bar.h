#pragma once
/// @file
/// @brief The skill row over the animation timeline (ui/skill_bar.slint): its controls over
///        ui/shell_anim_skill.h's playhead.

#include "shell.h"  // generated from ui/shell.slint (SkillView)

#include "castlemist/ui/shell_anim_skill.h"

#include <functional>
#include <memory>

namespace castlemist::shell {

class App;
namespace cm = castlemist::ui::shell;

class SkillBar {
public:
    /// @p now: the playhead's seconds. @p changed: the bar's length, its marks or the
    /// playhead changed; it goes to the seconds given.
    SkillBar(App& app, std::function<double()> now, std::function<void(double)> changed);

    /// The skill the state holds, or none.
    void show(const cm::AnimState& state);
    void hide();
    cm::SkillPlay& play() { return play_; }

    // What the controls do (also driven by the tour).
    void set_real(bool real);
    void set_speed(double speed);
    void set_repeats(int count);   ///< 0 = hold
    /// The row's texts again.
    void push();

private:
    void open_repeat_menu(float x, float y);

    App& app_;
    std::function<double()> now_;
    std::function<void(double)> changed_;
    cm::SkillPlay play_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace castlemist::shell
