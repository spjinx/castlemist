/// @file
/// @brief The animation strip's speed and sounds (ModelPlayView in ui/viewer.slint).
///
/// UI thread. What they do is castlemist/ui/shell_model_info.h's and castlemist/ui/model_sounds.h's.

#pragma once

#include "castlemist/ui/model_sounds.h"

namespace castlemist::shell {

class App;

class ModelPlayPanel {
public:
    explicit ModelPlayPanel(App& app);
    /// Ten times a second while a model is on show.
    void refresh();

private:
    void open_speed_menu(float x, float y);

    App& app_;
    castlemist::ui::shell::ModelSoundState seen_;
    float speed_ = 1.0f;
};

} // namespace castlemist::shell
