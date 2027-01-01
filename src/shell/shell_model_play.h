/// @file
/// @brief The animation strip's speed and sounds (ModelPlayView in ui/viewer.slint), and the
///        toolbar's "Look at camera" (ModelLookView), "Ground" (ModelGroundView) and Photo buttons
///        (ModelPhotoView).
///
/// UI thread. What they do is castlemist/ui/shell_model_info.h's and castlemist/ui/model_sounds.h's.

#pragma once

#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_model_info.h"

namespace castlemist::shell {

class App;

class ModelPlayPanel {
public:
    explicit ModelPlayPanel(App& app);
    /// Ten times a second while a model is on show.
    void refresh();

private:
    void open_speed_menu(float x, float y);
    void open_ground_menu(float x, float y);

    App& app_;
    castlemist::ui::shell::ModelSoundState seen_;
    castlemist::ui::shell::LookAtCamera look_;
    castlemist::ui::shell::ModelPortrait portrait_;
    castlemist::ui::shell::GroundUnder ground_;
    castlemist::ui::shell::SwingingParts swing_;
    castlemist::ui::shell::PlantWind wind_;
    float speed_ = 1.0f;
};

} // namespace castlemist::shell
