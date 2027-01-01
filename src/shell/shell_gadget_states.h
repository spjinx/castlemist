/// @file
/// @brief The Clips tab's States of a gadget (GadgetStatesView in ui/gadget_states.slint).
///
/// UI thread. What it knows is castlemist/ui/shell_gadget.h's.

#pragma once

#include "castlemist/ui/shell_gadget.h"

namespace castlemist::shell {

class App;

class GadgetStatesPanel {
public:
    explicit GadgetStatesPanel(App& app);
    /// Ten times a second while the pane shows a model or an animation file.
    void refresh();
    const castlemist::ui::shell::GadgetFollower& gadget() const { return gadget_; }

private:
    /// The animation file on show; null for a model.
    const castlemist::extract::AnimFileView* file() const;

    App& app_;
    castlemist::ui::shell::GadgetFollower gadget_;
    int current_ = -1;
};

} // namespace castlemist::shell
