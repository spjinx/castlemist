/// @file
/// @brief The Inspect panel's Parts list (ModelPartsView in ui/viewer.slint): every part of the
///        model on show, with a box that shows or hides it in the 3D view.
///
/// UI thread. The parts and the choices are castlemist/ui/shell_model_info.h's.
/// The list is an idea from upstream (Ridwan Hidayatullah, MIT), 8c6b903.

#pragma once

#include <memory>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint

#include "castlemist/ui/shell_model_info.h"

namespace castlemist::shell {

class App;

class ModelPartsPanel {
public:
    explicit ModelPartsPanel(App& app);
    /// Ten times a second while a model is on show: a clip shows and hides parts too.
    void refresh();

private:
    void push();

    App& app_;
    std::vector<castlemist::ui::shell::ModelPart> parts_;
    bool all_ = false;   ///< a long list is open to its end
    std::shared_ptr<slint::VectorModel<ModelPartItem>> rows_ = std::make_shared<slint::VectorModel<ModelPartItem>>();
};

} // namespace castlemist::shell
