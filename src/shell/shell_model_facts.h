/// @file
/// @brief The Inspect panel's model facts (ModelFactsView in ui/viewer.slint): counts, camera
///        distance, the skeleton's nodes, and the models that share the skeleton.
///
/// UI thread. Filled from castlemist/ui/shell_model_info.h, which reads only what is in memory.

#pragma once

#include <memory>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint

#include "castlemist/ui/shell_model_info.h"

namespace castlemist::shell {

class App;

class ModelFactsPanel {
public:
    explicit ModelFactsPanel(App& app);
    /// Ten times a second while a model is on show; pushes only what changed.
    void refresh();

private:
    void rebuild_share();
    uint32_t shown_base() const;  ///< the model on show: the entry, or an animation's host
    void push_share();

    App& app_;
    bool filled_ = false;
    castlemist::ui::shell::ModelFacts seen_;
    castlemist::ui::shell::RigShare share_;
    uint32_t share_base_ = 0, share_rig_ = 0;
    const void* share_cat_ = nullptr;
    size_t share_shown_ = 0;   ///< how many of share_.bases are listed
    int name_ticks_ = 0;
    std::shared_ptr<slint::VectorModel<ModelShareItem>> rows_ = std::make_shared<slint::VectorModel<ModelShareItem>>();
};

} // namespace castlemist::shell
