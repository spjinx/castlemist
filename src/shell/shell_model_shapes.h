/// @file
/// @brief The Inspect panel's Blend shapes list (ModelShapesView in ui/viewer.slint): every
///        blend shape in the model's own file, with a slider to try it in the 3D view.
///
/// UI thread. The shapes and their weights are castlemist/ui/shell_model_info.h's.

#pragma once

#include <memory>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint

#include "castlemist/ui/shell_model_info.h"

namespace castlemist::shell {

class App;

class ModelShapesPanel {
public:
    explicit ModelShapesPanel(App& app);
    /// Ten times a second while a model is on show.
    void refresh();

private:
    void push();

    App& app_;
    std::vector<castlemist::ui::shell::BlendShape> shapes_;
    bool can_move_ = false;
    bool all_ = false;   ///< a long list is open to its end
    std::shared_ptr<slint::VectorModel<ModelShapeItem>> rows_ = std::make_shared<slint::VectorModel<ModelShapeItem>>();
};

} // namespace castlemist::shell
